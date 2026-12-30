"""Automated VirusTotal v3 CI release gate for 7ZLAF Studio release assets.

Fail-closed behavior:
- Requires ``VT_API_KEY`` in the environment (never accepts an API key on the CLI).
- Never logs, prints, or embeds ``VT_API_KEY`` or HTTP headers in output or errors.
- Discovers required desktop assets (and optional APK when present); fails closed on forbidden assets.
- Paces every VirusTotal API v3 request by ``>= 16.0s`` to respect public-tier limits.
- Phase 1: looks up each asset's SHA-256 first; uploads unseen/incomplete files
  (direct POST ``<= 32 MiB`` or SSRF-validated ``upload_url`` ``> 32 MiB``).
- Phase 2: round-robin polls pending analyses until ``completed`` or timeout.
- Requires ``stats["malicious"] == 0`` (exact ``int``) and
  ``results["Microsoft"]["category"] == "undetected"`` for every scanned asset.
- Always appends a Markdown summary table to ``$GITHUB_STEP_SUMMARY``.
"""

from __future__ import annotations

import argparse
from dataclasses import dataclass
import hashlib
import http.client
import json
import math
import os
from pathlib import Path
import re
import socket
import sys
import time
from typing import Callable, Mapping, Sequence
import urllib.error
import urllib.parse
import urllib.request
import uuid


VT_API_BASE = "https://www.virustotal.com/api/v3"
VT_FILES_URL = f"{VT_API_BASE}/files"
VT_UPLOAD_URL_ENDPOINT = f"{VT_API_BASE}/files/upload_url"
VT_GUI_FILE_URL_TEMPLATE = "https://www.virustotal.com/gui/file/{sha256}"

DIRECT_UPLOAD_MAX_BYTES = 32 * 1024 * 1024  # 33,554,432 bytes
JSON_TIMEOUT_SECONDS = 60.0
UPLOAD_TIMEOUT_SECONDS = 300.0
DEFAULT_MIN_INTERVAL_SECONDS = 16.0
DEFAULT_POLL_TIMEOUT_SECONDS = 1800.0

MAX_429_RETRIES = 5
MAX_429_BACKOFF_SECONDS = 300.0
MAX_TRANSIENT_RETRIES = 3
TRANSIENT_BACKOFF_SECONDS = (16.0, 32.0, 64.0)
TRANSIENT_HTTP_STATUSES = frozenset({500, 502, 503, 504})

REQUIRED_ASSET_PATTERNS: tuple[str, ...] = (
    "7ZLAF-Studio-*-x64.msi",
    "7ZLAF-Studio-Uninstall.ps1",
    "*.flatpak",
    "7ZLAF-Studio-Uninstall.sh",
)

OPTIONAL_ASSET_PATTERNS: tuple[str, ...] = (
    "7ZLAF-Player-V*.apk",
)

FORBIDDEN_ASSET_PATTERNS: tuple[str, ...] = (
    "*.AppImage",
)

SHA256_RE = re.compile(r"^[0-9a-f]{64}$")
ANALYSIS_ID_RE = re.compile(r"^[A-Za-z0-9_=:-]+$")


class VirusTotalGateError(RuntimeError):
    """Fail-closed VirusTotal gate error without secret material."""


@dataclass(frozen=True)
class FlaggingEngine:
    engine_name: str
    category: str
    result: str
    engine_update: str


@dataclass(frozen=True)
class AssetVerdict:
    asset_name: str
    sha256: str
    malicious: int | None
    total_engines: int | None
    suspicious: int | None
    microsoft_verdict: str
    status: str
    passed: bool
    detections: tuple[FlaggingEngine, ...] = ()

    @property
    def detection_score(self) -> str:
        if self.malicious is None or self.total_engines is None or self.total_engines <= 0:
            return "N/A"
        return f"{self.malicious}/{self.total_engines}"

    @property
    def gui_url(self) -> str:
        return VT_GUI_FILE_URL_TEMPLATE.format(sha256=self.sha256)


@dataclass(frozen=True)
class PendingAnalysis:
    asset_path: Path
    sha256: str
    analysis_id: str


def validate_sha256(sha256: str) -> str:
    if not isinstance(sha256, str) or not SHA256_RE.fullmatch(sha256):
        raise VirusTotalGateError("Invalid SHA-256 digest format")
    return sha256


def validate_analysis_id(analysis_id: str) -> str:
    if not isinstance(analysis_id, str) or not ANALYSIS_ID_RE.fullmatch(analysis_id):
        raise VirusTotalGateError("Invalid VirusTotal analysis ID format")
    return analysis_id


def validate_upload_url(upload_url: str) -> str:
    """Validate VirusTotal large-file upload URL against SSRF."""
    if not isinstance(upload_url, str):
        raise VirusTotalGateError("Invalid VirusTotal upload_url: expected string")
    raw = upload_url.strip()
    if not raw or any(ord(ch) < 32 or ord(ch) == 127 for ch in raw):
        raise VirusTotalGateError("Invalid VirusTotal upload_url: empty or control characters")

    parsed = urllib.parse.urlsplit(raw)
    if parsed.scheme.lower() != "https":
        raise VirusTotalGateError("Invalid VirusTotal upload_url: scheme must be https")
    if parsed.username is not None or parsed.password is not None:
        raise VirusTotalGateError("Invalid VirusTotal upload_url: userinfo is forbidden")

    try:
        port = parsed.port
    except ValueError as exc:
        raise VirusTotalGateError("Invalid VirusTotal upload_url: malformed port") from exc
    if port not in (None, 443):
        raise VirusTotalGateError("Invalid VirusTotal upload_url: port must be 443 or omitted")

    hostname = (parsed.hostname or "").lower()
    if (
        not hostname
        or hostname.startswith(".")
        or ".." in hostname
        or not all(hostname.split("."))
        or (hostname != "www.virustotal.com" and not hostname.endswith(".virustotal.com"))
    ):
        raise VirusTotalGateError(
            "Invalid VirusTotal upload_url: host must be www.virustotal.com or *.virustotal.com"
        )

    if parsed.path and not parsed.path.startswith("/"):
        raise VirusTotalGateError("Invalid VirusTotal upload_url: malformed path")

    netloc = hostname if port is None else f"{hostname}:{port}"
    return urllib.parse.urlunsplit(("https", netloc, parsed.path, parsed.query, ""))


def compute_sha256(file_path: Path) -> str:
    digest = hashlib.sha256()
    with file_path.open("rb") as handle:
        while True:
            chunk = handle.read(1024 * 1024)
            if not chunk:
                break
            digest.update(chunk)
    return validate_sha256(digest.hexdigest().lower())


def discover_assets(dist_dir: Path) -> list[Path]:
    """Discover release assets in ``dist_dir`` with fail-closed cardinality checks."""
    if not dist_dir.exists() or not dist_dir.is_dir():
        raise VirusTotalGateError(f"Distribution directory does not exist: {dist_dir}")

    discovered: list[Path] = []

    def _find_matches(pattern: str) -> list[Path]:
        matches = [
            p
            for p in sorted(dist_dir.glob(pattern))
            if p.is_file() and not (p.name.startswith("SHA256SUMS-") and p.name.endswith(".txt"))
        ]
        return matches

    for pattern in FORBIDDEN_ASSET_PATTERNS:
        matches = _find_matches(pattern)
        if matches:
            names = ", ".join(p.name for p in matches)
            raise VirusTotalGateError(
                f"Forbidden asset pattern {pattern!r} matched {len(matches)} file(s) in {dist_dir}: {names}"
            )

    for pattern in REQUIRED_ASSET_PATTERNS:
        matches = _find_matches(pattern)
        if len(matches) != 1:
            raise VirusTotalGateError(
                f"Required asset pattern {pattern!r} matched {len(matches)} file(s) in {dist_dir} (expected exactly 1)"
            )
        discovered.append(matches[0])

    for pattern in OPTIONAL_ASSET_PATTERNS:
        matches = _find_matches(pattern)
        if len(matches) > 1:
            raise VirusTotalGateError(
                f"Optional asset pattern {pattern!r} matched {len(matches)} files in {dist_dir} (expected 0 or 1)"
            )
        if len(matches) == 1:
            discovered.append(matches[0])

    return discovered


def _sanitize_ascii_text(value: object, max_len: int = 200) -> str:
    text = str(value or "")
    cleaned = "".join(ch if 32 <= ord(ch) < 127 else " " for ch in text)
    collapsed = " ".join(cleaned.split())
    if len(collapsed) > max_len:
        return collapsed[: max_len - 3] + "..."
    return collapsed


def _extract_safe_http_error_detail(err: urllib.error.HTTPError) -> str:
    """Read only safe VirusTotal error code/message without touching headers."""
    try:
        raw_bytes = err.read(8192)
    except Exception:
        return ""
    if not raw_bytes:
        return ""
    try:
        payload = json.loads(raw_bytes.decode("utf-8", errors="replace"))
    except (ValueError, TypeError):
        return ""
    if not isinstance(payload, dict):
        return ""
    err_obj = payload.get("error")
    if not isinstance(err_obj, dict):
        return ""
    code = _sanitize_ascii_text(err_obj.get("code", ""), max_len=64)
    message = _sanitize_ascii_text(err_obj.get("message", ""), max_len=160)
    if code and message:
        return f" ({code}: {message})"
    if code:
        return f" ({code})"
    if message:
        return f" ({message})"
    return ""


def _parse_retry_after_seconds(headers: object, min_interval: float) -> float | None:
    if headers is None:
        return None
    getter = getattr(headers, "get", None)
    if not callable(getter):
        return None
    raw_val = getter("Retry-After")
    if raw_val is None:
        return None
    try:
        parsed = float(str(raw_val).strip())
    except (TypeError, ValueError):
        return None
    if not math.isfinite(parsed):
        return None
    return max(min_interval, min(MAX_429_BACKOFF_SECONDS, parsed))


def evaluate_verdict(
    asset_name: str,
    sha256: str,
    results: object,
    stats: object,
) -> AssetVerdict:
    validate_sha256(sha256)

    malicious_val: int | None = None
    suspicious_val: int | None = None
    total_engines: int | None = None
    if isinstance(stats, dict):
        raw_malicious = stats.get("malicious")
        if type(raw_malicious) is int:
            malicious_val = raw_malicious
        raw_suspicious = stats.get("suspicious")
        if type(raw_suspicious) is int:
            suspicious_val = raw_suspicious
        stats_sum = sum(v for v in stats.values() if type(v) is int and v >= 0)
        if stats_sum > 0:
            total_engines = stats_sum
        elif isinstance(results, dict) and len(results) > 0:
            total_engines = len(results)

    microsoft_verdict = "missing"
    detections: list[FlaggingEngine] = []
    if isinstance(results, dict):
        ms_entry = results.get("Microsoft")
        if isinstance(ms_entry, dict):
            raw_cat = ms_entry.get("category")
            if isinstance(raw_cat, str) and raw_cat.strip():
                microsoft_verdict = _sanitize_ascii_text(raw_cat.strip(), max_len=64)
        for engine_key, entry in results.items():
            if not isinstance(entry, dict):
                continue
            raw_cat = entry.get("category")
            cat_str = _sanitize_ascii_text(raw_cat or "unknown", max_len=64) or "unknown"
            if cat_str in ("malicious", "suspicious") or (
                engine_key == "Microsoft" and cat_str != "undetected"
            ):
                engine_name = _sanitize_ascii_text(engine_key, max_len=64) or "Unknown"
                raw_res = entry.get("result")
                result_str = (
                    _sanitize_ascii_text(raw_res, max_len=160)
                    if isinstance(raw_res, str) and raw_res.strip()
                    else "none"
                )
                raw_upd = entry.get("engine_update")
                update_str = (
                    _sanitize_ascii_text(raw_upd, max_len=32)
                    if isinstance(raw_upd, str) and raw_upd.strip()
                    else "unknown"
                )
                detections.append(
                    FlaggingEngine(
                        engine_name=engine_name,
                        category=cat_str,
                        result=result_str,
                        engine_update=update_str,
                    )
                )
    detections.sort(key=lambda item: (item.engine_name.lower(), item.category))

    passed = (
        isinstance(stats, dict)
        and type(stats.get("malicious")) is int
        and stats["malicious"] == 0
        and isinstance(results, dict)
        and isinstance(results.get("Microsoft"), dict)
        and results["Microsoft"].get("category") == "undetected"
    )

    return AssetVerdict(
        asset_name=asset_name,
        sha256=sha256,
        malicious=malicious_val,
        total_engines=total_engines,
        suspicious=suspicious_val,
        microsoft_verdict=microsoft_verdict,
        status="PASS" if passed else "FAIL",
        passed=passed,
        detections=tuple(detections),
    )


def _sanitize_upload_filename(name: str) -> str:
    sanitized = re.sub(r"[^A-Za-z0-9._-]", "_", name or "artifact.bin")
    return sanitized or "artifact.bin"


def build_multipart_file_body(file_path: Path) -> tuple[bytes, str]:
    boundary = f"----vtgate-{uuid.uuid4().hex}"
    safe_name = _sanitize_upload_filename(file_path.name)
    preamble = (
        f"--{boundary}\r\n"
        f'Content-Disposition: form-data; name="file"; filename="{safe_name}"\r\n'
        f"Content-Type: application/octet-stream\r\n\r\n"
    ).encode("ascii")
    epilogue = f"\r\n--{boundary}--\r\n".encode("ascii")
    payload = preamble + file_path.read_bytes() + epilogue
    return payload, f"multipart/form-data; boundary={boundary}"


class VirusTotalClient:
    """Rate-limited, secret-safe VirusTotal API v3 client."""

    def __init__(
        self,
        api_key: str,
        *,
        urlopen_fn: Callable[..., object] = urllib.request.urlopen,
        clock: Callable[[], float] = time.monotonic,
        sleep_fn: Callable[[float], None] = time.sleep,
        min_interval_seconds: float = DEFAULT_MIN_INTERVAL_SECONDS,
    ) -> None:
        if not isinstance(api_key, str) or not api_key.strip():
            raise VirusTotalGateError("VT_API_KEY is required (fail-closed)")
        self._api_key = api_key.strip()
        self._urlopen = urlopen_fn
        self._clock = clock
        self._sleep = sleep_fn
        self._min_interval = max(DEFAULT_MIN_INTERVAL_SECONDS, float(min_interval_seconds))
        self._last_request_completed_at: float | None = None

    def _pace_before_request(self) -> None:
        if self._last_request_completed_at is None:
            return
        elapsed = self._clock() - self._last_request_completed_at
        remaining = self._min_interval - elapsed
        if remaining > 0:
            self._sleep(remaining)

    def _request_json(
        self,
        method: str,
        url: str,
        *,
        data: bytes | None = None,
        content_type: str | None = None,
        timeout: float = JSON_TIMEOUT_SECONDS,
        allow_404: bool = False,
    ) -> tuple[int, dict[str, object] | None]:
        retries_429 = 0
        retries_transient = 0

        while True:
            headers = {
                "x-apikey": self._api_key,
                "Accept": "application/json",
            }
            if content_type is not None:
                headers["Content-Type"] = content_type
            if data is not None:
                headers["Content-Length"] = str(len(data))

            req = urllib.request.Request(url, data=data, headers=headers, method=method)

            self._pace_before_request()
            try:
                with self._urlopen(req, timeout=timeout) as resp:
                    status = int(getattr(resp, "status", 200))
                    raw = resp.read()
                self._last_request_completed_at = self._clock()
                try:
                    parsed = json.loads(raw.decode("utf-8")) if raw else {}
                except (ValueError, UnicodeDecodeError) as exc:
                    raise VirusTotalGateError(f"Invalid JSON response from VirusTotal API (HTTP {status})") from exc
                if not isinstance(parsed, dict):
                    raise VirusTotalGateError("Unexpected non-object JSON response from VirusTotal API")
                return status, parsed

            except urllib.error.HTTPError as err:
                self._last_request_completed_at = self._clock()
                status = int(err.code)

                if status in (401, 403):
                    try:
                        err.close()
                    except Exception:
                        pass
                    raise VirusTotalGateError(
                        f"VirusTotal API authentication/permission denied (HTTP {status})"
                    ) from None

                if allow_404 and status == 404:
                    try:
                        err.close()
                    except Exception:
                        pass
                    return 404, None

                if status == 429:
                    retry_after = _parse_retry_after_seconds(getattr(err, "headers", None), self._min_interval)
                    try:
                        err.close()
                    except Exception:
                        pass
                    if retries_429 >= MAX_429_RETRIES:
                        raise VirusTotalGateError(
                            f"VirusTotal API rate limit (HTTP 429) persisted after {MAX_429_RETRIES} retries"
                        ) from None
                    delay = (
                        retry_after
                        if retry_after is not None
                        else max(
                            self._min_interval,
                            min(MAX_429_BACKOFF_SECONDS, 30.0 * (2**retries_429)),
                        )
                    )
                    retries_429 += 1
                    self._sleep(delay)
                    continue

                if status in TRANSIENT_HTTP_STATUSES:
                    detail = _extract_safe_http_error_detail(err)
                    try:
                        err.close()
                    except Exception:
                        pass
                    if retries_transient >= MAX_TRANSIENT_RETRIES:
                        raise VirusTotalGateError(
                            f"VirusTotal API transient error HTTP {status}{detail} after {MAX_TRANSIENT_RETRIES} retries"
                        ) from None
                    delay = max(self._min_interval, TRANSIENT_BACKOFF_SECONDS[retries_transient])
                    retries_transient += 1
                    self._sleep(delay)
                    continue

                detail = _extract_safe_http_error_detail(err)
                try:
                    err.close()
                except Exception:
                    pass
                raise VirusTotalGateError(f"VirusTotal API request failed with HTTP {status}{detail}") from None

            except (urllib.error.URLError, TimeoutError, socket.timeout, http.client.HTTPException) as exc:
                self._last_request_completed_at = self._clock()
                if retries_transient >= MAX_TRANSIENT_RETRIES:
                    raise VirusTotalGateError(
                        f"VirusTotal API network/timeout failure after {MAX_TRANSIENT_RETRIES} retries: {type(exc).__name__}"
                    ) from None
                delay = max(self._min_interval, TRANSIENT_BACKOFF_SECONDS[retries_transient])
                retries_transient += 1
                self._sleep(delay)
                continue

    def get_file_report(self, sha256: str) -> dict[str, object] | None:
        digest = validate_sha256(sha256)
        status, payload = self._request_json(
            "GET",
            f"{VT_FILES_URL}/{digest}",
            timeout=JSON_TIMEOUT_SECONDS,
            allow_404=True,
        )
        if status == 404:
            return None
        return payload

    def get_upload_url(self) -> str:
        _, payload = self._request_json(
            "GET",
            VT_UPLOAD_URL_ENDPOINT,
            timeout=JSON_TIMEOUT_SECONDS,
        )
        raw_url = payload.get("data") if isinstance(payload, dict) else None
        if not isinstance(raw_url, str):
            raise VirusTotalGateError("VirusTotal /files/upload_url response missing string data field")
        return validate_upload_url(raw_url)

    def upload_file(self, file_path: Path) -> str:
        size_bytes = file_path.stat().st_size
        if size_bytes <= DIRECT_UPLOAD_MAX_BYTES:
            target_url = VT_FILES_URL
        else:
            target_url = self.get_upload_url()

        body, content_type = build_multipart_file_body(file_path)
        _, payload = self._request_json(
            "POST",
            target_url,
            data=body,
            content_type=content_type,
            timeout=UPLOAD_TIMEOUT_SECONDS,
        )
        data = payload.get("data") if isinstance(payload, dict) else None
        analysis_id = data.get("id") if isinstance(data, dict) else None
        if not isinstance(analysis_id, str):
            raise VirusTotalGateError("VirusTotal upload response missing data.id")
        return validate_analysis_id(analysis_id)

    def get_analysis(self, analysis_id: str) -> dict[str, object]:
        validated = validate_analysis_id(analysis_id)
        encoded = urllib.parse.quote(validated, safe="")
        _, payload = self._request_json(
            "GET",
            f"{VT_API_BASE}/analyses/{encoded}",
            timeout=JSON_TIMEOUT_SECONDS,
        )
        if payload is None:
            raise VirusTotalGateError("Empty VirusTotal analysis response")
        return payload


def _extract_file_report_results(
    payload: Mapping[str, object],
) -> tuple[dict[str, object], dict[str, object]] | None:
    data = payload.get("data")
    if not isinstance(data, dict):
        return None
    attrs = data.get("attributes")
    if not isinstance(attrs, dict):
        return None
    results = attrs.get("last_analysis_results")
    stats = attrs.get("last_analysis_stats")
    if (
        isinstance(results, dict)
        and bool(results)
        and isinstance(stats, dict)
        and bool(stats)
    ):
        return results, stats
    return None


def _format_summary_markdown(
    verdicts: Sequence[AssetVerdict],
    *,
    error_message: str | None = None,
) -> str:
    lines = [
        "### VirusTotal Scan Scores",
        "",
        "| Asset | SHA-256 | Detection Score | Suspicious | Microsoft Verdict | Status | VirusTotal Report |",
        "|---|---|---|---|---|---|---|",
    ]
    for item in verdicts:
        susp_str = str(item.suspicious) if item.suspicious is not None else "n/a"
        lines.append(
            f"| `{item.asset_name}` | `{item.sha256}` | {item.detection_score} | {susp_str} | "
            f"`{item.microsoft_verdict}` | **{item.status}** | [Report]({item.gui_url}) |"
        )
    flagged_or_failed = [item for item in verdicts if item.detections or not item.passed]
    if flagged_or_failed:
        lines.extend(["", "#### Flagging Engine Details", ""])
        for item in flagged_or_failed:
            lines.append(f"- `{item.asset_name}` (`{item.sha256}`) — {item.gui_url}")
            if item.detections:
                for det in item.detections:
                    lines.append(
                        f"  - `{det.engine_name}`: category=`{det.category}`, "
                        f"result=`{det.result}`, engine_update=`{det.engine_update}`"
                    )
            else:
                lines.append(
                    f"  - Gate failure status=`{item.status}`, "
                    f"microsoft_verdict=`{item.microsoft_verdict}` (no malicious/suspicious engine entries reported)"
                )
    if error_message:
        lines.extend(["", f"**Gate Error:** {_sanitize_ascii_text(error_message, max_len=300)}"])
    lines.append("")
    return "\n".join(lines)


def _append_step_summary(summary_path: str | None, markdown: str) -> None:
    if not summary_path or not summary_path.strip():
        return
    path = Path(summary_path.strip())
    path.parent.mkdir(parents=True, exist_ok=True)
    with path.open("a", encoding="utf-8") as handle:
        handle.write(markdown)


def _write_summary_file(summary_out_path: Path | None, markdown: str) -> None:
    if summary_out_path is None:
        return
    summary_out_path.parent.mkdir(parents=True, exist_ok=True)
    summary_out_path.write_text(markdown, encoding="utf-8")


def run_virustotal_gate(
    dist_dir: Path,
    api_key: str,
    *,
    urlopen_fn: Callable[..., object] = urllib.request.urlopen,
    clock: Callable[[], float] = time.monotonic,
    sleep_fn: Callable[[float], None] = time.sleep,
    min_interval_seconds: float = DEFAULT_MIN_INTERVAL_SECONDS,
    poll_timeout_seconds: float = DEFAULT_POLL_TIMEOUT_SECONDS,
    step_summary_path: str | None = None,
    summary_out_path: Path | None = None,
) -> tuple[bool, list[AssetVerdict]]:
    """Execute the two-phase VirusTotal CI gate and always append summary."""
    verdicts_by_name: dict[str, AssetVerdict] = {}
    ordered_names: list[str] = []
    fatal_error: str | None = None

    try:
        client = VirusTotalClient(
            api_key,
            urlopen_fn=urlopen_fn,
            clock=clock,
            sleep_fn=sleep_fn,
            min_interval_seconds=min_interval_seconds,
        )
        assets = discover_assets(dist_dir)
        asset_hashes: dict[str, str] = {}
        for asset in assets:
            sha256 = compute_sha256(asset)
            asset_hashes[asset.name] = sha256
            ordered_names.append(asset.name)

        pending: list[PendingAnalysis] = []

        # Phase 1: Look up existing reports by SHA-256; upload only when missing/incomplete.
        for asset in assets:
            sha256 = asset_hashes[asset.name]
            try:
                report = client.get_file_report(sha256)
                extracted = _extract_file_report_results(report) if report is not None else None
                if extracted is not None:
                    results, stats = extracted
                    verdicts_by_name[asset.name] = evaluate_verdict(asset.name, sha256, results, stats)
                    continue

                analysis_id = client.upload_file(asset)
                pending.append(PendingAnalysis(asset_path=asset, sha256=sha256, analysis_id=analysis_id))
            except Exception as exc:
                verdicts_by_name[asset.name] = AssetVerdict(
                    asset_name=asset.name,
                    sha256=sha256,
                    malicious=None,
                    total_engines=None,
                    suspicious=None,
                    microsoft_verdict="error",
                    status="ERROR",
                    passed=False,
                )
                raise

        # Phase 2: Round-robin poll all pending analyses until completed or overall timeout.
        if pending:
            phase2_start = clock()
            timeout_limit = max(0.0, float(poll_timeout_seconds))
            while pending:
                if clock() - phase2_start >= timeout_limit:
                    break

                next_pending: list[PendingAnalysis] = []
                timed_out = False
                for idx, item in enumerate(pending):
                    if clock() - phase2_start >= timeout_limit:
                        next_pending.extend(pending[idx:])
                        timed_out = True
                        break

                    try:
                        analysis_payload = client.get_analysis(item.analysis_id)
                    except Exception:
                        verdicts_by_name[item.asset_path.name] = AssetVerdict(
                            asset_name=item.asset_path.name,
                            sha256=item.sha256,
                            malicious=None,
                            total_engines=None,
                            suspicious=None,
                            microsoft_verdict="error",
                            status="ERROR",
                            passed=False,
                        )
                        raise

                    data = analysis_payload.get("data")
                    attrs = data.get("attributes") if isinstance(data, dict) else None
                    status = attrs.get("status") if isinstance(attrs, dict) else None
                    if status == "completed" and isinstance(attrs, dict):
                        verdicts_by_name[item.asset_path.name] = evaluate_verdict(
                            item.asset_path.name,
                            item.sha256,
                            attrs.get("results"),
                            attrs.get("stats"),
                        )
                    else:
                        next_pending.append(item)

                pending = next_pending
                if timed_out:
                    break

            for item in pending:
                verdicts_by_name[item.asset_path.name] = AssetVerdict(
                    asset_name=item.asset_path.name,
                    sha256=item.sha256,
                    malicious=None,
                    total_engines=None,
                    suspicious=None,
                    microsoft_verdict="timeout",
                    status="TIMEOUT",
                    passed=False,
                )

        ordered_verdicts = [verdicts_by_name[name] for name in ordered_names if name in verdicts_by_name]
        all_passed = bool(ordered_verdicts) and len(ordered_verdicts) == len(ordered_names) and all(
            v.passed for v in ordered_verdicts
        )
        return all_passed, ordered_verdicts

    except Exception as exc:
        fatal_error = str(exc)
        raise

    finally:
        ordered_verdicts = [verdicts_by_name[name] for name in ordered_names if name in verdicts_by_name]
        summary_md = _format_summary_markdown(ordered_verdicts, error_message=fatal_error)
        _append_step_summary(step_summary_path, summary_md)
        _write_summary_file(summary_out_path, summary_md)


def build_arg_parser() -> argparse.ArgumentParser:
    parser = argparse.ArgumentParser(
        description="VirusTotal v3 release asset security gate (reads VT_API_KEY from environment)."
    )
    parser.add_argument(
        "--dist-dir",
        type=Path,
        default=Path("release-dist"),
        help="Directory containing downloaded release artifacts (default: release-dist).",
    )
    parser.add_argument(
        "--poll-timeout-seconds",
        type=float,
        default=DEFAULT_POLL_TIMEOUT_SECONDS,
        help="Overall Phase 2 analysis polling timeout in seconds (default: 1800).",
    )
    parser.add_argument(
        "--min-interval-seconds",
        type=float,
        default=DEFAULT_MIN_INTERVAL_SECONDS,
        help="Minimum spacing between VirusTotal API requests in seconds (minimum & default: 16.0).",
    )
    parser.add_argument(
        "--summary-out",
        type=Path,
        default=None,
        help="Optional file path to write the Markdown VirusTotal scan scores summary.",
    )
    return parser


def main(
    argv: Sequence[str] | None = None,
    *,
    env: Mapping[str, str] | None = None,
    urlopen_fn: Callable[..., object] = urllib.request.urlopen,
    clock: Callable[[], float] = time.monotonic,
    sleep_fn: Callable[[float], None] = time.sleep,
) -> int:
    parser = build_arg_parser()
    args = parser.parse_args(list(argv) if argv is not None else None)

    environ = os.environ if env is None else env
    api_key = str(environ.get("VT_API_KEY", "")).strip()
    if not api_key:
        sys.stderr.write("Error: VT_API_KEY environment variable is required (fail-closed).\n")
        return 1

    step_summary = environ.get("GITHUB_STEP_SUMMARY")

    try:
        passed, verdicts = run_virustotal_gate(
            args.dist_dir,
            api_key,
            urlopen_fn=urlopen_fn,
            clock=clock,
            sleep_fn=sleep_fn,
            min_interval_seconds=args.min_interval_seconds,
            poll_timeout_seconds=args.poll_timeout_seconds,
            step_summary_path=step_summary,
            summary_out_path=args.summary_out,
        )
    except VirusTotalGateError as exc:
        sys.stderr.write(f"Error: {exc}\n")
        return 1

    sys.stdout.write(_format_summary_markdown(verdicts))
    if not passed:
        for item in verdicts:
            if not item.passed:
                sys.stderr.write(
                    f"FAIL {item.asset_name} sha256={item.sha256} score={item.detection_score} "
                    f"microsoft={item.microsoft_verdict} url={item.gui_url}\n"
                )
                for det in item.detections:
                    sys.stderr.write(
                        f"  engine={det.engine_name} category={det.category} "
                        f"result={det.result} engine_update={det.engine_update}\n"
                    )
        sys.stderr.write("Error: VirusTotal malware gate failed for one or more release assets.\n")
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
