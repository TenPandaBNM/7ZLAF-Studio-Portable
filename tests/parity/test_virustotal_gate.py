"""Black-box acceptance tests for scripts/virustotal_gate.py.

Covers SPEC.md sections 3.1 and 3.3 using mocked HTTP transport and a fake
monotonic clock/sleep so zero real network calls occur and execution finishes
well under 0.5s.
"""

from __future__ import annotations

from dataclasses import dataclass, field
import hashlib
import http.client
import importlib
import io
import json
import os
from pathlib import Path
import re
import socket
import sys
import tempfile
import unittest
from unittest import mock
import urllib.error
import urllib.parse
import urllib.request

REPO_ROOT = Path(__file__).resolve().parents[2]
SCRIPTS_DIR = REPO_ROOT / "scripts"
if str(SCRIPTS_DIR) not in sys.path:
    sys.path.insert(0, str(SCRIPTS_DIR))

MIB_32 = 32 * 1024 * 1024
FAKE_API_KEY = "vt-canary-secret-key-987654321"


def _make_http_headers(mapping: dict[str, str] | None = None) -> http.client.HTTPMessage:
    msg = http.client.HTTPMessage()
    for k, v in (mapping or {}).items():
        msg[k] = v
    return msg


class FakeResponse:
    def __init__(
        self,
        status: int,
        payload: dict | bytes,
        headers: dict[str, str] | None = None,
    ) -> None:
        self.status = status
        self._body = payload if isinstance(payload, bytes) else json.dumps(payload).encode("utf-8")
        self.headers = _make_http_headers(headers)

    def read(self, _n: int = -1) -> bytes:
        return self._body

    def getcode(self) -> int:
        return self.status

    def close(self) -> None:
        return None

    def __enter__(self) -> FakeResponse:
        return self

    def __exit__(self, *_args: object) -> bool:
        return False


def make_http_error(
    url: str,
    code: int,
    payload: dict | str | None = None,
    headers: dict[str, str] | None = None,
) -> urllib.error.HTTPError:
    if payload is None:
        raw = b""
    elif isinstance(payload, dict):
        raw = json.dumps(payload).encode("utf-8")
    else:
        raw = payload.encode("utf-8")
    return urllib.error.HTTPError(
        url=url,
        code=code,
        msg=f"HTTP {code}",
        hdrs=_make_http_headers(headers),
        fp=io.BytesIO(raw),
    )


class FakeClock:
    def __init__(self, start: float = 100.0) -> None:
        self.now = start
        self.sleeps: list[float] = []

    def monotonic(self) -> float:
        return self.now

    def sleep(self, seconds: float) -> None:
        if seconds < 0:
            raise AssertionError(f"Negative sleep requested: {seconds}")
        self.sleeps.append(seconds)
        self.now += seconds


@dataclass
class RecordedRequest:
    timestamp: float
    method: str
    url: str
    timeout: float | None
    headers: dict[str, str]
    body: bytes | None


@dataclass
class FakeVirusTotalTransport:
    clock: FakeClock
    handler: object
    requests: list[RecordedRequest] = field(default_factory=list)

    def urlopen(self, req: urllib.request.Request | str, timeout: float | None = None) -> FakeResponse:
        if isinstance(req, str):
            url = req
            method = "GET"
            headers: dict[str, str] = {}
            body = None
        else:
            url = req.full_url
            method = req.get_method()
            headers = {
                k.lower(): v
                for k, v in list(req.headers.items()) + list(req.unredirected_hdrs.items())
            }
            body = req.data

        rec = RecordedRequest(
            timestamp=self.clock.now,
            method=method,
            url=url,
            timeout=timeout,
            headers=headers,
            body=body,
        )
        self.requests.append(rec)
        # Simulate tiny in-flight request time (0.01s) before returning.
        try:
            return self.handler(rec)
        finally:
            self.clock.now += 0.01


def _extract_multipart_file(rec: RecordedRequest) -> tuple[str, bytes]:
    ctype = rec.headers.get("content-type", "")
    if "multipart/form-data" not in ctype or "boundary=" not in ctype:
        raise AssertionError(f"Expected multipart/form-data Content-Type, got: {ctype!r}")
    boundary = ctype.split("boundary=", 1)[1].strip().strip('"')
    assert rec.body is not None, "Multipart POST body must not be None"
    delimiter = f"--{boundary}".encode("ascii")
    parts = [p for p in rec.body.split(delimiter) if p and p not in (b"--\r\n", b"--")]
    for part in parts:
        if b"\r\n\r\n" not in part:
            continue
        raw_hdrs, payload = part.split(b"\r\n\r\n", 1)
        hdr_text = raw_hdrs.decode("utf-8", errors="replace")
        if 'name="file"' not in hdr_text:
            continue
        filename = ""
        m = re.search(r'filename="([^"]*)"', hdr_text)
        if m:
            filename = m.group(1)
        # Strip trailing CRLF before next boundary
        if payload.endswith(b"\r\n"):
            payload = payload[:-2]
        return filename, payload
    raise AssertionError("Multipart payload did not contain form field 'file'")


def _clean_verdict(suspicious: int = 0) -> tuple[dict, dict]:
    stats = {"malicious": 0, "suspicious": suspicious, "undetected": 70}
    results = {
        "Microsoft": {"category": "undetected", "result": None},
        "OtherEngine": {"category": "undetected", "result": None},
    }
    return stats, results


def _create_core_dist(dist_dir: Path, contents: dict[str, bytes] | None = None) -> dict[str, tuple[Path, str]]:
    dist_dir.mkdir(parents=True, exist_ok=True)
    defaults = {
        "7ZLAF-Studio-0.0.7.0-b1-x64.msi": b"msi-payload-0070b1",
        "7ZLAF-Studio-Uninstall.ps1": b"# uninstall ps1 payload\n",
        "7ZLAF-Studio-0.0.7.0-b1-x86_64.flatpak": b"flatpak-payload",
        "7ZLAF-Studio-Uninstall.sh": b"#!/bin/sh\necho uninstall\n",
    }
    if contents:
        defaults.update(contents)
    out: dict[str, tuple[Path, str]] = {}
    for name, data in defaults.items():
        p = dist_dir / name
        p.write_bytes(data)
        out[name] = (p, hashlib.sha256(data).hexdigest())
    return out


def _run_gate(
    argv: list[str],
    *,
    env: dict[str, str],
    transport: FakeVirusTotalTransport,
    clock: FakeClock,
) -> tuple[int, str, str]:
    stdout_buf = io.StringIO()
    stderr_buf = io.StringIO()
    with (
        mock.patch.dict(os.environ, env, clear=True),
        mock.patch("time.monotonic", side_effect=clock.monotonic),
        mock.patch("time.sleep", side_effect=clock.sleep),
        mock.patch("urllib.request.urlopen", side_effect=transport.urlopen),
        mock.patch("sys.stdout", stdout_buf),
        mock.patch("sys.stderr", stderr_buf),
    ):
        import virustotal_gate

        importlib.reload(virustotal_gate)
        try:
            try:
                rc = virustotal_gate.main(argv)
            except TypeError:
                with mock.patch.object(sys, "argv", ["virustotal_gate.py", *argv]):
                    rc = virustotal_gate.main()
        except SystemExit as exc:
            if exc.code is None:
                rc = 0
            elif isinstance(exc.code, int):
                rc = exc.code
            else:
                rc = 1
        code = int(rc) if rc is not None else 0
    return code, stdout_buf.getvalue(), stderr_buf.getvalue()


class VirusTotalGateTests(unittest.TestCase):
    def _assert_spacing_at_least(self, requests: list[RecordedRequest], min_gap: float = 16.0) -> None:
        for prev, curr in zip(requests, requests[1:]):
            gap = curr.timestamp - prev.timestamp
            self.assertGreaterEqual(
                gap,
                min_gap - 1e-9,
                f"Expected >= {min_gap}s between {prev.method} {prev.url} and {curr.method} {curr.url}, got {gap:.3f}s",
            )

    def test_1_fail_closed_when_api_key_missing_or_whitespace_and_no_cli_flag(self):
        with tempfile.TemporaryDirectory() as tmp:
            dist = Path(tmp) / "dist"
            _create_core_dist(dist)
            summary = Path(tmp) / "summary.md"

            for bad_env in ({}, {"VT_API_KEY": ""}, {"VT_API_KEY": "   \t\n  "}):
                with self.subTest(env=bad_env):
                    clock = FakeClock()
                    transport = FakeVirusTotalTransport(
                        clock=clock,
                        handler=lambda _rec: self.fail("No HTTP call allowed without VT_API_KEY"),
                    )
                    rc, _out, err = _run_gate(
                        ["--dist-dir", str(dist)],
                        env={**bad_env, "GITHUB_STEP_SUMMARY": str(summary)},
                        transport=transport,
                        clock=clock,
                    )
                    self.assertEqual(rc, 1)
                    self.assertIn("VT_API_KEY", err)
                    self.assertEqual(transport.requests, [])

            # --api-key CLI argument must not be accepted (prevents secret exposure in ps/argv).
            clock = FakeClock()
            transport = FakeVirusTotalTransport(
                clock=clock,
                handler=lambda _rec: self.fail("No HTTP call allowed on invalid CLI arg"),
            )
            rc, _out, _err = _run_gate(
                ["--dist-dir", str(dist), "--api-key", FAKE_API_KEY],
                env={"VT_API_KEY": FAKE_API_KEY},
                transport=transport,
                clock=clock,
            )
            self.assertNotEqual(rc, 0)
            self.assertEqual(transport.requests, [])

    def test_2_existing_completed_file_hit_skips_upload_and_checks_last_analysis(self):
        with tempfile.TemporaryDirectory() as tmp:
            dist = Path(tmp) / "dist"
            assets = _create_core_dist(dist)
            summary = Path(tmp) / "summary.md"
            stats, results = _clean_verdict()

            def handler(rec: RecordedRequest) -> FakeResponse:
                self.assertEqual(rec.headers.get("x-apikey"), FAKE_API_KEY)
                self.assertEqual(rec.timeout, 60)
                if rec.method == "GET" and rec.url.startswith("https://www.virustotal.com/api/v3/files/"):
                    return FakeResponse(
                        200,
                        {"data": {"attributes": {"last_analysis_stats": stats, "last_analysis_results": results}}},
                    )
                self.fail(f"Unexpected request when all hashes already completed: {rec.method} {rec.url}")

            clock = FakeClock()
            transport = FakeVirusTotalTransport(clock=clock, handler=handler)
            rc, out, err = _run_gate(
                ["--dist-dir", str(dist)],
                env={"VT_API_KEY": FAKE_API_KEY, "GITHUB_STEP_SUMMARY": str(summary)},
                transport=transport,
                clock=clock,
            )
            self.assertEqual(rc, 0, f"stdout={out}\nstderr={err}")
            self.assertEqual(len(transport.requests), 4)
            self._assert_spacing_at_least(transport.requests)
            summary_text = summary.read_text(encoding="utf-8")
            for name, (_path, sha) in assets.items():
                self.assertIn(name, summary_text)
                self.assertIn(f"https://www.virustotal.com/gui/file/{sha}", summary_text)

    def test_3_small_unseen_file_direct_post_and_analysis_polling(self):
        with tempfile.TemporaryDirectory() as tmp:
            dist = Path(tmp) / "dist"
            # Test exact 32 MiB boundary on one file + small files for the others.
            boundary_bytes = b"Z" * MIB_32
            assets = _create_core_dist(
                dist,
                {
                    "7ZLAF-Studio-0.0.7.0-b1-x64.msi": boundary_bytes,
                },
            )
            sha_to_name = {sha: name for name, (_p, sha) in assets.items()}
            poll_counts: dict[str, int] = {}
            stats, results = _clean_verdict()

            def handler(rec: RecordedRequest) -> FakeResponse:
                self.assertEqual(rec.headers.get("x-apikey"), FAKE_API_KEY)
                if rec.method == "GET" and rec.url.startswith("https://www.virustotal.com/api/v3/files/"):
                    self.assertEqual(rec.timeout, 60)
                    sha = rec.url.rsplit("/", 1)[-1]
                    if sha_to_name[sha] == "7ZLAF-Studio-0.0.7.0-b1-x64.msi":
                        raise make_http_error(rec.url, 404, {"error": {"code": "NotFoundError", "message": "not found"}})
                    return FakeResponse(
                        200,
                        {"data": {"attributes": {"last_analysis_stats": stats, "last_analysis_results": results}}},
                    )
                if rec.method == "POST" and rec.url == "https://www.virustotal.com/api/v3/files":
                    self.assertEqual(rec.timeout, 300)
                    filename, data = _extract_multipart_file(rec)
                    self.assertEqual(filename, "7ZLAF-Studio-0.0.7.0-b1-x64.msi")
                    self.assertEqual(len(data), MIB_32)
                    return FakeResponse(200, {"data": {"id": "msi-analysis:001="}})
                if rec.method == "GET" and rec.url.startswith("https://www.virustotal.com/api/v3/analyses/"):
                    self.assertEqual(rec.timeout, 60)
                    encoded_id = rec.url.rsplit("/", 1)[-1]
                    self.assertEqual(encoded_id, urllib.parse.quote("msi-analysis:001=", safe=""))
                    poll_counts[encoded_id] = poll_counts.get(encoded_id, 0) + 1
                    if poll_counts[encoded_id] == 1:
                        return FakeResponse(200, {"data": {"attributes": {"status": "queued"}}})
                    return FakeResponse(
                        200,
                        {"data": {"attributes": {"status": "completed", "stats": stats, "results": results}}},
                    )
                self.fail(f"Unexpected request: {rec.method} {rec.url}")

            clock = FakeClock()
            transport = FakeVirusTotalTransport(clock=clock, handler=handler)
            rc, out, err = _run_gate(
                ["--dist-dir", str(dist)],
                env={"VT_API_KEY": FAKE_API_KEY},
                transport=transport,
                clock=clock,
            )
            self.assertEqual(rc, 0, f"stdout={out}\nstderr={err}")
            self.assertTrue(any(r.method == "POST" and r.url == "https://www.virustotal.com/api/v3/files" for r in transport.requests))
            self.assertFalse(any("upload_url" in r.url for r in transport.requests))
            self._assert_spacing_at_least(transport.requests)

    def test_4_large_unseen_file_uses_upload_url_and_round_robin_polling(self):
        with tempfile.TemporaryDirectory() as tmp:
            dist = Path(tmp) / "dist"
            big_bytes = b"L" * (MIB_32 + 1)
            assets = _create_core_dist(
                dist,
                {
                    "7ZLAF-Studio-0.0.7.0-b1-x64.msi": b"small-msi",
                    "7ZLAF-Studio-Uninstall.ps1": b"small-uninst",
                    "7ZLAF-Studio-0.0.7.0-b1-x86_64.flatpak": big_bytes,
                    "7ZLAF-Studio-Uninstall.sh": b"small-sh",
                },
            )
            sha_to_name = {sha: name for name, (_p, sha) in assets.items()}
            upload_url = "https://bigupload.virustotal.com/upload/token123"
            analysis_polls: list[str] = []
            per_id_count: dict[str, int] = {}
            stats, results = _clean_verdict()

            def handler(rec: RecordedRequest) -> FakeResponse:
                if rec.method == "GET" and rec.url.startswith("https://www.virustotal.com/api/v3/files/upload_url"):
                    self.assertEqual(rec.timeout, 60)
                    return FakeResponse(200, {"data": upload_url})
                if rec.method == "GET" and rec.url.startswith("https://www.virustotal.com/api/v3/files/"):
                    sha = rec.url.rsplit("/", 1)[-1]
                    name = sha_to_name[sha]
                    if name in ("7ZLAF-Studio-0.0.7.0-b1-x64.msi", "7ZLAF-Studio-0.0.7.0-b1-x86_64.flatpak"):
                        raise make_http_error(rec.url, 404, {"error": {"code": "NotFoundError"}})
                    return FakeResponse(
                        200,
                        {"data": {"attributes": {"last_analysis_stats": stats, "last_analysis_results": results}}},
                    )
                if rec.method == "POST" and rec.url == "https://www.virustotal.com/api/v3/files":
                    self.assertEqual(rec.timeout, 300)
                    filename, _data = _extract_multipart_file(rec)
                    self.assertEqual(filename, "7ZLAF-Studio-0.0.7.0-b1-x64.msi")
                    return FakeResponse(200, {"data": {"id": "id-small"}})
                if rec.method == "POST" and rec.url == upload_url:
                    self.assertEqual(rec.timeout, 300)
                    filename, data = _extract_multipart_file(rec)
                    self.assertEqual(filename, "7ZLAF-Studio-0.0.7.0-b1-x86_64.flatpak")
                    self.assertEqual(len(data), MIB_32 + 1)
                    return FakeResponse(200, {"data": {"id": "id-large"}})
                if rec.method == "GET" and rec.url.startswith("https://www.virustotal.com/api/v3/analyses/"):
                    aid = urllib.parse.unquote(rec.url.rsplit("/", 1)[-1])
                    analysis_polls.append(aid)
                    per_id_count[aid] = per_id_count.get(aid, 0) + 1
                    if per_id_count[aid] == 1:
                        return FakeResponse(200, {"data": {"attributes": {"status": "in-progress"}}})
                    return FakeResponse(
                        200,
                        {"data": {"attributes": {"status": "completed", "stats": stats, "results": results}}},
                    )
                self.fail(f"Unexpected request: {rec.method} {rec.url}")

            clock = FakeClock()
            transport = FakeVirusTotalTransport(clock=clock, handler=handler)
            rc, out, err = _run_gate(
                ["--dist-dir", str(dist)],
                env={"VT_API_KEY": FAKE_API_KEY},
                transport=transport,
                clock=clock,
            )
            self.assertEqual(rc, 0, f"stdout={out}\nstderr={err}")
            # Two-phase: all uploads must happen before any analysis poll.
            post_indices = [i for i, r in enumerate(transport.requests) if r.method == "POST"]
            poll_indices = [i for i, r in enumerate(transport.requests) if "/analyses/" in r.url]
            self.assertTrue(post_indices and poll_indices)
            self.assertLess(max(post_indices), min(poll_indices))
            # Round-robin: first two polls must visit both distinct IDs rather than polling one twice first.
            self.assertEqual(len(analysis_polls), 4)
            self.assertEqual(set(analysis_polls[:2]), {"id-small", "id-large"})
            self._assert_spacing_at_least(transport.requests)

    def test_5_ssrf_guard_rejects_invalid_upload_urls(self):
        bad_urls = [
            "http://www.virustotal.com/upload",
            "https://evil.example/upload",
            "https://virustotal.com.evil.example/upload",
            "https://notvirustotal.com/upload",
            "https://user:pass@www.virustotal.com/upload",
            "https://user@www.virustotal.com/upload",
            "https://www.virustotal.com:8443/upload",
            "https://www.virustotal.com:80/upload",
            "",
            "/relative/upload",
        ]
        with tempfile.TemporaryDirectory() as tmp:
            dist = Path(tmp) / "dist"
            big_bytes = b"B" * (MIB_32 + 1)
            assets = _create_core_dist(
                dist,
                {"7ZLAF-Player-V0.0.0.5-a.apk": big_bytes},
            )
            apk_sha = assets["7ZLAF-Player-V0.0.0.5-a.apk"][1]
            stats, results = _clean_verdict()

            for bad_url in bad_urls:
                with self.subTest(upload_url=bad_url):
                    summary = Path(tmp) / "summary.md"
                    summary.unlink(missing_ok=True)
                    posted_urls: list[str] = []

                    def handler(rec: RecordedRequest, target_url: str = bad_url) -> FakeResponse:
                        if rec.method == "POST":
                            posted_urls.append(rec.url)
                        if rec.method == "GET" and rec.url.endswith("/upload_url"):
                            return FakeResponse(200, {"data": target_url})
                        if rec.method == "GET" and rec.url.startswith("https://www.virustotal.com/api/v3/files/"):
                            sha = rec.url.rsplit("/", 1)[-1]
                            if sha == apk_sha:
                                raise make_http_error(rec.url, 404, {"error": {"code": "NotFoundError"}})
                            return FakeResponse(
                                200,
                                {"data": {"attributes": {"last_analysis_stats": stats, "last_analysis_results": results}}},
                            )
                        self.fail(f"Unexpected request for bad upload_url {target_url!r}: {rec.method} {rec.url}")

                    clock = FakeClock()
                    transport = FakeVirusTotalTransport(clock=clock, handler=handler)
                    rc, _out, _err = _run_gate(
                        ["--dist-dir", str(dist)],
                        env={"VT_API_KEY": FAKE_API_KEY, "GITHUB_STEP_SUMMARY": str(summary)},
                        transport=transport,
                        clock=clock,
                    )
                    self.assertEqual(rc, 1)
                    self.assertEqual(posted_urls, [], f"Must never POST to rejected upload_url {bad_url!r}")
                    self.assertTrue(summary.is_file(), "Summary must still be written when SSRF guard fails")

    def test_6_rate_limit_pacing_429_5xx_timeout_retries_and_401_403_fail_fast(self):
        with tempfile.TemporaryDirectory() as tmp:
            dist = Path(tmp) / "dist"
            _create_core_dist(dist)
            stats, results = _clean_verdict()

            # (a) 429 with numeric Retry-After (45s), small Retry-After (2s -> clamped >= 16s),
            #     non-numeric Retry-After (fallback 30s), plus 503 and TimeoutError retries.
            attempt = {"n": 0}

            def retry_handler(rec: RecordedRequest) -> FakeResponse:
                attempt["n"] += 1
                n = attempt["n"]
                if n == 1:
                    raise make_http_error(rec.url, 429, {"error": {"code": "QuotaExceededError"}}, {"Retry-After": "45"})
                if n == 2:
                    raise make_http_error(rec.url, 429, {"error": {"code": "QuotaExceededError"}}, {"Retry-After": "2"})
                if n == 3:
                    raise make_http_error(
                        rec.url,
                        429,
                        {"error": {"code": "QuotaExceededError"}},
                        {"Retry-After": "Wed, 21 Oct 2026 07:28:00 GMT"},
                    )
                if n == 4:
                    raise make_http_error(rec.url, 503, {"error": {"code": "TransientError"}})
                if n == 5:
                    raise socket.timeout("timed out")
                if n == 6:
                    raise urllib.error.URLError("temporary dns failure")
                return FakeResponse(
                    200,
                    {"data": {"attributes": {"last_analysis_stats": stats, "last_analysis_results": results}}},
                )

            clock = FakeClock(start=5.0)
            transport = FakeVirusTotalTransport(clock=clock, handler=retry_handler)
            rc, out, err = _run_gate(
                ["--dist-dir", str(dist)],
                env={"VT_API_KEY": FAKE_API_KEY},
                transport=transport,
                clock=clock,
            )
            self.assertEqual(rc, 0, f"stdout={out}\nstderr={err}")
            self._assert_spacing_at_least(transport.requests)
            # Check specific retry gaps for the first asset's retried sequence:
            self.assertGreaterEqual(transport.requests[1].timestamp - transport.requests[0].timestamp, 45.0)
            self.assertGreaterEqual(transport.requests[2].timestamp - transport.requests[1].timestamp, 16.0)
            # 3rd 429 with non-numeric Retry-After -> fallback >= 30s
            self.assertGreaterEqual(transport.requests[3].timestamp - transport.requests[2].timestamp, 30.0)
            # 5xx / socket.timeout / URLError retries >= 16s
            self.assertGreaterEqual(transport.requests[4].timestamp - transport.requests[3].timestamp, 16.0)
            self.assertGreaterEqual(transport.requests[5].timestamp - transport.requests[4].timestamp, 16.0)
            self.assertGreaterEqual(transport.requests[6].timestamp - transport.requests[5].timestamp, 16.0)

            # (a2) 429 Retry-After clamped to <= 300.0s, and > 5 retries fails closed.
            calls_429 = {"count": 0}

            def always_429(rec: RecordedRequest) -> FakeResponse:
                calls_429["count"] += 1
                raise make_http_error(rec.url, 429, {"error": {"code": "QuotaExceededError"}}, {"Retry-After": "9999"})

            c_429 = FakeClock()
            t_429 = FakeVirusTotalTransport(clock=c_429, handler=always_429)
            rc_429, _o429, _e429 = _run_gate(
                ["--dist-dir", str(dist)],
                env={"VT_API_KEY": FAKE_API_KEY},
                transport=t_429,
                clock=c_429,
            )
            self.assertEqual(rc_429, 1)
            self.assertEqual(calls_429["count"], 6)  # 1 initial + 5 retries
            for prev, curr in zip(t_429.requests, t_429.requests[1:]):
                gap = curr.timestamp - prev.timestamp
                self.assertGreaterEqual(gap, 300.0)
                self.assertLessEqual(gap, 301.0)

            # (b) Immediate fail on 401 and 403 without retries.
            for auth_code in (401, 403):
                with self.subTest(auth_code=auth_code):
                    summary = Path(tmp) / f"summary-{auth_code}.md"
                    calls = {"count": 0}

                    def auth_fail_handler(rec: RecordedRequest, code: int = auth_code) -> FakeResponse:
                        calls["count"] += 1
                        raise make_http_error(
                            rec.url,
                            code,
                            {"error": {"code": "AuthenticationError", "message": "bad key"}},
                        )

                    c2 = FakeClock()
                    t2 = FakeVirusTotalTransport(clock=c2, handler=auth_fail_handler)
                    rc2, out2, err2 = _run_gate(
                        ["--dist-dir", str(dist)],
                        env={"VT_API_KEY": FAKE_API_KEY, "GITHUB_STEP_SUMMARY": str(summary)},
                        transport=t2,
                        clock=c2,
                    )
                    self.assertEqual(rc2, 1)
                    self.assertEqual(calls["count"], 1, f"HTTP {auth_code} must fail immediately without retries")
                    self.assertTrue(summary.is_file())
                    self.assertNotIn(FAKE_API_KEY, out2 + err2 + summary.read_text(encoding="utf-8"))

            # (c) Exhausted 5xx retries (> 3 retries) fails closed.
            calls_500 = {"count": 0}

            def always_500(rec: RecordedRequest) -> FakeResponse:
                calls_500["count"] += 1
                raise make_http_error(rec.url, 500, {"error": {"code": "InternalError"}})

            c3 = FakeClock()
            t3 = FakeVirusTotalTransport(clock=c3, handler=always_500)
            rc3, _o3, _e3 = _run_gate(
                ["--dist-dir", str(dist)],
                env={"VT_API_KEY": FAKE_API_KEY},
                transport=t3,
                clock=c3,
            )
            self.assertEqual(rc3, 1)
            self.assertEqual(calls_500["count"], 4)  # 1 initial + 3 retries

    def test_7_strict_pass_policy_and_poll_timeout_behavior(self):
        with tempfile.TemporaryDirectory() as tmp:
            dist = Path(tmp) / "dist"
            assets = _create_core_dist(dist)
            msi_sha = assets["7ZLAF-Studio-0.0.7.0-b1-x64.msi"][1]

            # (a) Strict pass/fail combinations on Microsoft verdict and malicious count.
            cases = [
                ("pass_suspicious_nonzero", {"malicious": 0, "suspicious": 3}, {"Microsoft": {"category": "undetected"}}, 0),
                ("fail_malicious_positive", {"malicious": 1, "suspicious": 0}, {"Microsoft": {"category": "undetected"}}, 1),
                ("fail_malicious_bool_false", {"malicious": False, "suspicious": 0}, {"Microsoft": {"category": "undetected"}}, 1),
                ("fail_malicious_string", {"malicious": "0", "suspicious": 0}, {"Microsoft": {"category": "undetected"}}, 1),
                ("fail_microsoft_malicious", {"malicious": 0, "suspicious": 0}, {"Microsoft": {"category": "malicious"}}, 1),
                ("fail_microsoft_unsupported", {"malicious": 0, "suspicious": 0}, {"Microsoft": {"category": "type-unsupported"}}, 1),
                ("fail_microsoft_missing", {"malicious": 0, "suspicious": 0}, {"Other": {"category": "undetected"}}, 1),
            ]
            clean_stats, clean_results = _clean_verdict()

            for label, target_stats, target_results, expected_rc in cases:
                with self.subTest(case=label):
                    summary = Path(tmp) / f"summary-{label}.md"

                    def handler(
                        rec: RecordedRequest,
                        ts: dict = target_stats,
                        tr: dict = target_results,
                    ) -> FakeResponse:
                        sha = rec.url.rsplit("/", 1)[-1]
                        if sha == msi_sha:
                            return FakeResponse(
                                200,
                                {"data": {"attributes": {"last_analysis_stats": ts, "last_analysis_results": tr}}},
                            )
                        return FakeResponse(
                            200,
                            {"data": {"attributes": {"last_analysis_stats": clean_stats, "last_analysis_results": clean_results}}},
                        )

                    clock = FakeClock()
                    transport = FakeVirusTotalTransport(clock=clock, handler=handler)
                    rc, out, err = _run_gate(
                        ["--dist-dir", str(dist)],
                        env={"VT_API_KEY": FAKE_API_KEY, "GITHUB_STEP_SUMMARY": str(summary)},
                        transport=transport,
                        clock=clock,
                    )
                    self.assertEqual(rc, expected_rc, f"{label}: stdout={out}\nstderr={err}")
                    self.assertTrue(summary.is_file())

            # (b) Phase 2 poll timeout fails closed while still writing summary with N/A score.
            summary_to = Path(tmp) / "summary-timeout.md"
            summary_out_to = Path(tmp) / "nested-to" / "vt-summary.md"

            def never_completes_handler(rec: RecordedRequest) -> FakeResponse:
                if rec.method == "GET" and rec.url.startswith("https://www.virustotal.com/api/v3/files/"):
                    raise make_http_error(rec.url, 404, {"error": {"code": "NotFoundError"}})
                if rec.method == "POST" and rec.url == "https://www.virustotal.com/api/v3/files":
                    filename, _ = _extract_multipart_file(rec)
                    return FakeResponse(200, {"data": {"id": f"aid-{filename}"}})
                if rec.method == "GET" and "/analyses/" in rec.url:
                    return FakeResponse(200, {"data": {"attributes": {"status": "queued"}}})
                self.fail(f"Unexpected request: {rec.method} {rec.url}")

            clock = FakeClock()
            transport = FakeVirusTotalTransport(clock=clock, handler=never_completes_handler)
            rc, _out, _err = _run_gate(
                ["--dist-dir", str(dist), "--poll-timeout-seconds", "30", "--summary-out", str(summary_out_to)],
                env={"VT_API_KEY": FAKE_API_KEY, "GITHUB_STEP_SUMMARY": str(summary_to)},
                transport=transport,
                clock=clock,
            )
            self.assertEqual(rc, 1)
            self.assertTrue(summary_to.is_file())
            self.assertTrue(summary_out_to.is_file())
            summary_text = summary_to.read_text(encoding="utf-8")
            summary_out_text = summary_out_to.read_text(encoding="utf-8")
            self.assertIn("https://www.virustotal.com/gui/file/", summary_text)
            self.assertIn("N/A", summary_text)
            self.assertIn("N/A", summary_out_text)
            self.assertNotIn(FAKE_API_KEY, summary_out_text)

    def test_8_detection_scores_summary_out_and_zero_secret_leakage(self):
        with tempfile.TemporaryDirectory() as tmp:
            dist = Path(tmp) / "dist"
            assets = _create_core_dist(dist)
            msi_sha = assets["7ZLAF-Studio-0.0.7.0-b1-x64.msi"][1]
            ps1_sha = assets["7ZLAF-Studio-Uninstall.ps1"][1]
            flatpak_sha = assets["7ZLAF-Studio-0.0.7.0-b1-x86_64.flatpak"][1]
            summary = Path(tmp) / "GITHUB_STEP_SUMMARY.md"
            summary.write_text("# Prior Step\n\nExisting output.\n\n", encoding="utf-8")
            summary_out = Path(tmp) / "nested" / "artifacts" / "virustotal-summary.md"

            def handler(rec: RecordedRequest) -> FakeResponse:
                sha = rec.url.rsplit("/", 1)[-1]
                if sha == msi_sha:
                    # 1 + 2 + 67 = 70 engines -> 1/70
                    return FakeResponse(
                        200,
                        {
                            "data": {
                                "attributes": {
                                    "last_analysis_stats": {"malicious": 1, "suspicious": 2, "undetected": 67},
                                    "last_analysis_results": {"Microsoft": {"category": "malicious"}},
                                }
                            }
                        },
                    )
                if sha == ps1_sha:
                    # 0 + 1 + 71 = 72 engines -> 0/72
                    return FakeResponse(
                        200,
                        {
                            "data": {
                                "attributes": {
                                    "last_analysis_stats": {"malicious": 0, "suspicious": 1, "undetected": 71},
                                    "last_analysis_results": {"Microsoft": {"category": "undetected"}},
                                }
                            }
                        },
                    )
                if sha == flatpak_sha:
                    # Partial stats with only malicious=0 -> stats_sum=0, fallback to len(results)=2 -> 0/2
                    return FakeResponse(
                        200,
                        {
                            "data": {
                                "attributes": {
                                    "last_analysis_stats": {"malicious": 0},
                                    "last_analysis_results": {
                                        "Microsoft": {"category": "undetected"},
                                        "OtherEngine": {"category": "undetected"},
                                    },
                                }
                            }
                        },
                    )
                stats, results = _clean_verdict(suspicious=0)
                return FakeResponse(
                    200,
                    {"data": {"attributes": {"last_analysis_stats": stats, "last_analysis_results": results}}},
                )

            clock = FakeClock()
            transport = FakeVirusTotalTransport(clock=clock, handler=handler)
            rc, out, err = _run_gate(
                ["--dist-dir", str(dist), "--summary-out", str(summary_out)],
                env={"VT_API_KEY": FAKE_API_KEY, "GITHUB_STEP_SUMMARY": str(summary)},
                transport=transport,
                clock=clock,
            )
            self.assertEqual(rc, 1)
            self.assertTrue(summary_out.is_file(), "--summary-out must create parent directories and write file on failure")
            summary_text = summary.read_text(encoding="utf-8")
            summary_out_text = summary_out.read_text(encoding="utf-8")

            self.assertIn("# Prior Step", summary_text)
            self.assertNotIn("# Prior Step", summary_out_text)

            for doc in (summary_text, summary_out_text):
                for col in (
                    "Asset",
                    "SHA-256",
                    "Detection Score",
                    "Suspicious",
                    "Microsoft Verdict",
                    "Status",
                    "VirusTotal Report",
                ):
                    self.assertIn(col, doc)
                for expected_score in ("1/70", "0/72", "0/2"):
                    self.assertIn(expected_score, doc)
                for _name, (_p, sha) in assets.items():
                    self.assertIn(f"https://www.virustotal.com/gui/file/{sha}", doc)

            self.assertNotIn(FAKE_API_KEY, out)
            self.assertNotIn(FAKE_API_KEY, err)
            self.assertNotIn(FAKE_API_KEY, summary_text)
            self.assertNotIn(FAKE_API_KEY, summary_out_text)

            # Also verify --summary-out writes N/A and leaks zero secrets on HTTP 401 error.
            err_summary_out = Path(tmp) / "err-dir" / "sub" / "vt-err.md"
            c_err = FakeClock()
            t_err = FakeVirusTotalTransport(
                clock=c_err,
                handler=lambda rec: (_ for _ in ()).throw(
                    make_http_error(rec.url, 401, {"error": {"code": "AuthenticationError", "message": "denied"}})
                ),
            )
            rc_err, out_err, err_err = _run_gate(
                ["--dist-dir", str(dist), "--summary-out", str(err_summary_out)],
                env={"VT_API_KEY": FAKE_API_KEY},
                transport=t_err,
                clock=c_err,
            )
            self.assertEqual(rc_err, 1)
            self.assertTrue(err_summary_out.is_file())
            err_summary_text = err_summary_out.read_text(encoding="utf-8")
            self.assertIn("N/A", err_summary_text)
            self.assertNotIn(FAKE_API_KEY, out_err + err_err + err_summary_text)

    def test_9_dist_discovery_core_optional_duplicates_and_sha256sums_ignored(self):
        stats, results = _clean_verdict()

        def ok_handler(_rec: RecordedRequest) -> FakeResponse:
            return FakeResponse(
                200,
                {"data": {"attributes": {"last_analysis_stats": stats, "last_analysis_results": results}}},
            )

        with tempfile.TemporaryDirectory() as tmp:
            # (a) 4 core + 1 optional APK + SHA256SUMS-*.txt ignored -> scans 5 assets.
            dist_all = Path(tmp) / "dist-all"
            _create_core_dist(
                dist_all,
                {
                    "7ZLAF-Player-V0.0.0.5-a.apk": b"apk-payload",
                    "SHA256SUMS-windows.txt": b"deadbeef  7ZLAF-Studio-0.0.7.0-b1-x64.msi\n",
                    "SHA256SUMS-linux.txt": b"deadbeef  7ZLAF-Studio-0.0.7.0-b1-x86_64.flatpak\n",
                },
            )
            clock = FakeClock()
            transport = FakeVirusTotalTransport(clock=clock, handler=ok_handler)
            summary = Path(tmp) / "summary-all.md"
            rc, out, err = _run_gate(
                ["--dist-dir", str(dist_all)],
                env={"VT_API_KEY": FAKE_API_KEY, "GITHUB_STEP_SUMMARY": str(summary)},
                transport=transport,
                clock=clock,
            )
            self.assertEqual(rc, 0, f"stdout={out}\nstderr={err}")
            self.assertEqual(len(transport.requests), 5)
            summary_text = summary.read_text(encoding="utf-8")
            self.assertNotIn("SHA256SUMS", summary_text)
            self.assertIn("flatpak", summary_text)
            self.assertIn("apk", summary_text)

            # (b) Missing any single core asset -> fails closed with 0 HTTP calls.
            core_names = [
                "7ZLAF-Studio-0.0.7.0-b1-x64.msi",
                "7ZLAF-Studio-Uninstall.ps1",
                "7ZLAF-Studio-0.0.7.0-b1-x86_64.flatpak",
                "7ZLAF-Studio-Uninstall.sh",
            ]
            for missing_name in core_names:
                with self.subTest(missing=missing_name):
                    dist_miss = Path(tmp) / f"dist-miss-{missing_name}"
                    _create_core_dist(dist_miss)
                    (dist_miss / missing_name).unlink()
                    c = FakeClock()
                    t = FakeVirusTotalTransport(clock=c, handler=ok_handler)
                    rc_m, _o, _e = _run_gate(
                        ["--dist-dir", str(dist_miss)],
                        env={"VT_API_KEY": FAKE_API_KEY},
                        transport=t,
                        clock=c,
                    )
                    self.assertEqual(rc_m, 1)
                    self.assertEqual(t.requests, [])

            # (c) Duplicate matches for required OR optional asset globs -> fails closed with 0 HTTP calls.
            dup_cases = [
                ("dup_msi", "7ZLAF-Studio-0.0.7.0-b2-x64.msi"),
                ("dup_flatpak", "7ZLAF-Studio-0.0.7.0-b2-x86_64.flatpak"),
                ("dup_apk", "7ZLAF-Player-V0.0.0.5-a.apk"),
            ]
            for label, extra_name in dup_cases:
                with self.subTest(dup=label):
                    dist_dup = Path(tmp) / f"dist-{label}"
                    _create_core_dist(dist_dup)
                    if label == "dup_apk":
                        (dist_dup / "7ZLAF-Player-V0.0.0.4-a.apk").write_bytes(b"apk1")
                        (dist_dup / extra_name).write_bytes(b"apk2")
                    else:
                        (dist_dup / extra_name).write_bytes(b"dup")
                    c = FakeClock()
                    t = FakeVirusTotalTransport(clock=c, handler=ok_handler)
                    rc_d, _o, _e = _run_gate(
                        ["--dist-dir", str(dist_dup)],
                        env={"VT_API_KEY": FAKE_API_KEY},
                        transport=t,
                        clock=c,
                    )
                    self.assertEqual(rc_d, 1)
                    self.assertEqual(t.requests, [])

            # (d) Stray forbidden *.AppImage asset -> fails closed with 0 HTTP calls.
            dist_forbidden = Path(tmp) / "dist-forbidden-appimage"
            _create_core_dist(
                dist_forbidden,
                {"7ZLAF-Studio-0.0.7.0-b1-x86_64.AppImage": b"stray-appimage"},
            )
            c_f = FakeClock()
            t_f = FakeVirusTotalTransport(clock=c_f, handler=ok_handler)
            rc_f, _o_f, err_f = _run_gate(
                ["--dist-dir", str(dist_forbidden)],
                env={"VT_API_KEY": FAKE_API_KEY},
                transport=t_f,
                clock=c_f,
            )
            self.assertEqual(rc_f, 1)
            self.assertIn("*.AppImage", err_f)
            self.assertEqual(t_f.requests, [])

    def test_10_release_packages_workflow_invariants_and_codeql_hygiene(self):
        workflow_path = REPO_ROOT / ".github" / "workflows" / "release-packages.yml"
        self.assertTrue(workflow_path.is_file(), f"Missing workflow file: {workflow_path}")
        raw = workflow_path.read_text(encoding="utf-8")
        lines = raw.splitlines()

        def _extract_top_section(key: str) -> str:
            start = None
            for idx, line in enumerate(lines):
                if re.match(rf"^{re.escape(key)}:\s*(#.*)?$", line):
                    start = idx
                    break
            if start is None:
                self.fail(f"Missing top-level '{key}:' section in release-packages.yml")
            end = len(lines)
            for idx in range(start + 1, len(lines)):
                if re.match(r"^[A-Za-z0-9_-]+:\s*", lines[idx]):
                    end = idx
                    break
            return "\n".join(lines[start:end])

        def _extract_job_section(jobs_text: str, job_id: str) -> str:
            job_lines = jobs_text.splitlines()
            start = None
            for idx, line in enumerate(job_lines):
                if re.match(rf"^  {re.escape(job_id)}:\s*(#.*)?$", line):
                    start = idx
                    break
            if start is None:
                self.fail(f"Missing job '{job_id}' under jobs: in release-packages.yml")
            end = len(job_lines)
            for idx in range(start + 1, len(job_lines)):
                if re.match(r"^  [A-Za-z0-9_-]+:\s*(#.*)?$", job_lines[idx]):
                    end = idx
                    break
            return "\n".join(job_lines[start:end])

        # 1. Triggers: push (branches: ['**'], no tags trigger), pull_request, workflow_dispatch
        on_block = _extract_top_section("on")
        self.assertRegex(on_block, r"(?m)^\s+push:\s*$")
        self.assertRegex(
            on_block,
            r"(?ms)branches:\s*(?:\[\s*['\"]?\*\*['\"]?\s*\]|\r?\n\s+-\s+['\"]?\*\*['\"]?)",
        )
        self.assertNotRegex(on_block, r"(?m)^\s+tags:\s*($|\[)")
        self.assertRegex(on_block, r"(?m)^\s+pull_request:\s*(#.*)?$")
        self.assertRegex(on_block, r"(?m)^\s+paths-ignore:\s*$")
        self.assertIn("**.md", on_block)
        self.assertIn("docs/**", on_block)
        self.assertRegex(on_block, r"(?m)^\s+workflow_dispatch:\s*(#.*)?$")

        # 2. Workflow-level concurrency isolates workflow_dispatch and never cancels workflow_dispatch or tag runs
        conc_block = _extract_top_section("concurrency")
        self.assertIn("group:", conc_block)
        self.assertIn("github.workflow", conc_block)
        self.assertIn("github.event_name == 'workflow_dispatch'", conc_block)
        self.assertIn("format('dispatch-{0}', github.run_id)", conc_block)
        self.assertIn("github.ref", conc_block)
        self.assertIn("cancel-in-progress:", conc_block)
        self.assertIn("github.event_name != 'workflow_dispatch'", conc_block)
        self.assertIn("github.ref_type != 'tag'", conc_block)

        jobs_block = _extract_top_section("jobs")

        # 3. virustotal-scan job invariants
        vt_job = _extract_job_section(jobs_block, "virustotal-scan")
        self.assertRegex(vt_job, r"needs:\s*\[.*windows-msi.*linux-packages.*android-apk.*\]")
        self.assertIn("!cancelled()", vt_job)
        self.assertIn("needs.windows-msi.result == 'success'", vt_job)
        self.assertIn("needs.linux-packages.result == 'success'", vt_job)
        self.assertIn("github.event_name != 'pull_request'", vt_job)
        self.assertIn("github.event.pull_request.head.repo.full_name == github.repository", vt_job)
        self.assertRegex(
            vt_job,
            r"(?m)^\s+permissions:\s*(?:\{\s*contents:\s*read\s*\}|\r?\n\s+contents:\s*read)\s*$",
        )
        self.assertIn("VT_API_KEY: ${{ secrets.VT_API_KEY }}", vt_job)
        self.assertIn("scripts/virustotal_gate.py", vt_job)
        self.assertIn("--dist-dir release-dist", vt_job)
        self.assertIn("--summary-out release-dist/virustotal-summary.md", vt_job)
        self.assertRegex(vt_job, r"actions/upload-artifact@v(?:[7-9]|\d{2,})\b")
        self.assertIn("name: virustotal-summary", vt_job)
        self.assertIn("release-dist/virustotal-summary.md", vt_job)
        self.assertIn("${{ !cancelled() }}", vt_job)

        # 4. virustotal-fork-notice job invariants
        fork_job = _extract_job_section(jobs_block, "virustotal-fork-notice")
        self.assertIn("!cancelled()", fork_job)
        self.assertIn("github.event_name == 'pull_request'", fork_job)
        self.assertIn("github.event.pull_request.head.repo.full_name != github.repository", fork_job)
        self.assertRegex(
            fork_job,
            r"(?m)^\s+permissions:\s*(?:\{\s*contents:\s*read\s*\}|\r?\n\s+contents:\s*read)\s*$",
        )
        self.assertIn("GITHUB_STEP_SUMMARY", fork_job)
        self.assertIn("VT_API_KEY", fork_job)

        # 5. windows-msi & publish-release job invariants (Option A: PS1 uninstaller)
        win_job = _extract_job_section(jobs_block, "windows-msi")
        self.assertIn("7ZLAF-Studio-Uninstall.ps1", win_job)
        self.assertNotIn("7ZLAF-Studio-Uninstall.exe", win_job)

        linux_job = _extract_job_section(jobs_block, "linux-packages")
        self.assertIn("fetch-depth: 0", linux_job)
        self.assertIn("SOURCE_DATE_EPOCH", linux_job)
        self.assertIn("build_linux_flatpak.sh", linux_job)
        self.assertNotIn("continue-on-error: true", linux_job)
        self.assertNotIn("appimagetool", linux_job)
        self.assertNotIn("build_linux_appimage.sh", linux_job)
        self.assertNotIn("SHA_FIRST", linux_job)
        self.assertNotIn("SHA_SECOND", linux_job)
        self.assertIn("compgen -G '*.AppImage'", linux_job)
        linux_upload = linux_job[linux_job.index("Upload Linux packages as workflow artifacts"):]
        self.assertIn("packaging/linux/dist/*.flatpak", linux_upload)
        self.assertNotIn("*.AppImage", linux_upload)

        pub_job = _extract_job_section(jobs_block, "publish-release")
        self.assertIn("7ZLAF-Studio-Uninstall.ps1", pub_job)
        self.assertNotIn("7ZLAF-Studio-Uninstall.exe", pub_job)
        self.assertIn("FLATPAK_FILE=\"$(first_match '*.flatpak')\"", pub_job)
        self.assertIn("test -n \"$FLATPAK_FILE\"", pub_job)
        self.assertIn("APPIMAGE_FILE=\"$(first_match '*.AppImage')\"", pub_job)
        self.assertIn("Unexpected AppImage artifact found", pub_job)
        self.assertRegex(pub_job, r"needs:\s*\[.*virustotal-scan.*\]")
        self.assertIn("needs.virustotal-scan.result == 'success'", pub_job)
        self.assertIn("github.ref_type == 'tag' || inputs.release_tag != ''", pub_job)
        self.assertIn("name: virustotal-summary", pub_job)
        self.assertIn("virustotal-summary.md", pub_job)
        self.assertIn("NOTES_FILE", pub_job)
        # Ensure virustotal-summary.md is never added to ASSETS or SHA256SUMS.txt
        for line in pub_job.splitlines():
            if "ASSETS+=" in line or "ASSETS=(" in line or "sha256sum" in line:
                self.assertNotIn("virustotal-summary", line)

        # 6. CodeQL actions check: no ${{ ... }} inside any run: script body
        i = 0
        while i < len(lines):
            line = lines[i]
            m = re.match(r"^(\s*)(?:-\s+)?run:\s*(.*)$", line)
            if not m:
                i += 1
                continue
            run_indent = len(m.group(1))
            rest = m.group(2).strip()
            if rest and not rest.startswith(("|", ">")):
                self.assertNotIn(
                    "${{",
                    rest,
                    f"CodeQL expression injection risk on single-line run at line {i + 1}: {line}",
                )
                i += 1
                continue
            i += 1
            while i < len(lines):
                body_line = lines[i]
                if body_line.strip() == "":
                    i += 1
                    continue
                body_indent = len(body_line) - len(body_line.lstrip(" "))
                if body_indent <= run_indent:
                    break
                self.assertNotIn(
                    "${{",
                    body_line,
                    f"CodeQL expression injection risk inside run block at line {i + 1}: {body_line}",
                )
                i += 1

    def test_11_workflows_use_node24_actions_and_latest_supported_jdk(self):
        workflows_dir = REPO_ROOT / ".github" / "workflows"
        workflow_files = sorted(workflows_dir.glob("*.yml"))
        self.assertGreaterEqual(len(workflow_files), 3)

        forbidden_node20_patterns = [
            (r"\bilammy/msvc-dev-cmd\b", "Use TheMrMilchmann/setup-msvc-dev@v4+ instead of ilammy/msvc-dev-cmd"),
            (r"\bactions/checkout@v[1-4]\b", "actions/checkout must be v5+ (v7+ preferred for Node 24)"),
            (r"\bactions/upload-artifact@v[1-5]\b", "actions/upload-artifact must be v6+ (v7+ preferred for Node 24)"),
            (r"\bactions/download-artifact@v[1-6]\b", "actions/download-artifact must be v7+ (v8+ preferred for Node 24)"),
            (r"\bactions/setup-python@v[1-5]\b", "actions/setup-python must be v6+ for Node 24"),
            (r"\bactions/setup-java@v[1-5]\b", "actions/setup-java must be v6+ for Node 24"),
            (r"\bactions/setup-node@v[1-4]\b", "actions/setup-node must be v5+ (v6+ preferred for Node 24)"),
            (r"\bandroid-actions/setup-android@v[1-3]\b", "android-actions/setup-android must be v4+ for Node 24"),
            (r"\bgithub/codeql-action/[a-z-]+@v[1-3]\b", "github/codeql-action must be v4+ for Node 24"),
        ]

        java_versions_found = 0
        for wf_path in workflow_files:
            content = wf_path.read_text(encoding="utf-8")
            for pattern, message in forbidden_node20_patterns:
                self.assertIsNone(
                    re.search(pattern, content),
                    f"{wf_path.name}: {message}",
                )

            for match in re.finditer(r"^\s*java-version:\s*['\"]?(\d+)(?:\.\d+)*['\"]?", content, re.MULTILINE):
                java_versions_found += 1
                major = int(match.group(1))
                self.assertGreaterEqual(
                    major,
                    25,
                    f"{wf_path.name}: java-version {match.group(1)!r} must be >= 25 (latest GH/CodeQL supported LTS)",
                )

            for match in re.finditer(r"^\s*node-version:\s*['\"]?(\d+)(?:\.\d+)*['\"]?", content, re.MULTILINE):
                major = int(match.group(1))
                self.assertGreaterEqual(
                    major,
                    24,
                    f"{wf_path.name}: node-version {match.group(1)!r} must be >= 24",
                )

        self.assertGreaterEqual(java_versions_found, 2, "Expected JDK setups in codeql.yml and release-packages.yml")

    def test_12_hash_first_lookup_flagging_engine_details_and_appimage_reproducibility(self):
        with tempfile.TemporaryDirectory() as tmp:
            dist = Path(tmp) / "dist"
            assets = _create_core_dist(dist)
            flatpak_sha = assets["7ZLAF-Studio-0.0.7.0-b1-x86_64.flatpak"][1]
            summary = Path(tmp) / "GITHUB_STEP_SUMMARY.md"
            summary_out = Path(tmp) / "vt-summary.md"

            def handler(rec: RecordedRequest) -> FakeResponse:
                if rec.method == "POST":
                    self.fail("Must evaluate existing HTTP 200 VT report without re-uploading")
                sha = rec.url.rsplit("/", 1)[-1]
                if sha == flatpak_sha:
                    return FakeResponse(
                        200,
                        {
                            "data": {
                                "attributes": {
                                    "last_analysis_stats": {
                                        "malicious": 1,
                                        "suspicious": 0,
                                        "undetected": 72,
                                    },
                                    "last_analysis_results": {
                                        "Microsoft": {
                                            "category": "malicious",
                                            "result": "Trojan:Linux/DemoHeuristic!MTB",
                                            "engine_update": "20261218",
                                        },
                                        "OtherEngine": {
                                            "category": "undetected",
                                            "result": None,
                                            "engine_update": "20261218",
                                        },
                                    },
                                }
                            }
                        },
                    )
                stats, results = _clean_verdict()
                return FakeResponse(
                    200,
                    {"data": {"attributes": {"last_analysis_stats": stats, "last_analysis_results": results}}},
                )

            clock = FakeClock()
            transport = FakeVirusTotalTransport(clock=clock, handler=handler)
            rc, out, err = _run_gate(
                ["--dist-dir", str(dist), "--summary-out", str(summary_out)],
                env={"VT_API_KEY": FAKE_API_KEY, "GITHUB_STEP_SUMMARY": str(summary)},
                transport=transport,
                clock=clock,
            )
            self.assertEqual(rc, 1)
            self.assertEqual(len(transport.requests), 4)
            self.assertFalse(any(r.method == "POST" for r in transport.requests))

            summary_text = summary.read_text(encoding="utf-8")
            summary_out_text = summary_out.read_text(encoding="utf-8")
            for text in (out, err, summary_text, summary_out_text):
                self.assertIn(flatpak_sha, text)
                self.assertIn(f"https://www.virustotal.com/gui/file/{flatpak_sha}", text)
                self.assertIn("Microsoft", text)
                self.assertIn("malicious", text)
                self.assertIn("Trojan:Linux/DemoHeuristic!MTB", text)
                self.assertIn("20261218", text)
                self.assertNotIn(FAKE_API_KEY, text)

        script_bytes = (REPO_ROOT / "packaging" / "linux" / "build_linux_appimage.sh").read_bytes()
        self.assertNotIn(b"\r\n", script_bytes, "build_linux_appimage.sh must keep Unix LF endings")
        script_text = script_bytes.decode("utf-8")
        self.assertIn("SOURCE_DATE_EPOCH", script_text)
        self.assertIn("touch -h -d", script_text)
        self.assertIn("env -u SOURCE_DATE_EPOCH", script_text)
        self.assertNotIn("--mksquashfs-opt -mkfs-time", script_text)
        self.assertIn("--mksquashfs-opt -all-time", script_text)
        self.assertIn("--mksquashfs-opt -processors", script_text)
        self.assertIn("--mksquashfs-opt 1", script_text)


if __name__ == "__main__":
    unittest.main()
