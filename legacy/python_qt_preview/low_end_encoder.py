"""Beta6 V6 .7ZLAF lossless audio encoder backends and resource-bounded concurrency engine.

Provides the four V6 encoder modes plus explicit ``classic`` backward compatibility while
preserving the standard ``.7ZLAF\\x05`` container, metadata/artwork layout, and bit-exact
SHA-256 PCM losslessness across 8/16/24/32-bit mono, stereo, and multichannel integer PCM:

* ``v6_standard`` (``V6 - Standard (8 Threads mode)``, default): replaces Low-End V5 Parallel
  with an 8-thread concurrency target clamped by OS CPU affinity and available RAM.
* ``v6_potato`` (``V6 - Potato (1 Thread Mode)``): retains the Low-End Compatible single-worker
  algorithm (``MAX_WORKERS = 1``, zero ``multiprocessing`` subprocesses, bounded 4-8 MiB LZMA2);
  never routes to ``classic``.
* ``v6_high`` (``V6 - High (1/2 CPU Mode)``): targets ``max(1, logical_threads // 2)`` threads
  using HWI logical thread count when available (or documented ``os.cpu_count()`` fallback),
  clamped by OS CPU affinity and available RAM.
* ``v6_experimental`` (``V6 - Experimental (ALL THE THREADS)``): targets all detected logical
  CPU threads ``max(1, logical_threads)`` (HWI preferred, ``os.cpu_count()`` fallback), clamped
  by OS CPU affinity and available RAM.
* ``classic`` (``Standard v5 (multi-core)``): preserved explicit legacy multi-process LZMA2
  stream-racing encoder; compression profile UI controls are enabled only in ``classic`` mode.
"""

from __future__ import annotations

import concurrent.futures
import ctypes
from dataclasses import dataclass
import glob as _glob
import hashlib
import io
import json
import lzma
import multiprocessing as mp
from multiprocessing import shared_memory as _mp_shm
import os
from pathlib import Path
import re
import struct
import subprocess
import sys
import tempfile
import threading
import time
import warnings
import wave
from collections.abc import Mapping
from typing import Any, Callable

import numpy as np

try:
    from PIL import Image as _PIL_Image, UnidentifiedImageError as _PIL_UnidentifiedImageError
except ImportError:  # pragma: no cover
    _PIL_Image = None
    _PIL_UnidentifiedImageError = OSError


ENCODER_BACKEND_CLASSIC = "classic"
ENCODER_BACKEND_V6_STANDARD = "v6_standard"
ENCODER_BACKEND_V6_POTATO = "v6_potato"
ENCODER_BACKEND_V6_HIGH = "v6_high"
ENCODER_BACKEND_V6_EXPERIMENTAL = "v6_experimental"

ENCODER_GENERATION_V6 = "V6"
ENCODER_TAG_GENERATION = "encoder_generation"
ENCODER_TAG_BACKEND = "encoder_backend"
ENCODER_TAG_MODE = "encoder_mode"
ENCODER_PROVENANCE_TAG_KEYS: tuple[str, ...] = (
    ENCODER_TAG_GENERATION,
    ENCODER_TAG_BACKEND,
    ENCODER_TAG_MODE,
)

LEGACY_BACKEND_ID_LOW_END = "low_end"
LEGACY_BACKEND_ID_LOW_END_PARALLEL = "low_end_parallel"

# Compatibility constants pointing to their direct V6 successors
ENCODER_BACKEND_LOW_END = ENCODER_BACKEND_V6_POTATO
ENCODER_BACKEND_LOW_END_PARALLEL = ENCODER_BACKEND_V6_STANDARD
DEFAULT_ENCODER_BACKEND = ENCODER_BACKEND_V6_STANDARD

V6_STANDARD_TARGET_THREADS = 8
V6_DEFAULT_EFFECTIVE_PROFILE = "Fast"

MAX_WORKERS = 1
USES_MULTIPROCESSING = False
STREAM_FRAMES_PER_CHUNK = 262144

PARALLEL_MAX_WORKERS_CAP = V6_STANDARD_TARGET_THREADS
PARALLEL_STAGE2_MAX_LZMA_STREAMS = 9
PARALLEL_MIN_TOTAL_RAM_BYTES = 3 * 1024 * 1024 * 1024
PARALLEL_MAIN_RESERVE_BYTES = 384 * 1024 * 1024
PARALLEL_PER_WORKER_BYTES = 160 * 1024 * 1024

_MODULE_DIR = os.path.dirname(os.path.abspath(__file__))


@dataclass(frozen=True)
class EncoderBackendSpec:
    id: str
    label: str
    short_label: str
    description: str
    max_workers: int | None
    max_dict_bytes: int | None
    uses_multiprocessing: bool
    supports_profile_selection: bool = False


@dataclass(frozen=True)
class LogicalCpuDetection:
    logical_cpus: int
    source: str
    provider: str
    cpu_models: tuple[str, ...] = ()
    detail: str = ""


@dataclass(frozen=True)
class ParallelWorkerBudget:
    logical_cpus: int
    affinity_cpus: int
    avail_memory_bytes: int | None
    total_memory_bytes: int | None
    cpu_cap: int
    memory_cap: int
    max_workers: int
    reason: str
    mode: str = ENCODER_BACKEND_V6_STANDARD
    mode_label: str = "V6 - Standard (8 Threads mode)"
    target_workers: int = V6_STANDARD_TARGET_THREADS
    logical_cpu_source: str = "os_fallback"
    logical_cpu_detail: str = ""
    clamped: bool = False
    clamp_reasons: tuple[str, ...] = ()

    def format_summary(self) -> str:
        src_tag = "HWI" if self.logical_cpu_source == "hwi" else "OS fallback"
        if self.clamped and self.clamp_reasons:
            clamp_txt = f"clamped from {self.target_workers} -> {self.max_workers} ({', '.join(self.clamp_reasons)})"
        else:
            clamp_txt = f"{self.max_workers}/{self.target_workers} target workers"
        return (
            f"{self.mode_label}: budget {clamp_txt} "
            f"[logical={self.logical_cpus} via {src_tag}, affinity={self.affinity_cpus}]"
        )


V6_ENCODER_BACKEND_SPECS: tuple[EncoderBackendSpec, ...] = (
    EncoderBackendSpec(
        id=ENCODER_BACKEND_V6_STANDARD,
        label="V6 - Standard (8 Threads mode)",
        short_label="V6 Standard (8T)",
        description=(
            "Default V6 parallel .7ZLAF v5 encoder replacing Low-End V5 Parallel. "
            "Targets 8 worker threads (clamped by OS CPU affinity and available RAM, "
            "with worker BLAS/OpenMP pinned to 1 thread to prevent nested oversubscription), "
            "shared-memory Rice pilot evaluation, bounded 4-8 MiB LZMA2 dictionaries, "
            "and SHA-256 lossless verification. Concurrency target, not guaranteed CPU %."
        ),
        max_workers=V6_STANDARD_TARGET_THREADS,
        max_dict_bytes=8 * 1024 * 1024,
        uses_multiprocessing=True,
        supports_profile_selection=False,
    ),
    EncoderBackendSpec(
        id=ENCODER_BACKEND_V6_POTATO,
        label="V6 - Potato (1 Thread Mode)",
        short_label="V6 Potato (1T)",
        description=(
            "Single-thread V6 .7ZLAF v5 encoder retaining the Low-End Compatible single-worker "
            "algorithm (1 worker, zero multiprocessing subprocesses, 256K-frame source decode "
            "chunks, baseline CPU Cholesky LPC + grouped Sign-LMS, calibrated Rice partitioning, "
            "and bounded 4-8 MiB LZMA2 dictionaries; never routes to classic). "
            "Produces bit-exact .7ZLAF v5 files readable by all v5 decoders."
        ),
        max_workers=MAX_WORKERS,
        max_dict_bytes=8 * 1024 * 1024,
        uses_multiprocessing=USES_MULTIPROCESSING,
        supports_profile_selection=False,
    ),
    EncoderBackendSpec(
        id=ENCODER_BACKEND_V6_HIGH,
        label="V6 - High (1/2 CPU Mode)",
        short_label="V6 High (1/2 CPU)",
        description=(
            "Parallel V6 .7ZLAF v5 encoder targeting half of detected logical CPU threads "
            "(minimum 1; prefers bundled HWI logical thread count with documented os.cpu_count() "
            "fallback), clamped by OS CPU affinity and available RAM with zero nested BLAS "
            "oversubscription. Concurrency target, not guaranteed CPU %."
        ),
        max_workers=None,
        max_dict_bytes=8 * 1024 * 1024,
        uses_multiprocessing=True,
        supports_profile_selection=False,
    ),
    EncoderBackendSpec(
        id=ENCODER_BACKEND_V6_EXPERIMENTAL,
        label="V6 - Experimental (ALL THE THREADS)",
        short_label="V6 Experimental (ALL)",
        description=(
            "Parallel V6 .7ZLAF v5 encoder targeting all detected logical CPU threads "
            "(prefers bundled HWI logical thread count with documented os.cpu_count() fallback), "
            "clamped by OS CPU affinity and available RAM safety limits with zero nested BLAS "
            "oversubscription. Concurrency target, not guaranteed CPU %."
        ),
        max_workers=None,
        max_dict_bytes=8 * 1024 * 1024,
        uses_multiprocessing=True,
        supports_profile_selection=False,
    ),
)

CLASSIC_ENCODER_BACKEND_SPEC = EncoderBackendSpec(
    id=ENCODER_BACKEND_CLASSIC,
    label="Standard v5 (multi-core)",
    short_label="Standard v5",
    description=(
        "Classic .7ZLAF v5 encoder using multi-process worker pools "
        "and parallel LZMA2 stream racing across CPU cores (supports Fast/Aggressive/Insane "
        "compression profile selection)."
    ),
    max_workers=None,
    max_dict_bytes=128 * 1024 * 1024,
    uses_multiprocessing=True,
    supports_profile_selection=True,
)

ENCODER_BACKEND_SPECS: tuple[EncoderBackendSpec, ...] = (
    *V6_ENCODER_BACKEND_SPECS,
    CLASSIC_ENCODER_BACKEND_SPEC,
)

LEGACY_ENCODER_BACKEND_ALIASES: dict[str, str] = {
    LEGACY_BACKEND_ID_LOW_END_PARALLEL: ENCODER_BACKEND_V6_STANDARD,
    LEGACY_BACKEND_ID_LOW_END: ENCODER_BACKEND_V6_POTATO,
}

CANONICAL_ENCODER_BACKENDS_BY_ID: dict[str, EncoderBackendSpec] = {
    spec.id: spec for spec in ENCODER_BACKEND_SPECS
}

ENCODER_BACKENDS_BY_ID: dict[str, EncoderBackendSpec] = {
    **CANONICAL_ENCODER_BACKENDS_BY_ID,
    LEGACY_BACKEND_ID_LOW_END_PARALLEL: CANONICAL_ENCODER_BACKENDS_BY_ID[ENCODER_BACKEND_V6_STANDARD],
    LEGACY_BACKEND_ID_LOW_END: CANONICAL_ENCODER_BACKENDS_BY_ID[ENCODER_BACKEND_V6_POTATO],
}

ENCODER_BACKEND_LABEL_TO_ID: dict[str, str] = {
    **{spec.label: spec.id for spec in ENCODER_BACKEND_SPECS},
    "Low-end compatible v5 (single-worker, lower memory)": ENCODER_BACKEND_V6_POTATO,
    "Low-end v5 parallel (CPU/RAM-bounded multi-core)": ENCODER_BACKEND_V6_STANDARD,
}

V6_ENCODER_BACKENDS_BY_ID: dict[str, EncoderBackendSpec] = {
    spec.id: spec for spec in V6_ENCODER_BACKEND_SPECS
}

V6_ENCODER_BACKENDS_BY_LABEL: dict[str, EncoderBackendSpec] = {
    spec.label: spec for spec in V6_ENCODER_BACKEND_SPECS
}


def normalize_encoder_backend(backend: str | None) -> str:
    """Validate and resolve an encoder backend identifier or legacy alias without silent fallback."""
    if backend is None:
        return DEFAULT_ENCODER_BACKEND
    key = str(backend).strip()
    if key in CANONICAL_ENCODER_BACKENDS_BY_ID:
        return key
    if key in LEGACY_ENCODER_BACKEND_ALIASES:
        return LEGACY_ENCODER_BACKEND_ALIASES[key]
    if key in ENCODER_BACKEND_LABEL_TO_ID:
        return ENCODER_BACKEND_LABEL_TO_ID[key]
    if key in ENCODER_BACKENDS_BY_ID:
        return ENCODER_BACKENDS_BY_ID[key].id
    valid = ", ".join(sorted(ENCODER_BACKENDS_BY_ID))
    raise ValueError(f"Unknown encoder backend: {backend!r} (expected one of: {valid})")


def resolve_saved_encoder_backend(saved_backend: str | None) -> tuple[str, bool, str]:
    """Resolve a persisted backend setting cleanly, migrating legacy IDs and flagging invalid values."""
    raw = str(saved_backend or "").strip()
    if not raw:
        return DEFAULT_ENCODER_BACKEND, False, ""
    try:
        return normalize_encoder_backend(raw), False, ""
    except ValueError:
        default_spec = get_encoder_backend_spec(DEFAULT_ENCODER_BACKEND)
        return (
            DEFAULT_ENCODER_BACKEND,
            True,
            f"Unrecognized saved encoder backend '{raw}' was ignored; using {default_spec.label}.",
        )


def get_encoder_backend_spec(backend: str | None) -> EncoderBackendSpec:
    resolved = normalize_encoder_backend(backend)
    return ENCODER_BACKENDS_BY_ID[resolved]


def is_v6_family_backend(backend: str | None) -> bool:
    return normalize_encoder_backend(backend) in (
        ENCODER_BACKEND_V6_STANDARD,
        ENCODER_BACKEND_V6_POTATO,
        ENCODER_BACKEND_V6_HIGH,
        ENCODER_BACKEND_V6_EXPERIMENTAL,
    )


def is_v6_parallel_backend(backend: str | None) -> bool:
    return normalize_encoder_backend(backend) in (
        ENCODER_BACKEND_V6_STANDARD,
        ENCODER_BACKEND_V6_HIGH,
        ENCODER_BACKEND_V6_EXPERIMENTAL,
    )


def is_low_end_family_backend(backend: str | None) -> bool:
    return is_v6_family_backend(backend)


def apply_encoder_provenance_tags(
    tags: Mapping[str, Any] | None,
    backend: str | None,
) -> dict[str, str]:
    """Prepare clean container JSON tags with authoritative encoder provenance for ``backend``.

    Stale provenance keys inherited from a source track's metadata are always stripped first.
    Newly encoded V6 outputs persist ``encoder_generation="V6"``, canonical ``encoder_backend``,
    and exact ``encoder_mode`` label; ``classic`` outputs leave provenance keys absent.
    """
    resolved = normalize_encoder_backend(backend)
    clean_tags: dict[str, str] = {}
    if isinstance(tags, Mapping):
        for k, v in tags.items():
            key_s = str(k).strip()
            val_s = str(v).strip() if v is not None else ""
            if key_s and val_s:
                clean_tags[key_s] = val_s
    for prov_key in ENCODER_PROVENANCE_TAG_KEYS:
        clean_tags.pop(prov_key, None)
    spec = V6_ENCODER_BACKENDS_BY_ID.get(resolved)
    if spec is not None:
        clean_tags[ENCODER_TAG_GENERATION] = ENCODER_GENERATION_V6
        clean_tags[ENCODER_TAG_BACKEND] = spec.id
        clean_tags[ENCODER_TAG_MODE] = spec.label
    return clean_tags


def resolve_decoded_v6_encoder_spec(
    tags: Mapping[str, Any] | None,
) -> EncoderBackendSpec | None:
    """Safely resolve stored V6 encoder provenance from decoded ``.7ZLAF`` v5 container tags.

    Uses only stored metadata in the file (never current Studio/Qt runtime settings) and
    ignores unmarked legacy v5 files, ``classic`` tags, or arbitrary unsupported tag values.
    """
    if not isinstance(tags, Mapping):
        return None
    raw_gen = str(tags.get(ENCODER_TAG_GENERATION) or "").strip()
    raw_backend = str(tags.get(ENCODER_TAG_BACKEND) or "").strip()
    raw_mode = str(tags.get(ENCODER_TAG_MODE) or "").strip()

    if raw_gen and raw_gen.upper() != ENCODER_GENERATION_V6:
        return None

    if raw_backend:
        mapped_id = LEGACY_ENCODER_BACKEND_ALIASES.get(raw_backend, raw_backend)
        return V6_ENCODER_BACKENDS_BY_ID.get(mapped_id)

    if raw_gen.upper() == ENCODER_GENERATION_V6 and raw_mode:
        return V6_ENCODER_BACKENDS_BY_LABEL.get(raw_mode)

    return None


def preserve_existing_v5_provenance_tags(
    existing_tags: Mapping[str, Any] | None,
    updated_tags: Mapping[str, Any] | None,
) -> dict[str, str]:
    """Sanitize edited tags while preserving the existing file's audio encoder provenance."""
    clean_tags: dict[str, str] = {}
    if isinstance(updated_tags, Mapping):
        for k, v in updated_tags.items():
            key_s = str(k).strip()
            val_s = str(v).strip() if v is not None else ""
            if key_s and val_s:
                clean_tags[key_s] = val_s
    for prov_key in ENCODER_PROVENANCE_TAG_KEYS:
        clean_tags.pop(prov_key, None)
    existing_spec = resolve_decoded_v6_encoder_spec(existing_tags)
    if existing_spec is not None:
        clean_tags[ENCODER_TAG_GENERATION] = ENCODER_GENERATION_V6
        clean_tags[ENCODER_TAG_BACKEND] = existing_spec.id
        clean_tags[ENCODER_TAG_MODE] = existing_spec.label
    return clean_tags


def format_v5_decoded_mode_label(
    tags: Mapping[str, Any] | None,
    avg_order: float,
    ent_tag: str,
    decoder_impl: str,
) -> str:
    """Format playback ``mode_label`` from stored container provenance without mislabeling v5/V6."""
    order_val = float(avg_order)
    spec = resolve_decoded_v6_encoder_spec(tags)
    if spec is not None:
        return f"{spec.label}: Cov-LPC ({order_val:.1f}) + Cross + 2-LMS + {ent_tag} [{decoder_impl}]"
    return f"v5 Cov-LPC ({order_val:.1f}) + Cross + 2-LMS + {ent_tag} [{decoder_impl}]"


def unpack_v5_container_sections(core, data: bytes) -> dict[str, Any]:
    """Unpack a ``.7ZLAF`` v5 container into header, JSON tags, artwork, and compressed audio payload."""
    magic_len = len(core.MAGIC_V5)
    if len(data) < core.HDR_V5_SIZE or data[:magic_len] != core.MAGIC_V5:
        raise ValueError("Invalid .7ZLAF v5 container header.")
    fields = struct.unpack(core.HDR_V5_FMT, data[magic_len : core.HDR_V5_SIZE])
    tag_len = int(fields[10])
    art_len = int(fields[11])
    tag_start = core.HDR_V5_SIZE
    tag_end = tag_start + tag_len
    art_end = tag_end + art_len
    if art_end > len(data):
        raise ValueError("Truncated .7ZLAF v5 metadata/artwork section.")
    tag_bytes = data[tag_start:tag_end]
    parsed_tags: dict[str, Any] = {}
    if tag_len > 0:
        loaded = json.loads(tag_bytes.decode("utf-8", errors="ignore"))
        if isinstance(loaded, dict):
            parsed_tags = loaded
    return {
        "magic": data[:magic_len],
        "header_fields": fields,
        "audio_header_fields": fields[:10],
        "tag_len": tag_len,
        "art_len": art_len,
        "tag_bytes": tag_bytes,
        "tags": parsed_tags,
        "art_bytes_stored": data[tag_end:art_end],
        "audio_payload": data[art_end:],
    }


def backend_supports_profile_selection(backend: str | None) -> bool:
    """Return True iff the compression profile UI section should be enabled for ``backend``."""
    spec = get_encoder_backend_spec(backend)
    return bool(spec.supports_profile_selection)


def resolve_effective_encoder_profile(
    backend: str | None,
    stored_profile: str | None = None,
) -> str:
    """Return the effective encoding profile while preserving stored user profile state.

    Compression profile UI controls are enabled ONLY for ``classic`` (``Standard v5 (multi-core)``).
    When any V6 mode is selected, UI profile controls are disabled/grayed out and encoding uses
    ``V6_DEFAULT_EFFECTIVE_PROFILE`` (``"Fast"``) deterministically without deleting or mutating
    the user's stored ``classic`` profile choice.
    """
    if not backend_supports_profile_selection(backend):
        return V6_DEFAULT_EFFECTIVE_PROFILE
    candidate = str(stored_profile or "").strip()
    return candidate if candidate else V6_DEFAULT_EFFECTIVE_PROFILE


def default_studio_encoder_settings_path() -> Path:
    """Return the local per-user JSON settings path for classic 7ZLAF Studio."""
    override = os.environ.get("Z7_STUDIO_SETTINGS_PATH", "").strip()
    if override:
        return Path(override).expanduser()
    if sys.platform == "win32":
        base = os.environ.get("LOCALAPPDATA") or os.environ.get("APPDATA") or os.path.expanduser("~")
        return Path(base) / "TenPandaBNM" / "7ZLAFStudio" / "encoder_settings.json"
    cfg_home = os.environ.get("XDG_CONFIG_HOME") or os.path.join(os.path.expanduser("~"), ".config")
    return Path(cfg_home) / "7zlaf-studio" / "encoder_settings.json"


def load_studio_encoder_settings(
    settings_path: str | Path | None = None,
    *,
    available_profiles: tuple[str, ...] | list[str] = (),
) -> dict[str, object]:
    """Load persisted classic Studio encoder backend and stored classic profile without silent loss."""
    path = Path(settings_path) if settings_path is not None else default_studio_encoder_settings_path()
    raw_backend: str | None = None
    raw_profile: str | None = None
    raw_workers: int | None = None
    warning_msgs: list[str] = []

    if path.is_file():
        try:
            payload = json.loads(path.read_text(encoding="utf-8"))
            if isinstance(payload, dict):
                if payload.get("encoder_backend") is not None:
                    raw_backend = str(payload.get("encoder_backend"))
                if payload.get("classic_profile") is not None:
                    raw_profile = str(payload.get("classic_profile"))
                elif payload.get("compression_profile") is not None:
                    raw_profile = str(payload.get("compression_profile"))
                mw = payload.get("max_workers_override")
                if mw is not None:
                    if not isinstance(mw, bool) and isinstance(mw, int) and mw >= 1:
                        raw_workers = mw
                    else:
                        warning_msgs.append(f"Ignored invalid saved max_workers_override {mw!r}.")
        except (OSError, ValueError, TypeError) as exc:
            warning_msgs.append(f"Could not read saved encoder settings ({exc}); using defaults.")

    resolved_backend, invalid_backend, backend_warn = resolve_saved_encoder_backend(raw_backend)
    if backend_warn:
        warning_msgs.append(backend_warn)

    default_prof = available_profiles[0] if available_profiles else V6_DEFAULT_EFFECTIVE_PROFILE
    stored_profile = (raw_profile or "").strip() or default_prof
    if available_profiles and stored_profile not in available_profiles:
        matched = next(
            (cand for cand in available_profiles if cand.lower().startswith(stored_profile.lower())),
            None,
        )
        if matched is not None:
            stored_profile = matched
        else:
            warning_msgs.append(
                f"Unrecognized saved compression profile '{stored_profile}' was ignored; using {default_prof}."
            )
            stored_profile = default_prof

    return {
        "path": str(path),
        "encoder_backend": resolved_backend,
        "raw_saved_backend": raw_backend,
        "invalid_saved_backend": invalid_backend,
        "stored_profile": stored_profile,
        "effective_profile": resolve_effective_encoder_profile(resolved_backend, stored_profile),
        "supports_profile_selection": backend_supports_profile_selection(resolved_backend),
        "max_workers_override": raw_workers,
        "warning": " ".join(warning_msgs),
    }


def save_studio_encoder_settings(
    encoder_backend: str,
    stored_profile: str | None = None,
    *,
    max_workers_override: int | None = None,
    settings_path: str | Path | None = None,
) -> Path:
    """Atomically persist classic Studio encoder backend while preserving stored classic profile."""
    resolved_backend = normalize_encoder_backend(encoder_backend)
    if max_workers_override is not None:
        if isinstance(max_workers_override, bool) or not isinstance(max_workers_override, int) or max_workers_override < 1:
            raise ValueError(f"max_workers_override must be a positive integer, got {max_workers_override!r}")

    path = Path(settings_path) if settings_path is not None else default_studio_encoder_settings_path()
    existing: dict[str, object] = {}
    if path.is_file():
        try:
            loaded = json.loads(path.read_text(encoding="utf-8"))
            if isinstance(loaded, dict):
                existing = dict(loaded)
        except (OSError, ValueError):
            existing = {}

    preserved_profile = (
        str(stored_profile).strip()
        if stored_profile is not None and str(stored_profile).strip()
        else str(existing.get("classic_profile") or existing.get("compression_profile") or V6_DEFAULT_EFFECTIVE_PROFILE)
    )
    existing["schema_version"] = 2
    existing["encoder_backend"] = resolved_backend
    existing["classic_profile"] = preserved_profile
    if max_workers_override is not None:
        existing["max_workers_override"] = max_workers_override
    elif "max_workers_override" in existing and max_workers_override is None:
        existing.pop("max_workers_override", None)

    path.parent.mkdir(parents=True, exist_ok=True)
    fd, tmp_name = tempfile.mkstemp(prefix=".encoder-settings-", suffix=".tmp", dir=str(path.parent))
    try:
        with os.fdopen(fd, "w", encoding="utf-8", newline="\n") as handle:
            json.dump(existing, handle, indent=2, sort_keys=True)
            handle.write("\n")
        os.replace(tmp_name, path)
    except BaseException:
        try:
            os.remove(tmp_name)
        except OSError:
            pass
        raise
    return path


def encoder_backend_notice_text(
    backend: str | None,
    *,
    hwinfo_report: str | None = None,
) -> str:
    resolved = normalize_encoder_backend(backend)
    spec = get_encoder_backend_spec(resolved)
    if resolved == ENCODER_BACKEND_V6_POTATO:
        cpu_det = detect_logical_cpu_threads(hwinfo_report=hwinfo_report)
        src_lbl = "HWI" if cpu_det.source == "hwi" else "OS fallback"
        return (
            f"Uses {spec.label} — Low-End Compatible single-worker algorithm "
            f"(1 worker target, zero worker subprocesses, 256K-frame decode chunks, "
            f"bounded 4-8 MiB LZMA2 dictionary, SHA-256 verification; detected {cpu_det.logical_cpus} logical threads via {src_lbl}). "
            "Compression profile selection is fixed in V6 modes; stored Classic profile is preserved. "
            "Existing files are never overwritten.\n"
            "Cancellation takes effect at streaming block/chunk boundaries; completed files are retained."
        )
    if is_v6_parallel_backend(resolved):
        budget = detect_parallel_worker_budget(backend=resolved, hwinfo_report=hwinfo_report)
        src_lbl = "HWI" if budget.logical_cpu_source == "hwi" else "OS fallback"
        clamp_note = (
            f" Resource clamp active: target {budget.target_workers} -> {budget.max_workers} worker(s) "
            f"({', '.join(budget.clamp_reasons)})."
            if budget.clamped
            else ""
        )
        return (
            f"Uses {spec.label} (target {budget.target_workers} thread(s), resolved budget {budget.max_workers} worker(s); "
            f"{budget.logical_cpus} logical threads via {src_lbl}, {budget.affinity_cpus} OS-affinity CPUs; "
            f"256K-frame streaming chunks, shared-memory Rice pilot, bounded 4-8 MiB LZMA2 streams, "
            f"worker BLAS pinned to 1 thread, SHA-256 verification).{clamp_note} "
            "Thread counts are concurrency targets, not guaranteed CPU %. "
            "Compression profile selection is disabled in V6 modes (stored Classic profile is preserved). "
            "Existing files are never overwritten.\n"
            "Cancellation stops worker pools and cleans staging buffers promptly; completed files are retained."
        )
    return (
        "Uses Standard v5 (multi-core) classic encoder with Fast/Aggressive/Insane compression profile selection "
        "and SHA-256 lossless verification. Existing files are never overwritten.\n"
        "Cancellation takes effect at codec stage boundaries; completed files are retained."
    )


LOW_END_PROFILES: dict[str, dict] = {
    "Fast": {
        "super_block": 8192,
        "min_block": 2048,
        "merge_16k": False,
        "max_order": 36,
        "cross_radius": 6,
        "use_lms": True,
        "part_size": 256,
        "cand_part_sizes": (128, 256, 512),
        "preset": 6,
        "nice_len": 160,
        "depth": 0,
        "max_dict": 4 * 1024 * 1024,
        "art_max_dict": 1 * 1024 * 1024,
        "test_rem_lzma": True,
    },
    "Aggressive": {
        "super_block": 16384,
        "min_block": 2048,
        "merge_16k": False,
        "max_order": 48,
        "cross_radius": 8,
        "use_lms": True,
        "part_size": 128,
        "cand_part_sizes": (128, 256, 512),
        "preset": 7,
        "nice_len": 224,
        "depth": 0,
        "max_dict": 6 * 1024 * 1024,
        "art_max_dict": 2 * 1024 * 1024,
        "test_rem_lzma": True,
    },
    "Insane": {
        "super_block": 16384,
        "min_block": 2048,
        "merge_16k": False,
        "max_order": 64,
        "cross_radius": 10,
        "use_lms": True,
        "part_size": 128,
        "cand_part_sizes": (128, 256, 512),
        "preset": 8,
        "nice_len": 273,
        "depth": 0,
        "max_dict": 8 * 1024 * 1024,
        "art_max_dict": 2 * 1024 * 1024,
        "test_rem_lzma": True,
    },
}

_MASK64 = np.uint64(0xFFFFFFFFFFFFFFFF)
_SHIFTS_U64 = [np.arange(k, dtype=np.uint64) for k in range(25)]


def resolve_low_end_profile(profile_name: str) -> tuple[str, dict]:
    name = str(profile_name or "").strip()
    if name in LOW_END_PROFILES:
        return name, LOW_END_PROFILES[name]
    for short_name, cfg in LOW_END_PROFILES.items():
        if name.startswith(short_name + " v5 "):
            return short_name, cfg
    raise ValueError(f"Unknown compression profile: {profile_name}")


def _pcm_chunk_to_int64(pcm_chunk: bytes, sample_width: int, channels: int) -> np.ndarray:
    if sample_width == 1:
        arr = np.frombuffer(pcm_chunk, dtype=np.uint8).astype(np.int64) - 128
    elif sample_width == 2:
        arr = np.frombuffer(pcm_chunk, dtype="<i2").astype(np.int64)
    elif sample_width == 3:
        raw = np.frombuffer(pcm_chunk, dtype=np.uint8).reshape(-1, 3)
        arr = (
            raw[:, 0].astype(np.int64)
            | (raw[:, 1].astype(np.int64) << 8)
            | (raw[:, 2].astype(np.int64) << 16)
        )
        arr = np.where(arr >= 0x800000, arr - 0x1000000, arr)
    elif sample_width == 4:
        arr = np.frombuffer(pcm_chunk, dtype="<i4").astype(np.int64)
    else:
        raise ValueError(f"Unsupported sample width: {sample_width * 8}-bit")
    return arr.reshape(-1, channels)


_WAV_SUBFORMAT_PCM = b"\x01\x00\x00\x00\x00\x00\x10\x00\x80\x00\x00\xaa\x00\x38\x9b\x71"
_WAV_SUBFORMAT_IEEE_FLOAT = b"\x03\x00\x00\x00\x00\x00\x10\x00\x80\x00\x00\xaa\x00\x38\x9b\x71"


def _parse_positive_int(value) -> int:
    if value is None:
        return 0
    try:
        parsed = int(str(value).strip())
    except (ValueError, TypeError):
        return 0
    return parsed if parsed > 0 else 0


def _parse_nonneg_int(value) -> int:
    if value is None:
        return 0
    try:
        parsed = int(str(value).strip())
    except (ValueError, TypeError):
        return 0
    return parsed if parsed >= 0 else 0


def _read_bounded_stderr(err_fp, limit: int = 1024) -> str:
    try:
        err_fp.flush()
        err_fp.seek(0)
        raw = err_fp.read(max(limit * 4, 4096))
    except OSError:
        return ""
    text = raw.decode("utf-8", errors="replace").strip()
    if not text:
        return ""
    compact = " | ".join(line.strip() for line in text.splitlines() if line.strip())
    return compact[:limit]


def _probe_riff_wav(src_path: str) -> dict:
    """Validate RIFF/WAVE headers, chunk bounds, and distinguish integer PCM from IEEE float WAV."""
    base = os.path.basename(src_path)
    with open(src_path, "rb") as fp:
        file_size = os.fstat(fp.fileno()).st_size
        hdr = fp.read(12)
        if len(hdr) < 12:
            raise ValueError(f"Invalid or truncated WAV header in '{base}'.")
        magic, _riff_size, wave_id = struct.unpack("<4sI4s", hdr)
        if magic == b"RF64" and wave_id == b"WAVE":
            return {"kind": "non_pcm_wav"}
        if magic != b"RIFF" or wave_id != b"WAVE":
            raise ValueError(f"Invalid WAV header in '{base}': expected RIFF/WAVE container.")

        fmt_info = None
        data_offset = None
        data_size = None
        while True:
            chdr = fp.read(8)
            if not chdr:
                break
            if len(chdr) < 8:
                raise ValueError(f"Truncated RIFF chunk header in '{base}'.")
            cid, csize = struct.unpack("<4sI", chdr)
            cstart = fp.tell()
            if cid == b"fmt ":
                if csize < 16 or cstart + csize > file_size:
                    raise ValueError(f"Invalid or truncated WAV fmt chunk in '{base}'.")
                fbuf = fp.read(csize)
                fmt_tag, ch, sr, _byte_rate, block_align, bits_per_sample = struct.unpack("<HHIIHH", fbuf[:16])
                if ch <= 0 or sr <= 0:
                    raise ValueError(f"Invalid WAV format in '{base}': channels={ch}, sample_rate={sr}.")
                eff_tag = fmt_tag
                if fmt_tag == 0xFFFE:
                    if csize < 40:
                        raise ValueError(f"Truncated WAVE_FORMAT_EXTENSIBLE fmt chunk in '{base}'.")
                    subformat = fbuf[24:40]
                    if subformat == _WAV_SUBFORMAT_PCM:
                        eff_tag = 1
                    elif subformat == _WAV_SUBFORMAT_IEEE_FLOAT:
                        eff_tag = 3
                fmt_info = (fmt_tag, eff_tag, ch, sr, block_align, bits_per_sample)
            elif cid == b"data":
                if fmt_info is None:
                    raise ValueError(f"Malformed WAV '{base}': data chunk precedes fmt chunk.")
                data_offset = cstart
                data_size = csize
                if data_size <= 0:
                    raise ValueError(f"Source WAV '{base}' contains 0 audio bytes.")
                if data_offset + data_size > file_size:
                    raise ValueError(
                        f"Truncated WAV audio in '{base}': data chunk declares {data_size} bytes at offset "
                        f"{data_offset}, but file size is {file_size} bytes."
                    )
                break
            else:
                if cstart + csize > file_size:
                    raise ValueError(f"Truncated RIFF chunk in '{base}'.")
            next_pos = cstart + csize + (csize & 1)
            fp.seek(min(next_pos, file_size))

    if fmt_info is None or data_offset is None or data_size is None:
        raise ValueError(f"Invalid or truncated WAV file '{base}': missing fmt or data chunk.")

    fmt_tag, eff_tag, ch, sr, block_align, bits_per_sample = fmt_info
    if eff_tag == 1 and bits_per_sample in (8, 16, 24, 32):
        sw = bits_per_sample // 8
        fb = ch * sw
        if block_align != fb:
            raise ValueError(f"Invalid WAV block align in '{base}': expected {fb}, got {block_align}.")
        if data_size % fb != 0:
            raise ValueError(
                f"Truncated WAV PCM data in '{base}': {data_size} bytes is not a multiple of {fb}-byte frame size."
            )
        return {
            "kind": "int_pcm",
            "fmt_tag": fmt_tag,
            "channels": ch,
            "sample_width": sw,
            "sample_rate": sr,
            "num_frames": data_size // fb,
            "data_offset": data_offset,
            "data_size": data_size,
        }

    return {
        "kind": "non_pcm_wav",
        "eff_tag": eff_tag,
        "channels": ch,
        "sample_rate": sr,
        "bits_per_sample": bits_per_sample,
    }


def _iter_soundfile_chunks(core, src_path: str, chunk_frames: int, check_cancel: Callable[[], None]):
    """Stream lossless/PCM/float inputs via libsndfile matching classic ``decode_any_audio`` widths."""
    base = os.path.basename(src_path)
    try:
        audio_ctx = core.sf.SoundFile(src_path)
    except (OSError, RuntimeError, ValueError) as err:
        raise ValueError(f"Failed to open audio stream '{base}' with libsndfile: {err}") from err

    with audio_ctx as audio:
        sr = int(audio.samplerate)
        ch = int(audio.channels)
        total_frames = int(audio.frames)
        if sr <= 0 or ch <= 0:
            raise ValueError(f"Invalid audio format in '{base}': sample_rate={sr}, channels={ch}.")
        if total_frames <= 0:
            raise ValueError(f"Source audio '{base}' contains 0 frames.")

        subtype = (audio.subtype or "").upper()
        is_float_subtype = any(tok in subtype for tok in ("FLOAT", "DOUBLE", "VORBIS", "OPUS", "MPEG"))
        if "24" in subtype:
            sw = 3
        elif "32" in subtype and ("PCM" in subtype or "ALAC" in subtype):
            sw = 4
        else:
            sw = 2

        info = {"channels": ch, "sample_width": sw, "sample_rate": sr, "num_frames": total_frames}
        remaining = total_frames
        while remaining > 0:
            check_cancel()
            take = min(chunk_frames, remaining)
            try:
                if sw == 3:
                    arr = audio.read(take, dtype="int32", always_2d=True)
                    raw = arr.astype("<i4", copy=False).view(np.uint8).reshape(-1, 4)[:, 1:].tobytes()
                elif sw == 4:
                    arr = audio.read(take, dtype="int32", always_2d=True)
                    raw = arr.astype("<i4", copy=False).tobytes()
                elif is_float_subtype:
                    arr = audio.read(take, dtype="float64", always_2d=True)
                    raw = np.clip(np.rint(arr * 32768.0), -32768.0, 32767.0).astype("<i2").tobytes()
                else:
                    arr = audio.read(take, dtype="int16", always_2d=True)
                    raw = arr.astype("<i2", copy=False).tobytes()
            except (OSError, RuntimeError, ValueError) as err:
                raise ValueError(f"Audio decode failed while reading '{base}': {err}") from err

            got = int(arr.shape[0])
            if got <= 0:
                raise ValueError(
                    f"Truncated audio stream in '{base}': header declared {total_frames} frames, "
                    f"but EOF occurred after {total_frames - remaining} frames."
                )
            remaining -= got
            yield info, _pcm_chunk_to_int64(raw, sw, ch), raw

        if remaining != 0:
            raise ValueError(
                f"Truncated audio stream in '{base}': {remaining} declared frames missing at EOF."
            )


def _iter_ffmpeg_chunks(
    core,
    src_path: str,
    chunk_frames: int,
    check_cancel: Callable[[], None],
    work_dir: str | None = None,
):
    """Stream audio via FFmpeg with explicit ffprobe format checks, temp-file stderr, and zero post-yield fallback."""
    base = os.path.basename(src_path)
    probe = core._ffprobe_info(src_path)
    check_cancel()
    streams = probe.get("streams") if isinstance(probe, dict) else None
    a_stream = next((s for s in (streams or []) if s.get("codec_type") == "audio"), None)
    if not a_stream:
        raise RuntimeError(
            f"Cannot determine source audio format for '{base}': ffprobe returned no audio stream."
        )

    sr = _parse_positive_int(a_stream.get("sample_rate"))
    ch = _parse_positive_int(a_stream.get("channels"))
    if sr <= 0 or ch <= 0:
        raise ValueError(
            f"Missing or invalid source format metadata for '{base}' "
            f"(sample_rate={a_stream.get('sample_rate')!r}, channels={a_stream.get('channels')!r}); "
            "refusing to assume default 44100 Hz / 2ch."
        )

    codec_l = str(a_stream.get("codec_name") or "").lower()
    sfmt = str(a_stream.get("sample_fmt") or "").lower()
    raw_bits = _parse_nonneg_int(a_stream.get("bits_per_raw_sample")) or _parse_nonneg_int(a_stream.get("bits_per_sample"))
    if raw_bits == 24 or "s24" in codec_l or sfmt in ("s24", "s24p"):
        out_fmt, sw = "s24le", 3
    elif (raw_bits == 32 and sfmt in ("s32", "s32p")) or codec_l in ("pcm_s32le", "pcm_s32be"):
        out_fmt, sw = "s32le", 4
    else:
        out_fmt, sw = "s16le", 2

    try:
        dur_est = float(a_stream.get("duration") or (probe.get("format") or {}).get("duration") or 0.0)
    except (ValueError, TypeError):
        dur_est = 0.0
    est_frames = int(dur_est * sr) if dur_est > 0 else 0

    cmd = [
        core.FFMPEG_BIN, "-v", "error", "-i", src_path, "-vn", "-map", "0:a:0",
        "-ac", str(ch), "-ar", str(sr), "-f", out_fmt, "-acodec", f"pcm_{out_fmt}", "-",
    ]
    fb = ch * sw
    target_bytes = chunk_frames * fb
    temp_dir = work_dir if (work_dir and os.path.isdir(work_dir)) else os.getcwd()

    with tempfile.TemporaryFile(mode="w+b", dir=temp_dir) as err_fp:
        proc = subprocess.Popen(
            cmd,
            stdout=subprocess.PIPE,
            stderr=err_fp,
            creationflags=core.subprocess_flags(),
        )
        yielded_any = False
        carry = bytearray()
        try:
            info = {"channels": ch, "sample_width": sw, "sample_rate": sr, "num_frames": est_frames}
            while True:
                check_cancel()
                buf = proc.stdout.read(min(262144, max(65536, target_bytes - len(carry))))
                if not buf:
                    break
                carry.extend(buf)
                while len(carry) >= target_bytes:
                    raw = bytes(carry[:target_bytes])
                    del carry[:target_bytes]
                    yielded_any = True
                    yield info, _pcm_chunk_to_int64(raw, sw, ch), raw
            proc.wait(timeout=10)
            stderr_msg = _read_bounded_stderr(err_fp)
            if proc.returncode != 0:
                detail = f": {stderr_msg}" if stderr_msg else "."
                raise RuntimeError(
                    f"FFmpeg failed decoding '{base}' (exit code {proc.returncode}){detail}"
                )
            if len(carry) % fb != 0:
                raise ValueError(
                    f"FFmpeg output for '{base}' ended with a partial PCM frame "
                    f"({len(carry)} trailing bytes for {fb}-byte frame size)."
                )
            if carry:
                raw = bytes(carry)
                carry.clear()
                yielded_any = True
                yield info, _pcm_chunk_to_int64(raw, sw, ch), raw
            if not yielded_any:
                detail = f": {stderr_msg}" if stderr_msg else "."
                raise ValueError(f"FFmpeg decoded 0 audio frames from '{base}'{detail}")
        finally:
            if proc.stdout is not None:
                proc.stdout.close()
            if proc.poll() is None:
                proc.kill()
                proc.wait(timeout=5)


def _iter_source_audio_chunks(
    core,
    src_path: str,
    chunk_frames: int,
    check_cancel: Callable[[], None],
    work_dir: str | None = None,
):
    """Yield ``(header_info, int64_frames_chunk, raw_pcm_bytes_chunk)`` with strict input validation."""
    if not os.path.isfile(src_path):
        raise FileNotFoundError(f"Source audio file not found: {src_path}")

    ext = os.path.splitext(src_path)[1].lower()
    base = os.path.basename(src_path)
    check_cancel()

    if ext == ".7zlaf":
        src_meta, pcm_data = core.decode_7zlaf(src_path)
        ch = _parse_positive_int(src_meta.get("channels"))
        sw = _parse_positive_int(src_meta.get("sample_width"))
        sr = _parse_positive_int(src_meta.get("sample_rate"))
        total_frames = _parse_positive_int(src_meta.get("num_frames"))
        if ch <= 0 or sw not in (1, 2, 3, 4) or sr <= 0 or total_frames <= 0:
            raise ValueError(f"Invalid .7ZLAF source audio metadata in '{base}'.")
        fb = ch * sw
        if len(pcm_data) != total_frames * fb:
            raise ValueError(
                f"Truncated or mismatched .7ZLAF PCM payload in '{base}': expected {total_frames * fb} bytes, "
                f"got {len(pcm_data)} bytes."
            )
        info = {"channels": ch, "sample_width": sw, "sample_rate": sr, "num_frames": total_frames}
        mv = memoryview(pcm_data)
        for start in range(0, total_frames, chunk_frames):
            check_cancel()
            end = min(total_frames, start + chunk_frames)
            raw = bytes(mv[start * fb : end * fb])
            yield info, _pcm_chunk_to_int64(raw, sw, ch), raw
        return

    if ext == ".wav":
        wav_meta = _probe_riff_wav(src_path)
        if wav_meta["kind"] == "int_pcm":
            ch = wav_meta["channels"]
            sw = wav_meta["sample_width"]
            sr = wav_meta["sample_rate"]
            total_frames = wav_meta["num_frames"]
            fb = ch * sw
            info = {"channels": ch, "sample_width": sw, "sample_rate": sr, "num_frames": total_frames}
            if wav_meta["fmt_tag"] == 1:
                try:
                    wf = wave.open(src_path, "rb")
                except (wave.Error, EOFError) as err:
                    raise ValueError(f"Invalid or truncated WAV file '{base}': {err}") from err
                with wf:
                    remaining = total_frames
                    while remaining > 0:
                        check_cancel()
                        take = min(chunk_frames, remaining)
                        try:
                            raw = wf.readframes(take)
                        except (wave.Error, EOFError) as err:
                            raise ValueError(f"WAV read failed in '{base}': {err}") from err
                        if not raw:
                            raise ValueError(
                                f"Truncated WAV audio in '{base}': header declared {total_frames} frames, "
                                f"but EOF occurred after {total_frames - remaining} frames."
                            )
                        if len(raw) % fb != 0:
                            raise ValueError(
                                f"Truncated WAV PCM frame in '{base}': got {len(raw)} bytes for {fb}-byte frame size."
                            )
                        got = len(raw) // fb
                        remaining -= got
                        yield info, _pcm_chunk_to_int64(raw, sw, ch), raw
                    if remaining != 0:
                        raise ValueError(
                            f"Truncated WAV audio in '{base}': {remaining} declared frames missing at EOF."
                        )
                return

            with open(src_path, "rb") as fp:
                fp.seek(wav_meta["data_offset"])
                remaining = total_frames
                while remaining > 0:
                    check_cancel()
                    take = min(chunk_frames, remaining)
                    raw = fp.read(take * fb)
                    if not raw:
                        raise ValueError(
                            f"Truncated WAV audio in '{base}': header declared {total_frames} frames, "
                            f"but EOF occurred after {total_frames - remaining} frames."
                        )
                    if len(raw) % fb != 0:
                        raise ValueError(
                            f"Truncated WAV PCM frame in '{base}': got {len(raw)} bytes for {fb}-byte frame size."
                        )
                    got = len(raw) // fb
                    remaining -= got
                    yield info, _pcm_chunk_to_int64(raw, sw, ch), raw
                if remaining != 0:
                    raise ValueError(
                        f"Truncated WAV audio in '{base}': {remaining} declared frames missing at EOF."
                    )
            return

    if getattr(core, "HAS_SOUNDFILE", False) and ext in (".flac", ".aif", ".aiff", ".wav"):
        yield from _iter_soundfile_chunks(core, src_path, chunk_frames, check_cancel)
        return

    if getattr(core, "FFMPEG_BIN", None):
        yield from _iter_ffmpeg_chunks(core, src_path, chunk_frames, check_cancel, work_dir=work_dir)
        return

    if getattr(core, "HAS_SOUNDFILE", False):
        yield from _iter_soundfile_chunks(core, src_path, chunk_frames, check_cancel)
        return

    raise RuntimeError(
        f"Cannot decode '{base}': neither libsndfile (soundfile) nor FFmpeg is available for '{ext or 'unknown'}' audio."
    )


def _exact_cov_1d(xf: np.ndarray, p: int) -> tuple[np.ndarray, np.ndarray, float]:
    """Compute exact finite-window covariance ``G = Xs.T @ Xs`` and ``rhs = Xs.T @ y``
    in ``O(p * n + p^2)`` time without allocating an ``(n, p)`` 2D sliding-window matrix.
    """
    n = len(xf)
    y_target = xf[p:n]
    y_energy = float(y_target @ y_target)
    rhs = np.empty(p, dtype=np.float64)
    for j in range(p):
        rhs[j] = float(y_target @ xf[p - 1 - j : n - 1 - j])
    G = np.empty((p, p), dtype=np.float64)
    G[0, 0] = y_energy + float(xf[p - 1] * xf[p - 1] - xf[n - 1] * xf[n - 1])
    for j in range(1, p):
        val = rhs[j - 1] + float(xf[p - 1] * xf[p - 1 - j] - xf[n - 1] * xf[n - 1 - j])
        G[0, j] = val
        G[j, 0] = val
    for i in range(1, p):
        xi_h = float(xf[p - 1 - i])
        xi_t = float(xf[n - 1 - i])
        G[i, i] = G[i - 1, i - 1] + xi_h * xi_h - xi_t * xi_t
        for j in range(i + 1, p):
            val = G[i - 1, j - 1] + xi_h * float(xf[p - 1 - j]) - xi_t * float(xf[n - 1 - j])
            G[i, j] = val
            G[j, i] = val
    return G, rhs, y_energy


def _exact_cross_cov(xf: np.ndarray, yf_pad: np.ndarray, p: int, c_taps: int, G_xx: np.ndarray, rhs_x: np.ndarray):
    """Build exact joint covariance blocks ``G_xy`` and ``G_yy`` via boundary recurrence."""
    n = len(xf)
    y_target = xf[p:n]
    # Cross columns j = 0..c_taps-1 are yf_pad[p + j : n + j]
    rhs_y = np.empty(c_taps, dtype=np.float64)
    for j in range(c_taps):
        rhs_y[j] = float(y_target @ yf_pad[p + j : n + j])

    G_yy = np.empty((c_taps, c_taps), dtype=np.float64)
    y0 = yf_pad[p : n]
    G_yy[0, 0] = float(y0 @ y0)
    for j in range(1, c_taps):
        val = float(y0 @ yf_pad[p + j : n + j])
        G_yy[0, j] = val
        G_yy[j, 0] = val
    for i in range(1, c_taps):
        yi_drop = float(yf_pad[p + i - 1])
        yi_add = float(yf_pad[n + i - 1])
        G_yy[i, i] = G_yy[i - 1, i - 1] - yi_drop * yi_drop + yi_add * yi_add
        for j in range(i + 1, c_taps):
            val = G_yy[i - 1, j - 1] - yi_drop * float(yf_pad[p + j - 1]) + yi_add * float(yf_pad[n + j - 1])
            G_yy[i, j] = val
            G_yy[j, i] = val

    # G_xy[i, j] = xf[p - 1 - i : n - 1 - i] @ yf_pad[p + j : n + j]
    # Notice G_xy[i - 1, j + 1] shares the exact offset (i + j + 1), shifted by +1 sample:
    # G_xy[i, j] = G_xy[i - 1, j + 1] + xf[p - 1 - i]*yf_pad[p + j] - xf[n - 1 - i]*yf_pad[n + j] for j < c_taps - 1.
    G_xy = np.empty((p, c_taps), dtype=np.float64)
    x_row0 = xf[p - 1 : n - 1]
    for j in range(c_taps):
        G_xy[0, j] = float(x_row0 @ yf_pad[p + j : n + j])
    y_last_col = yf_pad[p + c_taps - 1 : n + c_taps - 1]
    for i in range(1, p):
        G_xy[i, c_taps - 1] = float(xf[p - 1 - i : n - 1 - i] @ y_last_col)
        xi_h = float(xf[p - 1 - i])
        xi_t = float(xf[n - 1 - i])
        for j in range(c_taps - 1):
            G_xy[i, j] = G_xy[i - 1, j + 1] + xi_h * float(yf_pad[p + j]) - xi_t * float(yf_pad[n + j])

    return G_xy, G_yy, rhs_y


def _quantize_coeffs_candidates(a: np.ndarray) -> list[tuple[np.ndarray, int]]:
    if a.size == 0:
        return [(np.empty(0, dtype=np.int16), 0)]
    max_abs = float(np.max(np.abs(a)))
    if not np.isfinite(max_abs) or max_abs < 1e-9:
        return []
    bits = int(np.ceil(np.log2(max_abs + 1e-12)))
    top_shift = min(15, max(0, 15 - bits))
    while top_shift >= 0:
        q = np.rint(a * (1 << top_shift)).astype(np.int64)
        if np.max(np.abs(q)) <= 32767:
            break
        top_shift -= 1
    if top_shift < 0:
        return []
    out = [(np.rint(a * (1 << top_shift)).astype(np.int16), top_shift)]
    if top_shift >= 2:
        s2 = top_shift - 1
        q2 = np.rint(a * (1 << s2)).astype(np.int64)
        if np.max(np.abs(q2)) <= 32767 and np.any(q2 != 0):
            out.append((q2.astype(np.int16), s2))
    return out


def _apply_joint_lpc_residuals(
    x: np.ndarray,
    q_self: np.ndarray,
    q_cross: np.ndarray,
    shift: int,
    y_pad: np.ndarray | None,
) -> np.ndarray:
    p, c, n = len(q_self), len(q_cross), len(x)
    if p == 0 and c == 0:
        return x.copy()
    if n <= p:
        return np.empty(0, dtype=np.int64)
    # Use exact float64 SIMD accumulation when guaranteed < 2^52 (always true for <=24-bit PCM)
    max_x = int(np.max(np.abs(x))) if n else 0
    max_y = int(np.max(np.abs(y_pad))) if (c > 0 and y_pad is not None and len(y_pad)) else 0
    if max(max_x, max_y) < (1 << 29) and (p + c) <= 96:
        xf = x.astype(np.float64)
        acc_f = np.zeros(n - p, dtype=np.float64)
        for k in range(p):
            qk = float(q_self[k])
            if qk != 0.0:
                acc_f += qk * xf[p - 1 - k : n - 1 - k]
        if c > 0 and y_pad is not None:
            yf = y_pad.astype(np.float64)
            for j in range(c):
                qj = float(q_cross[j])
                if qj != 0.0:
                    acc_f += qj * yf[p + j : n + j]
        acc = acc_f.astype(np.int64)
    else:
        acc = np.zeros(n - p, dtype=np.int64)
        for k in range(p):
            qk = int(q_self[k])
            if qk:
                acc += qk * x[p - 1 - k : n - 1 - k]
        if c > 0 and y_pad is not None:
            for j in range(c):
                qj = int(q_cross[j])
                if qj:
                    acc += qj * y_pad[p + j : n + j]
    acc >>= shift
    return x[p:] - acc


def _estimate_res_bits_calibrated(res: np.ndarray, part_size: int) -> float:
    """Fast calibrated bit-cost estimator modeling Nibble-Rice + LZMA2 + escape overhead."""
    n = len(res)
    if n == 0:
        return 0.0
    zz = ((res << 1) ^ (res >> 63)).astype(np.uint64)
    cost = 0.0
    n_full = n // part_size
    if n_full > 0:
        mat = zz[: n_full * part_size].reshape(n_full, part_size)
        means = mat.mean(axis=1)
        k_arr = np.clip(
            np.where(means > 0.75, np.floor(np.log2(np.maximum(means * 0.58, 1e-9))), 0.0),
            0,
            24,
        ).astype(np.uint64)
        q = mat >> k_arr[:, None]
        qm = np.minimum(q, np.uint64(15)).mean(axis=1)
        esc_cnt = (q >= np.uint64(15)).sum(axis=1)
        pm = np.maximum(qm, 1e-12)
        h_q = np.where(qm > 1e-12, (pm + 1.0) * np.log2(pm + 1.0) - pm * np.log2(pm), 0.0)
        cost += float(np.sum(part_size * (k_arr + 0.94 * h_q + 0.08) + esc_cnt * 7.2 + 2.4))
    rem = n % part_size
    if rem > 0:
        tail = zz[n_full * part_size :]
        m = float(tail.mean())
        k = int(np.clip(np.floor(np.log2(max(m * 0.58, 1e-9))), 0, 24)) if m > 0.75 else 0
        q = tail >> np.uint64(k)
        qm = float(np.minimum(q, np.uint64(15)).mean())
        esc_cnt = int(np.sum(q >= np.uint64(15)))
        hq = ((qm + 1.0) * np.log2(qm + 1.0) - qm * np.log2(qm)) if qm > 1e-12 else 0.0
        cost += rem * (k + 0.94 * hq + 0.08) + esc_cnt * 7.2 + 2.4
    return cost


def _solve_triangular_upper(U: np.ndarray, b: np.ndarray) -> np.ndarray:
    """Back-substitution for small upper-triangular ``(p, p)`` system ``U @ x = b``."""
    p = len(b)
    x = np.empty(p, dtype=np.float64)
    for i in range(p - 1, -1, -1):
        s = float(b[i])
        if i + 1 < p:
            s -= float(U[i, i + 1 :] @ x[i + 1 :])
        x[i] = s / float(U[i, i])
    return x


def _solve_triangular_lower(L: np.ndarray, b: np.ndarray) -> np.ndarray:
    """Forward-substitution for small lower-triangular ``(p, p)`` system ``L @ z = b``."""
    p = len(b)
    z = np.empty(p, dtype=np.float64)
    for i in range(p):
        s = float(b[i])
        if i > 0:
            s -= float(L[i, :i] @ z[:i])
        z[i] = s / float(L[i, i])
    return z


def _find_best_lpc_channel(
    x: np.ndarray,
    max_order: int,
    sample_width: int,
    part_size: int,
    y_ref: np.ndarray | None = None,
    cross_radius: int = 0,
):
    n = len(x)
    overhead_base = 24.0
    best_order = best_cross = best_shift = 0
    best_qs = np.empty(0, dtype=np.int16)
    best_qc = np.empty(0, dtype=np.int16)
    best_res = x.copy()
    best_cost = overhead_base + _estimate_res_bits_calibrated(best_res, part_size)

    if n <= 4:
        return best_order, best_cross, best_shift, best_qs, best_qc, x[:0], best_res, best_cost

    if np.all(x == x[0]):
        if x[0] != 0:
            q1 = np.array([1], dtype=np.int16)
            r1 = np.zeros(n - 1, dtype=np.int64)
            c1 = overhead_base + 14.0 + sample_width * 8.0
            if c1 < best_cost:
                return 1, 0, 0, q1, best_qc, x[:1].copy(), r1, c1
        return best_order, best_cross, best_shift, best_qs, best_qc, x[:0], best_res, best_cost

    # Test classic FLAC fixed integer predictors (orders 1..4, shift=0) cheaply
    d1 = x[1:] - x[:-1]
    d2 = d1[1:] - d1[:-1]
    d3 = d2[1:] - d2[:-1]
    d4 = d3[1:] - d3[:-1]
    fixed_cands = (
        (1, np.array([1], dtype=np.int16), d1),
        (2, np.array([2, -1], dtype=np.int16), d2),
        (3, np.array([3, -3, 1], dtype=np.int16), d3),
        (4, np.array([4, -6, 4, -1], dtype=np.int16), d4),
    )
    best_fixed_p, best_fixed_q, best_fixed_r = min(
        fixed_cands, key=lambda item: float(np.sum(np.abs(item[2])))
    )
    fixed_cost = (
        overhead_base
        + best_fixed_p * 8.0
        + best_fixed_p * sample_width * 7.5
        + _estimate_res_bits_calibrated(best_fixed_r, part_size)
    )
    if fixed_cost < best_cost:
        best_cost = fixed_cost
        best_order, best_cross, best_shift = best_fixed_p, 0, 0
        best_qs, best_res = best_fixed_q, best_fixed_r

    eff_p = min(max_order, n - 8)
    if eff_p < 2:
        warmup = x[:best_order].copy() if best_order > 0 else np.empty(0, dtype=np.int64)
        return best_order, best_cross, best_shift, best_qs, best_qc, warmup, best_res, best_cost

    xf = x.astype(np.float64)
    G_xx, rhs_x, y_energy = _exact_cov_1d(xf, eff_p)
    if y_energy <= 1e-12:
        warmup = x[:best_order].copy() if best_order > 0 else np.empty(0, dtype=np.int64)
        return best_order, best_cross, best_shift, best_qs, best_qc, warmup, best_res, best_cost

    M = n - eff_p
    diag_mean = float(np.mean(np.diag(G_xx)))
    candidates_w: list[tuple[float, int, int, np.ndarray]] = []

    # Single Cholesky factorization screens ALL self-LPC orders 1..eff_p at once!
    for reg in (1e-7, 2e-5):
        G_reg = G_xx.copy()
        G_reg.flat[:: eff_p + 1] += diag_mean * reg + 1e-9
        try:
            L_chol = np.linalg.cholesky(G_reg)
        except np.linalg.LinAlgError:
            continue
        z = _solve_triangular_lower(L_chol, rhs_x)
        sses = np.maximum(1e-12, y_energy - np.cumsum(z * z))
        orders_grid = np.arange(1, eff_p + 1, dtype=np.float64)
        mdls = 0.5 * M * np.log2(sses / M) + orders_grid * (11.5 + sample_width * 7.0)
        # Pick the top 2 distinct orders for this regularization
        order_ranks = np.argsort(mdls)
        picked = []
        for idx_p in order_ranks:
            p = int(idx_p) + 1
            if all(abs(p - prev_p) >= 3 for prev_p in picked):
                w = _solve_triangular_upper(L_chol[:p, :p].T, z[:p])
                if np.all(np.isfinite(w)):
                    candidates_w.append((float(mdls[idx_p]), p, 0, w))
                    picked.append(p)
                if len(picked) >= (2 if reg == 1e-7 else 1):
                    break
        if candidates_w and reg == 1e-7:
            break

    # Cross-channel stereo refinement ONLY when residual still correlates with y_ref
    use_cross = (y_ref is not None) and (cross_radius > 0) and (n > eff_p + 2 * cross_radius + 8)
    y_pad = None
    if use_cross:
        c_taps = 2 * cross_radius + 1
        y_pad = np.pad(y_ref, (cross_radius, cross_radius), mode="constant")
        yf_pad = y_pad.astype(np.float64)
        # Quick correlation gate between best current residual and reference channel
        probe_res = best_res
        off_r = n - len(probe_res)
        y_aligned = yf_pad[cross_radius + off_r : cross_radius + n]
        denom = float((probe_res.astype(np.float64) @ probe_res.astype(np.float64)) * (y_aligned @ y_aligned))
        r2_corr = (float(probe_res.astype(np.float64) @ y_aligned) ** 2 / denom) if denom > 1e-12 else 0.0
        # Also check lag +/-2 correlation
        if r2_corr < 0.012 and len(probe_res) > 16:
            y_l2 = yf_pad[cross_radius + off_r - 2 : cross_radius + n - 2]
            d2_den = float((probe_res.astype(np.float64) @ probe_res.astype(np.float64)) * (y_l2 @ y_l2))
            if d2_den > 1e-12:
                r2_corr = max(r2_corr, float(probe_res.astype(np.float64) @ y_l2) ** 2 / d2_den)
        if r2_corr >= 0.012:
            G_xy, G_yy, rhs_y = _exact_cross_cov(xf, yf_pad, eff_p, c_taps, G_xx, rhs_x)
            best_self_orders = sorted({p for _, p, hc, _ in candidates_w if hc == 0} | {min(16, eff_p)})[:2]
            y_diag_mean = float(np.mean(np.diag(G_yy))) if c_taps else 0.0
            joint_reg = max(diag_mean, y_diag_mean) * 1e-6 + 1e-9
            for p in best_self_orders:
                dim = p + c_taps
                G_j = np.empty((dim, dim), dtype=np.float64)
                G_j[:p, :p] = G_xx[:p, :p]
                G_j[:p, p:] = G_xy[:p, :]
                G_j[p:, :p] = G_xy[:p, :].T
                G_j[p:, p:] = G_yy
                G_j.flat[:: dim + 1] += joint_reg
                rhs_j = np.concatenate((rhs_x[:p], rhs_y))
                try:
                    w_j = np.linalg.solve(G_j, rhs_j)
                except np.linalg.LinAlgError:
                    continue
                if np.all(np.isfinite(w_j)):
                    sse_j = max(1e-12, y_energy - float(w_j @ rhs_j))
                    mdl_j = 0.5 * M * np.log2(sse_j / M) + dim * 11.5 + p * sample_width * 7.0
                    candidates_w.append((mdl_j, p, 1, w_j))

    candidates_w.sort(key=lambda item: item[0])
    for _, p, hc, w in candidates_w[:3]:
        q_opts = _quantize_coeffs_candidates(w)
        for q_all, shift in q_opts[:2]:
            q_s = q_all[:p]
            q_c = q_all[p:] if hc else np.empty(0, dtype=np.int16)
            res = _apply_joint_lpc_residuals(x, q_s, q_c, shift, y_pad if hc else None)
            coeff_bits = float(np.sum(np.log2(np.abs(q_all).astype(np.float64) + 2.0)) * 1.35 + len(q_all) * 2.5)
            cost = overhead_base + coeff_bits + p * sample_width * 6.5 + _estimate_res_bits_calibrated(res, part_size)
            if cost < best_cost:
                best_cost = cost
                best_order, best_cross, best_shift = p, hc, shift
                best_qs, best_qc, best_res = q_s, q_c, res

    warmup = x[:best_order].copy() if best_order > 0 else np.empty(0, dtype=np.int64)
    return best_order, best_cross, best_shift, best_qs, best_qc, warmup, best_res, best_cost


def _encode_single_block(
    blk: np.ndarray,
    max_order: int,
    cross_radius: int,
    sample_width: int,
    part_size: int,
) -> dict:
    blen, channels = blk.shape
    if channels == 2:
        L = blk[:, 0]
        R = blk[:, 1]
        S = L - R
        M = R + (S >> 1)

        rL0 = _find_best_lpc_channel(L, max_order, sample_width, part_size)
        rR0 = _find_best_lpc_channel(R, max_order, sample_width, part_size)
        rM0 = _find_best_lpc_channel(M, max_order, sample_width, part_size)
        rS0 = _find_best_lpc_channel(S, max_order, sample_width, part_size)

        lr_indep_cost = rL0[7] + rR0[7] + 32.0
        ms_indep_cost = rM0[7] + rS0[7] + 32.0

        options = [
            (1, lr_indep_cost, rL0, rR0),
            (3, ms_indep_cost, rM0, rS0),
        ]

        if cross_radius > 0:
            # Always refine the leading representation with cross-channel prediction,
            # plus the runner-up if within 3% bit cost.
            if ms_indep_cost <= lr_indep_cost * 1.03:
                rS_M = _find_best_lpc_channel(S, max_order, sample_width, part_size, y_ref=M, cross_radius=cross_radius)
                options.append((3, rM0[7] + rS_M[7] + 32.0, rM0, rS_M))
            if lr_indep_cost <= ms_indep_cost * 1.03:
                if rL0[7] <= rR0[7]:
                    rR_L = _find_best_lpc_channel(R, max_order, sample_width, part_size, y_ref=L, cross_radius=cross_radius)
                    options.append((1, rL0[7] + rR_L[7] + 32.0, rL0, rR_L))
                else:
                    rL_R = _find_best_lpc_channel(L, max_order, sample_width, part_size, y_ref=R, cross_radius=cross_radius)
                    options.append((2, rR0[7] + rL_R[7] + 32.0, rR0, rL_R))

        mode, cost, c0, c1 = min(options, key=lambda item: item[1])
        return {"len": blen, "stereo_mode": mode, "channels": (c0, c1), "cost": cost}

    ch_res = tuple(
        _find_best_lpc_channel(blk[:, c], max_order, sample_width, part_size)
        for c in range(channels)
    )
    return {"len": blen, "stereo_mode": 0, "channels": ch_res, "cost": sum(cr[7] for cr in ch_res) + 32.0}


def _should_try_split(blk: np.ndarray, min_block: int) -> bool:
    blen = blk.shape[0]
    if blen <= min_block or (blen & 1) != 0:
        return False
    half = blen >> 1
    if half < min_block:
        return False
    # Measure 1st-difference (high-frequency / transient) energy ratio between halves
    d_left = np.abs(blk[1:half] - blk[: half - 1])
    d_right = np.abs(blk[half + 1 :] - blk[half:-1])
    e_l = float(np.mean(d_left)) + 1.0
    e_r = float(np.mean(d_right)) + 1.0
    ratio = max(e_l / e_r, e_r / e_l)
    if blen >= 16384:
        return ratio >= 1.18
    if blen >= 8192:
        return ratio >= 1.28
    return ratio >= 1.55


def _optimize_variable_block(
    blk: np.ndarray,
    min_block: int,
    max_order: int,
    cross_radius: int,
    sample_width: int,
    part_size: int,
) -> tuple[list[dict], float]:
    whole = _encode_single_block(blk, max_order, cross_radius, sample_width, part_size)
    if not _should_try_split(blk, min_block):
        return [whole], whole["cost"]
    half = blk.shape[0] >> 1
    l_list, l_cost = _optimize_variable_block(blk[:half], min_block, max_order, cross_radius, sample_width, part_size)
    r_list, r_cost = _optimize_variable_block(blk[half:], min_block, max_order, cross_radius, sample_width, part_size)
    # Require split to beat whole block after accounting for block metadata/warmup overhead
    if l_cost + r_cost + 96.0 < whole["cost"]:
        return l_list + r_list, l_cost + r_cost
    return [whole], whole["cost"]


def _lms_encode_stage_exact(R_mat: np.ndarray, taps: int, shift: int) -> np.ndarray:
    """Bit-exact Sign-LMS stage matching ``_7zlaf_fast.c`` and ``lms_decode_stage``."""
    max_n, M = R_mat.shape
    if max_n == 0 or M == 0:
        return np.zeros((max_n, M), dtype=np.int64)

    max_abs = int(np.max(np.abs(R_mat)))
    # IEEE-754 float64 has 53 exact integer mantissa bits.
    # Since |w| <= 8192 (2^13) and taps <= 64 (2^6), |sum(w * X)| <= 2^19 * max_abs < 2^52
    # whenever max_abs < 2^32, and multiplying by 2**(-shift) is an exact exponent subtraction,
    # so floor(acc * 2**(-shift)) == (int64(acc) >> shift) bit-for-bit.
    if max_abs < (1 << 32):
        R_f = R_mat.astype(np.float64)
        E_f = np.empty((max_n, M), dtype=np.float64)
        X_f = np.zeros((taps + max_n, M), dtype=np.float64)
        X_f[taps:] = R_f
        SX_f = np.sign(X_f)
        w_f = np.zeros((taps, M), dtype=np.float64)
        se_f = np.empty(M, dtype=np.float64)
        _np_core = getattr(np, "_core", None) or np.core
        c_einsum = _np_core._multiarray_umath.c_einsum
        u_floor = _np_core.umath.floor
        u_sign = _np_core.umath.sign
        u_clip = _np_core.umath.clip
        inv_scale = 2.0 ** (-shift)
        for t in range(max_n):
            acc_f = c_einsum("tm,tm->m", w_f, X_f[t : t + taps])
            e_t = R_f[t] - u_floor(acc_f * inv_scale)
            E_f[t] = e_t
            u_sign(e_t, out=se_f)
            w_f += se_f * SX_f[t : t + taps]
            u_clip(w_f, -8192.0, 8192.0, out=w_f)
        return E_f.astype(np.int64)

    E_mat = np.zeros((max_n, M), dtype=np.int64)
    X = np.zeros((taps + max_n, M), dtype=np.int64)
    X[taps:] = R_mat
    SX = np.sign(X).astype(np.int8)
    w = np.zeros((taps, M), dtype=np.int64)
    for t in range(max_n):
        pred = np.sum(w * X[t : t + taps], axis=0) >> shift
        e_t = R_mat[t] - pred
        E_mat[t] = e_t
        se = np.sign(e_t).astype(np.int8)
        np.clip(w + se * SX[t : t + taps], -8192, 8192, out=w)
    return E_mat


def _apply_grouped_lms(res_list: list[np.ndarray], part_size: int) -> tuple[list[np.ndarray], np.ndarray]:
    """Run Sign-LMS grouped by similar residual lengths to keep working sets inside CPU cache."""
    n_cb = len(res_list)
    lms_modes = np.zeros(n_cb, dtype=np.uint8)
    if n_cb == 0:
        return res_list, lms_modes

    best_res = list(res_list)
    buckets: dict[int, list[int]] = {}
    for idx, r in enumerate(res_list):
        L = len(r)
        if L <= 64 or not np.any(r):
            continue
        bkey = 2048 if L <= 2048 else (4096 if L <= 4096 else (8192 if L <= 8192 else 16384))
        buckets.setdefault(bkey, []).append(idx)

    batch_limit = 96
    for _, idxs in buckets.items():
        for start in range(0, len(idxs), batch_limit):
            sub = idxs[start : start + batch_limit]
            lens = [len(res_list[i]) for i in sub]
            max_n = max(lens)
            m_cols = len(sub)
            R_mat = np.zeros((max_n, m_cols), dtype=np.int64)
            raw_costs = np.empty(m_cols, dtype=np.float64)
            for col, i in enumerate(sub):
                r = res_list[i]
                R_mat[: len(r), col] = r
                raw_costs[col] = _estimate_res_bits_calibrated(r, part_size)
            best_costs = raw_costs.copy()

            E_16_10 = _lms_encode_stage_exact(R_mat, 16, 10)
            E_16_8 = _lms_encode_stage_exact(R_mat, 16, 8)
            c10_arr = np.empty(m_cols, dtype=np.float64)
            c8_arr = np.empty(m_cols, dtype=np.float64)
            for col, i in enumerate(sub):
                L = lens[col]
                cand10 = E_16_10[:L, col]
                c10 = _estimate_res_bits_calibrated(cand10, part_size) + 4.0
                c10_arr[col] = c10
                if c10 < best_costs[col]:
                    best_costs[col] = c10
                    lms_modes[i] = 1
                    best_res[i] = cand10.copy()
                cand8 = E_16_8[:L, col]
                c8 = _estimate_res_bits_calibrated(cand8, part_size) + 4.0
                c8_arr[col] = c8
                if c8 < best_costs[col]:
                    best_costs[col] = c8
                    lms_modes[i] = 2
                    best_res[i] = cand8.copy()

            # Screen: only run 64-tap / cascaded stages on columns where 16-tap LMS helped or nearly tied
            active_cols = [
                col for col in range(m_cols)
                if min(c10_arr[col], c8_arr[col]) <= raw_costs[col] * 1.004
            ]
            if active_cols:
                act_lens = [lens[col] for col in active_cols]
                act_max_n = max(act_lens)
                E_64_10 = _lms_encode_stage_exact(R_mat[:act_max_n, active_cols], 64, 10)
                E_casc_6 = _lms_encode_stage_exact(E_16_10[:act_max_n, active_cols], 64, 10)
                E_casc_7 = _lms_encode_stage_exact(E_16_8[:act_max_n, active_cols], 64, 9)
                for mode_id, E_sub in ((4, E_64_10), (6, E_casc_6), (7, E_casc_7)):
                    for a_idx, col in enumerate(active_cols):
                        i = sub[col]
                        L = lens[col]
                        cand = E_sub[:L, a_idx]
                        c_bits = _estimate_res_bits_calibrated(cand, part_size) + 4.0
                        if c_bits < best_costs[col]:
                            best_costs[col] = c_bits
                            lms_modes[i] = mode_id
                            best_res[i] = cand.copy()

    return best_res, lms_modes


def _process_streaming_chunk(
    samples_chunk: np.ndarray,
    cfg: dict,
    sample_width: int,
    check_cancel: Callable[[], None],
):
    channels = samples_chunk.shape[1]
    super_blk = cfg["super_block"]
    min_blk = cfg["min_block"]
    max_order = cfg["max_order"]
    cross_rad = cfg["cross_radius"] if channels == 2 else 0
    part_size = cfg["part_size"]
    merge_16k = bool(cfg.get("merge_16k")) and super_blk == 8192

    chosen_blocks: list[dict] = []
    n_frames = samples_chunk.shape[0]
    pos = 0
    while pos < n_frames:
        check_cancel()
        # Stationary 16384 merge for Fast profile when two consecutive 8192 frames have smooth energy
        if merge_16k and pos + 16384 <= n_frames:
            cand_16k = samples_chunk[pos : pos + 16384]
            if not _should_try_split(cand_16k, 8192):
                whole_16k = _encode_single_block(cand_16k, max_order, cross_rad, sample_width, part_size)
                chosen_blocks.append(whole_16k)
                pos += 16384
                continue
        sf = samples_chunk[pos : min(n_frames, pos + super_blk)]
        blks, _ = _optimize_variable_block(sf, min_blk, max_order, cross_rad, sample_width, part_size)
        chosen_blocks.extend(blks)
        pos += sf.shape[0]

    blk_lens, stereo_modes, orders, has_crosses, shifts = [], [], [], [], []
    self_coeffs, cross_coeffs, warmups, res_list = [], [], [], []
    for blk_info in chosen_blocks:
        blk_lens.append(blk_info["len"])
        stereo_modes.append(blk_info["stereo_mode"])
        for order, has_cross, shift, q_s, q_c, warmup, res, _ in blk_info["channels"]:
            orders.append(order)
            has_crosses.append(has_cross)
            shifts.append(shift)
            if len(q_s):
                self_coeffs.append(q_s)
            if has_cross and len(q_c):
                cross_coeffs.append(q_c)
            if len(warmup):
                warmups.append(warmup)
            res_list.append(res)

    check_cancel()
    if cfg["use_lms"] and res_list:
        res_list, lms_modes = _apply_grouped_lms(res_list, part_size)
    else:
        lms_modes = np.zeros(len(res_list), dtype=np.uint8)

    num_blks = len(blk_lens)
    per_ch_zz: list[np.ndarray] = []
    per_ch_nr: list[np.ndarray] = []
    for c in range(channels):
        c_zz_parts = []
        c_nrs = np.empty(num_blks, dtype="<u2")
        for b in range(num_blks):
            r = res_list[b * channels + c]
            c_nrs[b] = len(r)
            if len(r):
                zz = ((r << 1) ^ (r >> 63)).astype(np.uint64)
                # Store as compact uint32 whenever residuals fit in 32 bits (halves RAM!)
                if int(np.max(zz)) <= 0xFFFFFFFF:
                    c_zz_parts.append(zz.astype(np.uint32))
                else:
                    c_zz_parts.append(zz)
        if not c_zz_parts:
            per_ch_zz.append(np.empty(0, dtype=np.uint32))
        elif all(arr.dtype == np.uint32 for arr in c_zz_parts):
            per_ch_zz.append(np.concatenate(c_zz_parts))
        else:
            per_ch_zz.append(np.concatenate([arr.astype(np.uint64) for arr in c_zz_parts]))
        per_ch_nr.append(c_nrs)

    return (
        np.array(blk_lens, dtype="<u2"),
        np.array(stereo_modes, dtype=np.uint8),
        np.array(orders, dtype=np.uint8),
        np.array(has_crosses, dtype=np.uint8),
        np.array(shifts, dtype=np.uint8),
        lms_modes,
        np.concatenate(self_coeffs) if self_coeffs else np.empty(0, dtype="<i2"),
        np.concatenate(cross_coeffs) if cross_coeffs else np.empty(0, dtype="<i2"),
        np.concatenate(warmups) if warmups else np.empty(0, dtype=np.int64),
        per_ch_zz,
        per_ch_nr,
    )


def _build_plens_for_part_size(per_ch_nrs: list[np.ndarray], part_size: int) -> np.ndarray:
    """Reconstruct exact ``plens`` matching ``_decode_v5`` channel-major block order."""
    out = []
    for nrs in per_ch_nrs:
        for nr in nrs.tolist():
            if nr > 0:
                nf, rp = divmod(int(nr), part_size)
                if nf:
                    out.append(np.full(nf, part_size, dtype="<u2"))
                if rp:
                    out.append(np.array([rp], dtype="<u2"))
    return np.concatenate(out) if out else np.empty(0, dtype="<u2")


def _optimize_partition_k_vectorized(
    zz_flat: np.ndarray,
    plens: np.ndarray,
    part_size: int,
    ecap: int,
    check_cancel: Callable[[], None],
) -> np.ndarray:
    """Vectorized empirical-entropy + LEB128 escape + Viterbi-smoothed ``k`` selector."""
    n_parts = len(plens)
    if n_parts == 0:
        return np.empty(0, dtype=np.uint8)

    offsets = np.empty(n_parts, dtype=np.int64)
    offsets[0] = 0
    if n_parts > 1:
        np.cumsum(plens[:-1], dtype=np.int64, out=offsets[1:])

    dks = (-2, -1, 0, 1, 2)
    n_cand = len(dks)
    cand_ks_all = np.empty((n_parts, n_cand), dtype=np.int16)
    cand_costs_all = np.empty((n_parts, n_cand), dtype=np.float64)

    n_bins = ecap + 1 if ecap <= 15 else 0
    col_idx = np.arange(part_size, dtype=np.int64)[None, :]
    batch_sz = 4096

    for start in range(0, n_parts, batch_sz):
        check_cancel()
        end = min(n_parts, start + batch_sz)
        B = end - start
        L_b = plens[start:end].astype(np.int64)
        offs_b = offsets[start:end]

        mat = np.zeros((B, part_size), dtype=np.uint64)
        full_mask = L_b == part_size
        if np.all(full_mask) and B > 0 and (offs_b[-1] - offs_b[0]) == (B - 1) * part_size:
            s0 = int(offs_b[0])
            mat[:] = zz_flat[s0 : s0 + B * part_size].reshape(B, part_size)
        else:
            for r_i in range(B):
                s0 = int(offs_b[r_i])
                ln = int(L_b[r_i])
                mat[r_i, :ln] = zz_flat[s0 : s0 + ln]

        valid = col_idx < L_b[:, None]
        means = mat.sum(axis=1).astype(np.float64) / np.maximum(L_b, 1)
        scale = 0.58 if ecap == 15 else (0.95 if ecap == 3 else 0.35)
        k0 = np.clip(
            np.where(means > 0.5, np.floor(np.log2(np.maximum(means * scale, 1e-9))), 0.0),
            0,
            24,
        ).astype(np.int16)

        L_f = L_b.astype(np.float64)
        pad_counts = (part_size - L_b).astype(np.int32)

        for c_i, dk in enumerate(dks):
            ck = np.clip(k0 + dk, 0, 24)
            cand_ks_all[start:end, c_i] = ck
            ck_u64 = ck.astype(np.uint64)[:, None]
            q = mat >> ck_u64
            is_esc = (q >= np.uint64(ecap)) & valid
            esc_v = np.where(is_esc, q - np.uint64(ecap), np.uint64(0))
            esc_bytes = (
                is_esc.sum(axis=1)
                + (esc_v >= np.uint64(128)).sum(axis=1)
                + (esc_v >= np.uint64(16384)).sum(axis=1)
            ).astype(np.float64)

            if n_bins > 0:
                qm = np.minimum(q, np.uint64(ecap)).astype(np.uint8)
                h_emp = np.zeros(B, dtype=np.float64)
                for v in range(n_bins):
                    cnt_v = (qm == v).sum(axis=1).astype(np.int32)
                    if v == 0:
                        cnt_v = cnt_v - pad_counts
                    pos_m = cnt_v > 0
                    if np.any(pos_m):
                        p_v = cnt_v[pos_m].astype(np.float64) / L_f[pos_m]
                        h_emp[pos_m] -= p_v * np.log2(p_v)
                q_bits = L_f * (1.03 * h_emp + 0.05)
            else:
                qm_f = np.where(valid, np.minimum(q, np.uint64(ecap)), np.uint64(0)).sum(axis=1).astype(np.float64) / np.maximum(L_f, 1.0)
                pm = np.maximum(qm_f, 1e-12)
                hq = np.where(qm_f > 1e-12, (pm + 1.0) * np.log2(pm + 1.0) - pm * np.log2(pm), 0.0)
                q_bits = L_f * (1.05 * hq + 0.15)

            # Exact byte-aligned remainder cost ((L * k + 7) // 8) * 8 bits
            rem_bits = (((L_b * ck.astype(np.int64) + 7) >> 3) * 8).astype(np.float64)
            cand_costs_all[start:end, c_i] = rem_bits + q_bits + esc_bytes * 6.9

    # Dynamic-programming Viterbi pass over the 5 candidate k values per partition
    # to smooth unnecessary +-1 jitter in encode_k_delta
    dp = np.empty((n_parts, n_cand), dtype=np.float64)
    back = np.zeros((n_parts, n_cand), dtype=np.uint8)
    dp[0] = cand_costs_all[0]
    pen_weight = 2.6
    for i in range(1, n_parts):
        prev_k = cand_ks_all[i - 1][:, None]  # (5, 1)
        cur_k = cand_ks_all[i][None, :]       # (1, 5)
        trans = dp[i - 1][:, None] + np.abs(cur_k - prev_k) * pen_weight
        best_prev = np.argmin(trans, axis=0)
        back[i] = best_prev
        dp[i] = cand_costs_all[i] + trans[best_prev, np.arange(n_cand)]

    out_k = np.empty(n_parts, dtype=np.uint8)
    cur_idx = int(np.argmin(dp[-1]))
    out_k[-1] = int(cand_ks_all[-1, cur_idx])
    for i in range(n_parts - 1, 0, -1):
        cur_idx = int(back[i, cur_idx])
        out_k[i - 1] = int(cand_ks_all[i - 1, cur_idx])
    return out_k


def _encode_leb128_fast(vals: np.ndarray) -> bytes:
    if vals.size == 0:
        return b""
    v = vals.astype(np.uint64, copy=False)
    if int(np.max(v)) < 0x80:
        return v.astype(np.uint8).tobytes()
    if int(np.max(v)) < 0x4000:
        one_mask = v < 0x80
        if np.all(one_mask):
            return v.astype(np.uint8).tobytes()
    out = bytearray()
    for item in v.tolist():
        x = int(item)
        while x >= 0x80:
            out.append((x & 0x7F) | 0x80)
            x >>= 7
        out.append(x)
    return bytes(out)


def _encode_k_delta(all_k: np.ndarray) -> bytes:
    if all_k.size == 0:
        return b""
    d = np.diff(all_k.astype(np.int16), prepend=0)
    return ((d << 1) ^ (d >> 15)).astype(np.uint8).tobytes()


def _pack_8samples_kbits(v8: np.ndarray, k: int) -> np.ndarray:
    """Pack ``(M, G, 8)`` uint64 ``k``-bit values (``1 <= k <= 24``) into ``(M, G * k)`` little-endian bytes."""
    M, G, _ = v8.shape
    if k <= 8:
        w0 = np.zeros((M, G), dtype=np.uint64)
        for s in range(8):
            w0 |= v8[:, :, s] << np.uint64(s * k)
        return w0.astype("<u8").view(np.uint8).reshape(M, G, 8)[:, :, :k].reshape(M, G * k)

    w0 = np.zeros((M, G), dtype=np.uint64)
    w1 = np.zeros((M, G), dtype=np.uint64)
    w2 = np.zeros((M, G), dtype=np.uint64)
    for s in range(8):
        b = s * k
        vs = v8[:, :, s]
        if b + k <= 64:
            w0 |= vs << np.uint64(b)
        elif b < 64:
            w0 |= (vs << np.uint64(b)) & _MASK64
            w1 |= vs >> np.uint64(64 - b)
        elif b + k <= 128:
            w1 |= vs << np.uint64(b - 64)
        elif b < 128:
            w1 |= (vs << np.uint64(b - 64)) & _MASK64
            w2 |= vs >> np.uint64(128 - b)
        else:
            w2 |= vs << np.uint64(b - 128)
    words = np.stack((w0, w1, w2), axis=-1).astype("<u8")
    return words.view(np.uint8).reshape(M, G, 24)[:, :, :k].reshape(M, G * k)


def _extract_quotients_and_escapes(
    zz_flat: np.ndarray,
    plens: np.ndarray,
    all_k: np.ndarray,
    part_size: int,
    ecap: int,
) -> tuple[np.ndarray, bytes]:
    """Compute ``q_main`` and ``esc_raw`` rapidly without packing remainders."""
    total_res = len(zz_flat)
    n_parts = len(plens)
    q_main = np.empty(total_res, dtype=np.uint8)
    if n_parts == 0 or total_res == 0:
        return q_main, b""

    offsets = np.empty(n_parts, dtype=np.int64)
    offsets[0] = 0
    if n_parts > 1:
        np.cumsum(plens[:-1], dtype=np.int64, out=offsets[1:])

    esc_parts: list[np.ndarray] = []
    batch_sz = 8192
    for start in range(0, n_parts, batch_sz):
        end = min(n_parts, start + batch_sz)
        B = end - start
        L_b = plens[start:end]
        k_b = all_k[start:end]
        offs_b = offsets[start:end]
        if B > 0 and np.all(L_b == part_size) and int(offs_b[-1] - offs_b[0]) == (B - 1) * part_size:
            s0 = int(offs_b[0])
            s1 = s0 + B * part_size
            mat = zz_flat[s0:s1].reshape(B, part_size).astype(np.uint64, copy=False)
            q = mat >> k_b.astype(np.uint64)[:, None]
            q_main[s0:s1] = np.minimum(q, np.uint64(ecap)).astype(np.uint8).ravel()
            q_flat = q.ravel()
            if np.any(q_flat >= np.uint64(ecap)):
                esc_parts.append(q_flat[q_flat >= np.uint64(ecap)] - np.uint64(ecap))
        else:
            for r_i in range(B):
                s0 = int(offs_b[r_i])
                ln = int(L_b[r_i])
                ki = int(k_b[r_i])
                seg = zz_flat[s0 : s0 + ln].astype(np.uint64, copy=False)
                q_seg = seg >> np.uint64(ki)
                q_main[s0 : s0 + ln] = np.minimum(q_seg, np.uint64(ecap)).astype(np.uint8)
                if np.any(q_seg >= np.uint64(ecap)):
                    esc_parts.append(q_seg[q_seg >= np.uint64(ecap)] - np.uint64(ecap))

    esc_raw = _encode_leb128_fast(np.concatenate(esc_parts)) if esc_parts else b""
    return q_main, esc_raw


def _pack_remainders_vectorized(
    zz_flat: np.ndarray,
    plens: np.ndarray,
    all_k: np.ndarray,
    part_size: int,
    check_cancel: Callable[[], None],
) -> bytes:
    """Pack Rice remainders in C-speed ``uint64`` batches grouped by ``k``."""
    n_parts = len(plens)
    if n_parts == 0:
        return b""

    nb_arr = ((plens.astype(np.int64) * all_k.astype(np.int64) + 7) >> 3)
    total_bytes = int(np.sum(nb_arr))
    if total_bytes == 0:
        return b""

    src_off = np.empty(n_parts, dtype=np.int64)
    dst_off = np.empty(n_parts, dtype=np.int64)
    src_off[0] = 0
    dst_off[0] = 0
    if n_parts > 1:
        np.cumsum(plens[:-1], dtype=np.int64, out=src_off[1:])
        np.cumsum(nb_arr[:-1], dtype=np.int64, out=dst_off[1:])

    out = np.empty(total_bytes, dtype=np.uint8)
    full_mask = (plens == part_size) if (part_size % 8 == 0 and part_size > 0) else np.zeros(n_parts, dtype=bool)

    # Fast vectorized path for all full-length partitions grouped by k = 1..24
    if np.any(full_mask):
        g8 = part_size // 8
        for k in range(1, 25):
            idxs = np.flatnonzero(full_mask & (all_k == k))
            if idxs.size == 0:
                continue
            check_cancel()
            rem_bytes_per_part = g8 * k
            mask_u64 = np.uint64((1 << k) - 1)
            for b_start in range(0, idxs.size, 4096):
                sub = idxs[b_start : b_start + 4096]
                M = sub.size
                segs = np.empty((M, part_size), dtype=np.uint64)
                for m_i, p_idx in enumerate(sub.tolist()):
                    s0 = int(src_off[p_idx])
                    segs[m_i] = zz_flat[s0 : s0 + part_size]
                rems = segs & mask_u64
                if k == 8:
                    packed = rems.astype(np.uint8)
                elif k == 16:
                    packed = rems.astype("<u2").view(np.uint8).reshape(M, rem_bytes_per_part)
                else:
                    packed = _pack_8samples_kbits(rems.reshape(M, g8, 8), k)
                for m_i, p_idx in enumerate(sub.tolist()):
                    d0 = int(dst_off[p_idx])
                    out[d0 : d0 + rem_bytes_per_part] = packed[m_i]

    # Exact fallback for tail partitions where L != part_size
    tail_idxs = np.flatnonzero((~full_mask) & (all_k > 0))
    for p_idx in tail_idxs.tolist():
        ln = int(plens[p_idx])
        k = int(all_k[p_idx])
        s0 = int(src_off[p_idx])
        d0 = int(dst_off[p_idx])
        nb = int(nb_arr[p_idx])
        seg = zz_flat[s0 : s0 + ln].astype(np.uint64, copy=False)
        if k == 8:
            out[d0 : d0 + nb] = (seg & np.uint64(0xFF)).astype(np.uint8)
        elif k == 16:
            out[d0 : d0 + nb] = (seg & np.uint64(0xFFFF)).astype("<u2").view(np.uint8)
        else:
            rem = seg & np.uint64((1 << k) - 1)
            bits = ((rem[:, None] >> _SHIFTS_U64[k]) & np.uint64(1)).astype(np.uint8).ravel()
            out[d0 : d0 + nb] = np.packbits(bits, bitorder="little")

    return out.tobytes()


def _lzma2_compress_bounded(
    data: bytes,
    preset: int,
    nice_len: int,
    depth: int,
    max_dict: int,
    lc: int = 0,
    lp: int = 0,
    pb: int = 0,
    delta_dist: int = 0,
    check_cancel: Callable[[], None] | None = None,
) -> bytes:
    if not data:
        return b""
    d = 65536
    while d < len(data) and d < max_dict:
        d <<= 1
    d = min(d, max_dict)
    lz_filt: dict = {
        "id": lzma.FILTER_LZMA2,
        "preset": preset,
        "dict_size": d,
        "lc": lc,
        "lp": lp,
        "pb": pb,
        "nice_len": nice_len,
        "mf": lzma.MF_BT4,
    }
    if depth > 0:
        lz_filt["depth"] = depth
    filters = [{"id": lzma.FILTER_DELTA, "dist": delta_dist}, lz_filt] if delta_dist > 0 else [lz_filt]
    comp = lzma.LZMACompressor(format=lzma.FORMAT_XZ, filters=filters)
    mv = memoryview(data)
    pieces = []
    step = 262144
    for off in range(0, len(mv), step):
        if check_cancel is not None:
            check_cancel()
        chunk = comp.compress(mv[off : off + step])
        if chunk:
            pieces.append(chunk)
    pieces.append(comp.flush())
    return b"".join(pieces)


def _pilot_sample_bytes(buf: bytes, max_sample: int = 65536) -> bytes:
    n = len(buf)
    if n <= max_sample:
        return buf
    # Take 8 evenly-spaced 8 KB slices across the track to capture intro/verse/chorus/outro
    n_slices = 8
    slice_len = max_sample // n_slices
    stride = (n - slice_len) // (n_slices - 1)
    mv = memoryview(buf)
    return b"".join(bytes(mv[i * stride : i * stride + slice_len]) for i in range(n_slices))


def _pilot_sample_packed_by_samples(q_packed: bytes, kind: str, total_samples: int, max_samples: int = 262144) -> bytes:
    """Sample identical audio-sample spans from Nibble-Rice (2 samp/B) and Crumb-Rice (4 samp/B)."""
    spb = 4 if kind == "crumb" else (2 if kind == "nibble" else 1)
    if total_samples <= max_samples or len(q_packed) <= (max_samples // spb):
        return q_packed
    n_slices = 8
    slice_samples = (max_samples // n_slices) & ~3  # multiple of 4 samples -> exact byte alignment for both!
    stride_samples = ((total_samples - slice_samples) // (n_slices - 1)) & ~3
    slice_bytes = slice_samples // spb
    stride_bytes = stride_samples // spb
    mv = memoryview(q_packed)
    return b"".join(bytes(mv[i * stride_bytes : i * stride_bytes + slice_bytes]) for i in range(n_slices))


def _pack_quotients_for_mode(q_main: np.ndarray, kind: str) -> tuple[bytes, int, int]:
    total_res = len(q_main)
    if kind == "crumb":
        pad = (-total_res) % 4
        q_pad = np.pad(q_main, (0, pad)) if pad else q_main
        q_packed = (
            q_pad[0::4] | (q_pad[1::4] << 2) | (q_pad[2::4] << 4) | (q_pad[3::4] << 6)
        ).astype(np.uint8).tobytes()
        return q_packed, 3, 2
    if kind == "nibble":
        q_even = np.pad(q_main, (0, 1)) if (total_res & 1) else q_main
        q_packed = ((q_even[1::2] << 4) | q_even[0::2]).astype(np.uint8).tobytes()
        return q_packed, 1, 4
    return q_main.tobytes(), 2, 0


def _select_and_compress_entropy(
    zz_flat: np.ndarray,
    per_ch_nrs: list[np.ndarray],
    cfg: dict,
    check_cancel: Callable[[], None],
):
    """Evaluate Rice layouts via analytical remainder bytes + sample-aligned pilot, then compress winner."""
    preset = cfg["preset"]
    nice_len = cfg["nice_len"]
    depth = cfg["depth"]
    max_dict = cfg["max_dict"]
    cand_pszs = cfg.get("cand_part_sizes", (cfg["part_size"],))
    total_samples = int(len(zz_flat))

    pilot_candidates = []
    plens_cache: dict[int, np.ndarray] = {}
    for psz in cand_pszs:
        plens_psz = _build_plens_for_part_size(per_ch_nrs, psz)
        plens_cache[psz] = plens_psz
        for kind, ecap in (("nibble", 15), ("crumb", 3)):
            check_cancel()
            all_k = _optimize_partition_k_vectorized(zz_flat, plens_psz, psz, ecap, check_cancel)
            rem_bytes_exact = int(np.sum((plens_psz.astype(np.int64) * all_k.astype(np.int64) + 7) >> 3))
            q_main, esc_raw = _extract_quotients_and_escapes(zz_flat, plens_psz, all_k, psz, ecap)
            q_packed, emode, lc = _pack_quotients_for_mode(q_main, kind)
            k_raw = _encode_k_delta(all_k)

            qp_sample = _pilot_sample_packed_by_samples(q_packed, kind, total_samples, 262144)
            qp_comp = _lzma2_compress_bounded(qp_sample, 3, 64, 0, 262144, lc=lc)
            est_qm = int(len(qp_comp) * (len(q_packed) / max(1, len(qp_sample))))

            esc_sample = _pilot_sample_bytes(esc_raw, 32768)
            esc_comp = _lzma2_compress_bounded(esc_sample, 3, 64, 0, 262144, lc=0) if esc_sample else b""
            est_qe = int(len(esc_comp) * (len(esc_raw) / max(1, len(esc_sample)))) if esc_raw else 0

            k_sample = _pilot_sample_bytes(k_raw, 32768)
            k_comp = _lzma2_compress_bounded(k_sample, 3, 64, 0, 262144, lc=0) if k_sample else b""
            est_k = int(len(k_comp) * (len(k_raw) / max(1, len(k_sample)))) if k_raw else 0

            est_total = est_k + est_qm + est_qe + rem_bytes_exact
            pilot_candidates.append((est_total, psz, kind, emode, lc, all_k, q_packed, esc_raw, k_raw, rem_bytes_exact))

    # Check Byte-Planes pilot when max residual is small/structured (e.g., synthetic/low-bit/silence)
    max_z = int(np.max(zz_flat)) if zz_flat.size else 0
    num_planes = max(1, (max_z.bit_length() + 7) // 8)
    best_rice_est = min(c[0] for c in pilot_candidates)
    bp_est = 1 << 60
    if zz_flat.size > 0 and (num_planes <= 2 or best_rice_est < len(zz_flat) // 2):
        check_cancel()
        bp_est_sum = 0
        sample_zz = zz_flat[: min(len(zz_flat), 32768)]
        scale_bp = len(zz_flat) / max(1, len(sample_zz))
        for i in range(num_planes):
            pb_s = ((sample_zz >> np.uint64(8 * i)) & np.uint64(0xFF)).astype(np.uint8).tobytes()
            bp_est_sum += int(len(_lzma2_compress_bounded(pb_s, 2, 64, 0, 131072, lc=0)) * scale_bp) + 4
        bp_est = bp_est_sum

    pilot_nibble = sorted([c for c in pilot_candidates if c[2] == "nibble"], key=lambda item: item[0])
    pilot_crumb = sorted([c for c in pilot_candidates if c[2] == "crumb"], key=lambda item: item[0])
    dict_small = min(max_dict, 1024 * 1024)

    def _compress_rice_cand(cand):
        _, c_psz, c_kind, c_emode, c_lc, c_k, c_qp, c_esc, c_kr, c_rem_exact = cand
        kb = _lzma2_compress_bounded(c_kr, preset, nice_len, depth, dict_small, lc=0, check_cancel=check_cancel)
        eb = _lzma2_compress_bounded(c_esc, preset, nice_len, depth, dict_small, lc=0, check_cancel=check_cancel)
        qmb = _lzma2_compress_bounded(c_qp, preset, nice_len, depth, max_dict, lc=c_lc, check_cancel=check_cancel)
        return len(kb) + len(eb) + len(qmb) + c_rem_exact, c_psz, c_kind, c_emode, c_k, kb, qmb, eb

    # Pick best partition size within Nibble-Rice (lc=4) and within Crumb-Rice (lc=2) free of cross-lc warmup bias,
    # then compare the two family champions sequentially when within 1.5% pilot estimate.
    finalists = []
    if pilot_nibble:
        finalists.append(pilot_nibble[0])
    if pilot_crumb:
        finalists.append(pilot_crumb[0])
    finalists.sort(key=lambda item: item[0])

    check_cancel()
    best_full = _compress_rice_cand(finalists[0])
    if len(finalists) > 1 and finalists[1][0] <= int(finalists[0][0] * 1.015):
        runner_full = _compress_rice_cand(finalists[1])
        if runner_full[0] < best_full[0]:
            best_full = runner_full

    _, win_psz, win_kind, win_emode, win_k, k_blob, q_main_blob, q_esc_blob = best_full
    win_plens = plens_cache[win_psz]
    rem_raw = _pack_remainders_vectorized(zz_flat, win_plens, win_k, win_psz, check_cancel)

    rem_blob, rem_flag = rem_raw, 0
    if cfg.get("test_rem_lzma") and len(rem_raw) > 4096:
        rem_sample = _pilot_sample_bytes(rem_raw, 32768)
        rem_pilot = _lzma2_compress_bounded(rem_sample, 2, 64, 0, 131072, lc=0)
        if len(rem_pilot) < int(len(rem_sample) * 0.992):
            cand_rem = _lzma2_compress_bounded(rem_raw, preset, nice_len, depth, max_dict, lc=0, check_cancel=check_cancel)
            if len(cand_rem) < len(rem_raw):
                rem_blob, rem_flag = cand_rem, 1

    rice_total = len(k_blob) + len(q_main_blob) + len(q_esc_blob) + len(rem_blob)
    winner_label = f"{win_kind.capitalize()}-Rice (psz={win_psz}, cal-k)"
    race_summary = [(winner_label, rice_total)]

    # Materialize Byte-Planes only if the pilot indicated it can beat the winning Rice stream
    if bp_est < int(rice_total * 1.05) and zz_flat.size > 0:
        check_cancel()
        plane_blobs = []
        zz_u64 = zz_flat.astype(np.uint64, copy=False)
        for i in range(num_planes):
            p_bytes = ((zz_u64 >> np.uint64(8 * i)) & np.uint64(0xFF)).astype(np.uint8).tobytes()
            pb = _lzma2_compress_bounded(p_bytes, preset, nice_len, depth, max_dict, lc=0, check_cancel=check_cancel)
            plane_blobs.append(pb)
        packed_bp = b"".join(struct.pack("<I", len(pb)) + pb for pb in plane_blobs)
        bp_lbl = f"Byte-Planes ({num_planes}P)"
        race_summary.append((bp_lbl, len(packed_bp)))
        if len(packed_bp) < rice_total:
            return (
                win_psz,
                0,
                num_planes,
                bp_lbl,
                b"",
                packed_bp,
                b"",
                b"",
                sorted(race_summary, key=lambda x: x[1]),
            )

    return (
        win_psz,
        win_emode,
        rem_flag,
        winner_label,
        k_blob,
        q_main_blob,
        q_esc_blob,
        rem_blob,
        sorted(race_summary, key=lambda x: x[1]),
    )


def _compress_artwork_bounded(
    core,
    art_bytes: bytes,
    max_dict: int,
    check_cancel: Callable[[], None],
    warn_cb: Callable[[str], None] | None = None,
) -> tuple[bytes, dict]:
    """Bounded-dictionary lossless artwork compressor 100% compatible with ``core.decompress_artwork``."""
    if not art_bytes:
        return b"", {"codec": "", "orig_bytes": 0, "stored_bytes": 0, "savings_pct": 0.0}

    raw_img = core.decompress_artwork(art_bytes)
    orig_len = len(raw_img)
    mime = core.detect_image_mime(raw_img)
    candidates: list[tuple[str, bytes]] = [("Raw", raw_img)]
    check_cancel()

    try:
        lz_raw = core.ART_MAGIC_LZMA + _lzma2_compress_bounded(raw_img, 6, 128, 0, max_dict, lc=0, check_cancel=check_cancel)
        candidates.append(("7ZART-LZMA2", lz_raw))
    except lzma.LZMAError as err:
        if warn_cb is not None:
            warn_cb(f"Artwork LZMA2 candidate skipped ({err}); retaining lossless raw artwork.")
    check_cancel()

    if mime == "image/jpeg" and hasattr(core, "_strip_jpeg_metadata_lossless"):
        try:
            stripped = core._strip_jpeg_metadata_lossless(raw_img)
            if stripped and len(stripped) < orig_len:
                candidates.append(("JPEG-Clean", stripped))
        except (ValueError, struct.error) as err:
            if warn_cb is not None:
                warn_cb(f"Optional JPEG metadata strip skipped ({err}); retaining lossless raw artwork.")
        check_cancel()
    elif _PIL_Image is not None:
        try:
            with _PIL_Image.open(io.BytesIO(raw_img)) as im:
                if getattr(im, "n_frames", 1) == 1 and (im.width * im.height) <= 16_000_000:
                    has_alpha = im.mode in ("RGBA", "LA") or (im.mode == "P" and "transparency" in im.info)
                    conv = im.convert("RGBA" if has_alpha else "RGB")
                    pbuf = io.BytesIO()
                    conv.save(pbuf, format="PNG", optimize=True, compress_level=9)
                    pbytes = pbuf.getvalue()
                    if pbytes:
                        candidates.append(("PNG-Opt", pbytes))
        except (_PIL_UnidentifiedImageError, OSError, ValueError) as err:
            if warn_cb is not None:
                warn_cb(f"Optional PNG artwork re-optimization skipped ({err}); retaining lossless raw artwork.")
        check_cancel()

    best_codec, best_blob = min(candidates, key=lambda item: len(item[1]))
    if best_blob.startswith(core.ART_MAGIC_LZMA):
        check = core.decompress_artwork(best_blob)
        if not check or core.detect_image_mime(check) == "application/octet-stream":
            best_codec, best_blob = "Raw", raw_img

    savings = (1.0 - len(best_blob) / orig_len) * 100.0 if orig_len else 0.0
    return best_blob, {
        "codec": best_codec,
        "orig_bytes": orig_len,
        "stored_bytes": len(best_blob),
        "savings_pct": savings,
    }


def _verify_decoded_sha256(core, out_path: str, orig_hash: str, check_cancel: Callable[[], None]) -> bool:
    """Independently decode ``out_path`` with ``core.decode_7zlaf`` (materializing whole-track PCM) and compare SHA-256."""
    check_cancel()
    _, verify_pcm = core.decode_7zlaf(out_path)
    check_cancel()
    return hashlib.sha256(verify_pcm).hexdigest() == orig_hash


def encode_audio_to_7zlaf_v5_low_end(
    core,
    src_path: str,
    out_path: str,
    profile_name: str,
    tags: dict | None = None,
    art_bytes: bytes = b"",
    progress_cb: Callable[[str], None] | None = None,
    cancel_check: Callable[[], None] | None = None,
    *,
    backend: str = ENCODER_BACKEND_V6_POTATO,
    max_workers: int | None = None,
    hwinfo_report: str | None = None,
) -> dict:
    """Encode ``src_path`` to a standard ``.7ZLAF`` v5 file using V6 Potato (1 worker) or V6 parallel modes."""
    resolved_backend = normalize_encoder_backend(backend)
    if is_v6_parallel_backend(resolved_backend):
        return encode_audio_to_7zlaf_v5_low_end_parallel(
            core,
            src_path,
            out_path,
            profile_name,
            tags=tags,
            art_bytes=art_bytes,
            progress_cb=progress_cb,
            cancel_check=cancel_check,
            backend=resolved_backend,
            max_workers=max_workers,
            hwinfo_report=hwinfo_report,
        )
    if resolved_backend != ENCODER_BACKEND_V6_POTATO:
        raise ValueError(
            f"encode_audio_to_7zlaf_v5_low_end only supports V6/low-end backends, got {backend!r}"
        )
    if max_workers is not None and max_workers != 1:
        raise ValueError(
            f"Single-worker backend {ENCODER_BACKEND_V6_POTATO!r} requires max_workers=1, got {max_workers!r}"
        )

    t0 = time.perf_counter()
    short_profile, cfg = resolve_low_end_profile(profile_name)
    spec = get_encoder_backend_spec(ENCODER_BACKEND_V6_POTATO)
    cpu_det = detect_logical_cpu_threads(hwinfo_report=hwinfo_report)
    _, aff_cpus = _detect_cpu_counts()
    avail_mem_b, total_mem_b = _detect_memory_bytes()

    def check_cancel():
        if cancel_check is not None:
            cancel_check()
        if hasattr(core, "_check_decode_cancelled"):
            core._check_decode_cancelled()

    def report(msg: str):
        check_cancel()
        if progress_cb is not None:
            progress_cb(msg)

    report(f"{spec.label} ({short_profile}, 1 worker): streaming {os.path.basename(src_path)}...")

    out_dir = os.path.dirname(os.path.abspath(out_path))
    os.makedirs(out_dir, exist_ok=True)
    orig_size = os.path.getsize(src_path)
    pcm_hasher = hashlib.sha256()
    pcm_total_bytes = 0
    num_frames = 0
    channels = sample_width = sample_rate = 0

    parts_blens, parts_smodes = [], []
    parts_orders, parts_hc, parts_shifts, parts_lms = [], [], [], []
    parts_sc, parts_cc, parts_warm = [], [], []
    per_ch_zz_parts: list[list[np.ndarray]] = []
    per_ch_nr_parts: list[list[np.ndarray]] = []

    chunk_idx = 0
    for info, samples_chunk, raw_pcm in _iter_source_audio_chunks(
        core, src_path, STREAM_FRAMES_PER_CHUNK, check_cancel, work_dir=out_dir
    ):
        if chunk_idx == 0:
            channels = int(info["channels"])
            sample_width = int(info["sample_width"])
            sample_rate = int(info["sample_rate"])
            per_ch_zz_parts = [[] for _ in range(channels)]
            per_ch_nr_parts = [[] for _ in range(channels)]
        pcm_hasher.update(raw_pcm)
        pcm_total_bytes += len(raw_pcm)
        num_frames += int(samples_chunk.shape[0])
        est_total = int(info.get("num_frames") or 0)
        if est_total > 0:
            pct = min(99, int(num_frames * 100 / est_total))
            report(f"{spec.label} Stage 1/3: LPC+LMS streaming ({pct}%, 1 worker)...")
        else:
            report(f"{spec.label} Stage 1/3: LPC+LMS chunk {chunk_idx + 1} (1 worker)...")

        tup = _process_streaming_chunk(samples_chunk, cfg, sample_width, check_cancel)
        if tup[0].size:
            parts_blens.append(tup[0])
            parts_smodes.append(tup[1])
            parts_orders.append(tup[2])
            parts_hc.append(tup[3])
            parts_shifts.append(tup[4])
            parts_lms.append(tup[5])
        if tup[6].size:
            parts_sc.append(tup[6])
        if tup[7].size:
            parts_cc.append(tup[7])
        if tup[8].size:
            parts_warm.append(tup[8])
        for c in range(channels):
            if tup[9][c].size:
                per_ch_zz_parts[c].append(tup[9][c])
            if tup[10][c].size:
                per_ch_nr_parts[c].append(tup[10][c])
        chunk_idx += 1

    if num_frames == 0 or channels <= 0:
        raise ValueError("Source audio contains 0 frames.")

    orig_hash = pcm_hasher.hexdigest()
    pcm_size = pcm_total_bytes + 44

    block_lens = np.concatenate(parts_blens)
    stereo_modes = np.concatenate(parts_smodes)
    all_orders = np.concatenate(parts_orders)
    all_has_cross = np.concatenate(parts_hc)
    all_shifts = np.concatenate(parts_shifts)
    all_lms_modes = np.concatenate(parts_lms)
    all_self_coeffs = np.concatenate(parts_sc) if parts_sc else np.empty(0, dtype="<i2")
    all_cross_coeffs = np.concatenate(parts_cc) if parts_cc else np.empty(0, dtype="<i2")
    all_warmups = np.concatenate(parts_warm) if parts_warm else np.empty(0, dtype=np.int64)

    use_u64 = any(arr.dtype == np.uint64 for ch_list in per_ch_zz_parts for arr in ch_list)
    target_zz_dtype = np.uint64 if use_u64 else np.uint32
    ch_zz_arrays = [
        np.concatenate([a.astype(target_zz_dtype, copy=False) for a in per_ch_zz_parts[c]])
        if per_ch_zz_parts[c]
        else np.empty(0, dtype=target_zz_dtype)
        for c in range(channels)
    ]
    zz_flat = np.concatenate(ch_zz_arrays) if ch_zz_arrays else np.empty(0, dtype=target_zz_dtype)
    del ch_zz_arrays, per_ch_zz_parts

    per_ch_nrs = [
        np.concatenate(per_ch_nr_parts[c]) if per_ch_nr_parts[c] else np.empty(0, dtype="<u2")
        for c in range(channels)
    ]

    cb_flags = (
        (all_shifts & 0x0F)
        | ((all_has_cross & 0x01) << 4)
        | ((all_lms_modes & 0x07) << 5)
    ).astype(np.uint8)
    meta_raw = (
        block_lens.astype("<u2").tobytes()
        + stereo_modes.astype(np.uint8).tobytes()
        + all_orders.astype(np.uint8).tobytes()
        + cb_flags.tobytes()
        + all_self_coeffs.astype("<i2").tobytes()
        + all_cross_coeffs.astype("<i2").tobytes()
    )
    warm_elem_bytes = 4 if sample_width <= 3 else 8
    warmup_raw = all_warmups.astype("<i4" if sample_width <= 3 else "<i8").tobytes()

    report(
        f"{spec.label} Stage 2/3: Bounded LZMA2 entropy coding "
        f"(dict <= {cfg['max_dict'] // (1024 * 1024)} MiB, 1 worker)..."
    )

    preset, nice_len, depth = cfg["preset"], cfg["nice_len"], cfg["depth"]
    dict_meta = min(cfg["max_dict"], 1024 * 1024)
    meta_blob = _lzma2_compress_bounded(meta_raw, preset, nice_len, depth, dict_meta, lc=0, check_cancel=check_cancel)
    warm_plain = _lzma2_compress_bounded(warmup_raw, preset, nice_len, depth, dict_meta, lc=0, check_cancel=check_cancel)
    warm_delta = _lzma2_compress_bounded(
        warmup_raw, preset, nice_len, depth, dict_meta, lc=2, lp=0, pb=2, delta_dist=warm_elem_bytes, check_cancel=check_cancel
    ) if len(warmup_raw) >= 64 else warm_plain
    warmup_blob = warm_delta if len(warm_delta) < len(warm_plain) else warm_plain

    (
        chosen_part_size,
        entropy_mode,
        flags_byte,
        winner_label,
        k_blob,
        q_main_blob,
        q_esc_blob,
        rem_blob,
        race_raw,
    ) = _select_and_compress_entropy(zz_flat, per_ch_nrs, cfg, check_cancel)
    del zz_flat

    clean_tags = apply_encoder_provenance_tags(tags, spec.id)
    if art_bytes:
        report(f"{spec.label} Stage 2b/3: Lossless artwork packaging...")
        stored_art, art_info = _compress_artwork_bounded(
            core, art_bytes, cfg["art_max_dict"], check_cancel, warn_cb=report
        )
        clean_tags["art_mime"] = core.detect_image_mime(core.decompress_artwork(stored_art))
        clean_tags["art_codec"] = art_info["codec"]
        clean_tags["art_orig_bytes"] = str(art_info["orig_bytes"])
    else:
        stored_art = b""
        art_info = {"codec": "", "orig_bytes": 0, "stored_bytes": 0, "savings_pct": 0.0}
    tag_bytes = json.dumps(clean_tags, ensure_ascii=False).encode("utf-8") if clean_tags else b""

    cross_rad_hdr = cfg["cross_radius"] if channels == 2 else 0
    header = core.MAGIC_V5 + struct.pack(
        core.HDR_V5_FMT,
        channels,
        sample_width,
        sample_rate,
        num_frames,
        len(block_lens),
        chosen_part_size,
        entropy_mode,
        cross_rad_hdr,
        flags_byte,
        0,
        len(tag_bytes),
        len(stored_art),
    )

    with open(out_path, "wb") as f:
        f.write(header)
        f.write(tag_bytes)
        f.write(stored_art)
        for blob in (meta_blob, k_blob, warmup_blob, q_main_blob, q_esc_blob, rem_blob):
            f.write(struct.pack("<I", len(blob)))
            f.write(blob)

    report(f"{spec.label} Stage 3/3: Independent SHA-256 lossless verification...")
    try:
        lossless_ok = _verify_decoded_sha256(core, out_path, orig_hash, check_cancel)
    except BaseException:
        try:
            os.remove(out_path)
        except OSError:
            pass
        raise
    if not lossless_ok:
        try:
            os.remove(out_path)
        except OSError:
            pass
        raise RuntimeError(
            "Lossless verification failed: SHA-256 verification failed (SHA-256 mismatch against source PCM)."
        )

    elapsed = time.perf_counter() - t0
    new_size = os.path.getsize(out_path)
    audio_only_size = new_size - len(tag_bytes) - len(stored_art)
    savings_pcm = (1.0 - audio_only_size / pcm_size) * 100.0 if pcm_size else 0.0
    fixed_ovh = core.HDR_V5_SIZE + 24 + len(meta_blob) + len(warmup_blob)
    race_summary = [(lbl, sz + fixed_ovh) for lbl, sz in race_raw[:4]]
    uniq_bl, cnt_bl = np.unique(block_lens, return_counts=True)

    return {
        "backend": ENCODER_BACKEND_V6_POTATO,
        "backend_label": spec.label,
        "profile": short_profile,
        "target_workers": MAX_WORKERS,
        "max_workers": MAX_WORKERS,
        "effective_workers": MAX_WORKERS,
        "used_process_pool": False,
        "clamped": False,
        "clamp_reasons": (),
        "worker_budget_reason": "potato_single_thread(1)",
        "logical_cpus": cpu_det.logical_cpus,
        "logical_cpu_source": cpu_det.source,
        "logical_cpu_detail": cpu_det.detail,
        "cpu_models": cpu_det.cpu_models,
        "affinity_cpus": aff_cpus,
        "avail_memory_bytes": avail_mem_b,
        "total_memory_bytes": total_mem_b,
        "max_dict": cfg["max_dict"],
        "orig_size": orig_size,
        "pcm_size": pcm_size,
        "new_size": new_size,
        "audio_only_size": audio_only_size,
        "art_bytes_len": len(stored_art),
        "art_orig_len": art_info["orig_bytes"],
        "art_codec": art_info["codec"],
        "art_savings_pct": art_info["savings_pct"],
        "savings_pcm": savings_pcm,
        "lossless_ok": lossless_ok,
        "elapsed": elapsed,
        "winner_label": winner_label,
        "race_summary": race_summary,
        "meta_bytes": len(meta_blob) + len(k_blob) + len(warmup_blob),
        "avg_order": float(np.mean(all_orders)),
        "cross_pct": float(np.mean(all_has_cross[1::2]) * 100.0) if channels == 2 else 0.0,
        "lms_pct": float(np.mean(all_lms_modes > 0) * 100.0),
        "casc_pct": float(np.mean(all_lms_modes >= 6) * 100.0),
        "blk_summary": ", ".join(f"{b}x{c}" for b, c in zip(uniq_bl.tolist(), cnt_bl.tolist())),
    }


class _WinMemoryStatusEx(ctypes.Structure):
    _fields_ = [
        ("dwLength", ctypes.c_ulong),
        ("dwMemoryLoad", ctypes.c_ulong),
        ("ullTotalPhys", ctypes.c_ulonglong),
        ("ullAvailPhys", ctypes.c_ulonglong),
        ("ullTotalPageFile", ctypes.c_ulonglong),
        ("ullAvailPageFile", ctypes.c_ulonglong),
        ("ullTotalVirtual", ctypes.c_ulonglong),
        ("ullAvailVirtual", ctypes.c_ulonglong),
        ("ullAvailExtendedVirtual", ctypes.c_ulonglong),
    ]


class _ParallelSiblingAborted(Exception):
    """Internal fast-unwind marker when another thread cancelled or failed."""


def _detect_cpu_counts() -> tuple[int, int]:
    """Return ``(logical_cpus, affinity_available_cpus)`` respecting OS affinity masks and job limits."""
    logical = max(1, int(os.cpu_count() or 1))
    avail = logical

    proc_cpu_fn = getattr(os, "process_cpu_count", None)
    if callable(proc_cpu_fn):
        try:
            proc_cnt = proc_cpu_fn()
            if isinstance(proc_cnt, int) and proc_cnt > 0:
                avail = min(avail, proc_cnt)
        except OSError:
            pass

    sched_fn = getattr(os, "sched_getaffinity", None)
    if callable(sched_fn):
        try:
            aff = sched_fn(0)
            if aff:
                avail = min(avail, len(aff))
        except OSError:
            pass

    if sys.platform == "win32" and hasattr(ctypes, "windll"):
        try:
            k32 = ctypes.windll.kernel32
            get_cur = k32.GetCurrentProcess
            get_cur.argtypes = []
            get_cur.restype = ctypes.c_void_p
            get_aff = k32.GetProcessAffinityMask
            get_aff.argtypes = [
                ctypes.c_void_p,
                ctypes.POINTER(ctypes.c_size_t),
                ctypes.POINTER(ctypes.c_size_t),
            ]
            get_aff.restype = ctypes.c_int
            proc_mask = ctypes.c_size_t(0)
            sys_mask = ctypes.c_size_t(0)
            if get_aff(get_cur(), ctypes.byref(proc_mask), ctypes.byref(sys_mask)) and proc_mask.value > 0:
                avail = min(avail, proc_mask.value.bit_count())
        except (AttributeError, OSError):
            pass

    return logical, max(1, avail)


def _detect_memory_bytes() -> tuple[int | None, int | None]:
    """Return ``(avail_bytes, total_bytes)`` from OS virtual memory interfaces without subprocesses."""
    if sys.platform == "win32" and hasattr(ctypes, "windll"):
        try:
            mem = _WinMemoryStatusEx()
            mem.dwLength = ctypes.sizeof(_WinMemoryStatusEx)
            gmse = ctypes.windll.kernel32.GlobalMemoryStatusEx
            gmse.argtypes = [ctypes.POINTER(_WinMemoryStatusEx)]
            gmse.restype = ctypes.c_int
            if gmse(ctypes.byref(mem)) and mem.ullTotalPhys > 0:
                return int(mem.ullAvailPhys), int(mem.ullTotalPhys)
        except (AttributeError, OSError):
            pass
        return None, None

    if sys.platform.startswith("linux"):
        avail_b: int | None = None
        total_b: int | None = None
        try:
            with open("/proc/meminfo", "r", encoding="utf-8", errors="replace") as fp:
                info = fp.read()
            m_tot = re.search(r"^MemTotal:\s+(\d+)\s+kB", info, re.MULTILINE)
            m_avl = re.search(r"^MemAvailable:\s+(\d+)\s+kB", info, re.MULTILINE)
            if m_tot:
                total_b = int(m_tot.group(1)) * 1024
            if m_avl:
                avail_b = int(m_avl.group(1)) * 1024
            else:
                free_kb = sum(
                    int(m.group(1))
                    for key in ("MemFree", "Buffers", "Cached")
                    if (m := re.search(rf"^{key}:\s+(\d+)\s+kB", info, re.MULTILINE))
                )
                if free_kb > 0:
                    avail_b = free_kb * 1024
        except OSError:
            pass

        # Respect cgroup v2 container memory ceilings when present
        try:
            with open("/sys/fs/cgroup/memory.max", "r", encoding="utf-8") as fp:
                raw_max = fp.read().strip()
            if raw_max.isdigit():
                cg_max = int(raw_max)
                if cg_max > 0:
                    total_b = cg_max if total_b is None else min(total_b, cg_max)
                    with open("/sys/fs/cgroup/memory.current", "r", encoding="utf-8") as fp_cur:
                        raw_cur = fp_cur.read().strip()
                    if raw_cur.isdigit():
                        cg_avail = max(0, cg_max - int(raw_cur))
                        avail_b = cg_avail if avail_b is None else min(avail_b, cg_avail)
        except OSError:
            pass

        return avail_b, total_b

    return None, None


_HWINFO_CPU_RE = re.compile(
    r"^CPU:\s*(?P<model>[^|]+?)\s*\|\s*cores:\s*(?P<cores>[^|]+?)\s*\|\s*logical:\s*(?P<logical>-?\d+)\s*$"
)
_HWINFO_CACHE_LOCK = threading.Lock()
_CACHED_USER_HWINFO_REPORT: str | None = None
_CACHED_PROBED_HWINFO_DETECTION: LogicalCpuDetection | None = None
_PROBED_HWINFO_KEY: tuple[str, str] | None = None


def parse_hwinfo_cpu_report(
    report_text: str | None,
    *,
    provider: str = "zlaf-hwinfo",
) -> LogicalCpuDetection | None:
    """Parse ``CPU: <model> | cores: <N> | logical: <M>`` lines from ``7ZLAF-HWINFO/1`` or ``system_info`` reports."""
    if not report_text or not isinstance(report_text, str):
        return None
    lines = [ln.strip() for ln in report_text.splitlines() if ln.strip()]
    if not lines:
        return None
    if lines[0].startswith("7ZLAF-HWINFO/") and lines[0] != "7ZLAF-HWINFO/1":
        return None

    total_logical = 0
    cpu_models: list[str] = []
    matched_any = False
    for line in lines:
        match = _HWINFO_CPU_RE.match(line)
        if not match:
            continue
        matched_any = True
        try:
            logical_val = int(match.group("logical"))
        except ValueError:
            return None
        if logical_val <= 0:
            return None
        total_logical += logical_val
        model = match.group("model").strip()
        if model:
            cpu_models.append(model)

    if not matched_any or total_logical <= 0:
        return None
    models_tup = tuple(cpu_models)
    model_txt = ", ".join(models_tup) if models_tup else "CPU"
    return LogicalCpuDetection(
        logical_cpus=total_logical,
        source="hwi",
        provider=provider,
        cpu_models=models_tup,
        detail=f"{provider} ({model_txt}; {total_logical} logical threads)",
    )


def set_cached_hwinfo_report(report_text: str | None) -> None:
    """Register a collected HWI / System Info report so V6 mode resolution reuses it without respawning helpers."""
    global _CACHED_USER_HWINFO_REPORT
    with _HWINFO_CACHE_LOCK:
        _CACHED_USER_HWINFO_REPORT = report_text


def clear_cached_hwinfo_state() -> None:
    """Clear cached HWI report and binary probe results (primarily for deterministic testing)."""
    global _CACHED_USER_HWINFO_REPORT, _CACHED_PROBED_HWINFO_DETECTION, _PROBED_HWINFO_KEY
    with _HWINFO_CACHE_LOCK:
        _CACHED_USER_HWINFO_REPORT = None
        _CACHED_PROBED_HWINFO_DETECTION = None
        _PROBED_HWINFO_KEY = None


def find_bundled_hwinfo_binary() -> str | None:
    """Locate the existing bundled ``zlaf-hwinfo`` helper (or ``Z7_HWINFO_BIN`` override) if present."""
    env_override = os.environ.get("Z7_HWINFO_BIN")
    if env_override is not None:
        cleaned = env_override.strip()
        if not cleaned or cleaned.lower() in ("0", "off", "none", "false"):
            return None
        cand_env = Path(cleaned)
        return str(cand_env) if cand_env.is_file() else None

    helper_name = "zlaf-hwinfo.exe" if sys.platform == "win32" else "zlaf-hwinfo"
    candidates: list[Path] = [Path(_MODULE_DIR) / "hardware" / helper_name]

    meipass = getattr(sys, "_MEIPASS", None)
    if isinstance(meipass, str) and meipass:
        candidates.append(Path(meipass) / "hardware" / helper_name)

    exe_dir = Path(sys.executable).resolve().parent if getattr(sys, "executable", None) else None
    if exe_dir is not None:
        candidates.extend(
            (
                exe_dir / "hardware" / helper_name,
                exe_dir / "_internal" / "hardware" / helper_name,
                exe_dir / "Qt Preview" / "_internal" / "hardware" / helper_name,
                exe_dir / "Qt Preview" / "hardware" / helper_name,
                exe_dir.parent / "zlaf-qt-preview" / "_internal" / "hardware" / helper_name,
                exe_dir.parent / "zlaf-qt-preview" / "hardware" / helper_name,
            )
        )

    for cand in candidates:
        try:
            if cand.is_file():
                return str(cand)
        except OSError:
            continue
    return None


def _probe_bundled_hwinfo_once(executable: str, timeout: float = 5.0) -> tuple[LogicalCpuDetection | None, str]:
    """Invoke ``zlaf-hwinfo`` once using the existing ``7ZLAF-HWINFO/1`` protocol without GUI/X11 side effects."""
    env = dict(os.environ)
    if sys.platform.startswith("linux"):
        env.pop("DISPLAY", None)
        env["LC_ALL"] = "C"
        if getattr(sys, "frozen", False):
            orig_ld = env.get("LD_LIBRARY_PATH_ORIG")
            if orig_ld is None:
                env.pop("LD_LIBRARY_PATH", None)
            else:
                env["LD_LIBRARY_PATH"] = orig_ld
    popen_kwargs = {"creationflags": subprocess.CREATE_NO_WINDOW} if sys.platform == "win32" else {}
    try:
        completed = subprocess.run(
            [executable],
            stdout=subprocess.PIPE,
            stderr=subprocess.PIPE,
            env=env,
            timeout=timeout,
            check=False,
            **popen_kwargs,
        )
    except (OSError, subprocess.SubprocessError) as exc:
        return None, f"zlaf-hwinfo execution failed: {exc}"

    if completed.returncode != 0:
        err_snip = completed.stderr.decode("utf-8", errors="replace").strip()[:200]
        return None, f"zlaf-hwinfo exited with code {completed.returncode}" + (f" ({err_snip})" if err_snip else "")

    stdout_text = completed.stdout.decode("utf-8-sig", errors="replace")
    lines = stdout_text.splitlines()
    if not lines or lines[0].strip() != "7ZLAF-HWINFO/1":
        return None, "zlaf-hwinfo returned an unsupported header"

    parsed = parse_hwinfo_cpu_report(stdout_text, provider="zlaf-hwinfo")
    if parsed is None:
        return None, "zlaf-hwinfo did not report a positive logical CPU thread count"
    return parsed, ""


def detect_logical_cpu_threads(
    *,
    hwinfo_report: str | None = None,
    hwinfo_logical_cpus: int | None = None,
    force_refresh: bool = False,
) -> LogicalCpuDetection:
    """Resolve logical CPU thread count preferring HWI, with documented ``os.cpu_count()`` fallback."""
    global _CACHED_PROBED_HWINFO_DETECTION, _PROBED_HWINFO_KEY

    if hwinfo_logical_cpus is not None:
        if isinstance(hwinfo_logical_cpus, bool) or not isinstance(hwinfo_logical_cpus, int) or hwinfo_logical_cpus < 1:
            raise ValueError(f"hwinfo_logical_cpus must be a positive integer, got {hwinfo_logical_cpus!r}")
        return LogicalCpuDetection(
            logical_cpus=hwinfo_logical_cpus,
            source="hwi",
            provider="hwinfo_override",
            cpu_models=(),
            detail=f"HWI override ({hwinfo_logical_cpus} logical threads)",
        )

    if hwinfo_report is not None:
        parsed_arg = parse_hwinfo_cpu_report(hwinfo_report, provider="hwinfo_report")
        if parsed_arg is not None:
            return parsed_arg
        os_cnt = max(1, int(os.cpu_count() or 1))
        return LogicalCpuDetection(
            logical_cpus=os_cnt,
            source="os_fallback",
            provider="os.cpu_count",
            cpu_models=(),
            detail=f"Supplied HWI report lacked positive logical CPU count; using os.cpu_count()={os_cnt}",
        )

    with _HWINFO_CACHE_LOCK:
        cached_report = _CACHED_USER_HWINFO_REPORT
    if cached_report:
        parsed_cached = parse_hwinfo_cpu_report(cached_report, provider="system_info_cache")
        if parsed_cached is not None:
            return parsed_cached

    env_key = os.environ.get("Z7_HWINFO_BIN", "<default>")
    helper_bin = find_bundled_hwinfo_binary()
    probe_key = (env_key, helper_bin or "")

    fallback_reason = "bundled zlaf-hwinfo helper not found"
    if helper_bin is not None:
        with _HWINFO_CACHE_LOCK:
            if not force_refresh and _PROBED_HWINFO_KEY == probe_key and _CACHED_PROBED_HWINFO_DETECTION is not None:
                return _CACHED_PROBED_HWINFO_DETECTION
        probed, probe_err = _probe_bundled_hwinfo_once(helper_bin)
        if probed is not None:
            with _HWINFO_CACHE_LOCK:
                _PROBED_HWINFO_KEY = probe_key
                _CACHED_PROBED_HWINFO_DETECTION = probed
            return probed
        fallback_reason = probe_err or "zlaf-hwinfo probe unavailable"
    elif os.environ.get("Z7_HWINFO_BIN") is not None:
        fallback_reason = f"Z7_HWINFO_BIN={os.environ.get('Z7_HWINFO_BIN')!r} unavailable"

    os_logical = max(1, int(os.cpu_count() or 1))
    return LogicalCpuDetection(
        logical_cpus=os_logical,
        source="os_fallback",
        provider="os.cpu_count",
        cpu_models=(),
        detail=f"HWI logical thread count unavailable ({fallback_reason}); using os.cpu_count()={os_logical}",
    )


def resolve_v6_target_threads(backend: str | None, logical_cpus: int) -> int:
    """Return the unclamped V6 mode concurrency target for ``backend`` given ``logical_cpus``."""
    if isinstance(logical_cpus, bool) or not isinstance(logical_cpus, int) or logical_cpus < 1:
        raise ValueError(f"logical_cpus must be a positive integer, got {logical_cpus!r}")
    resolved = normalize_encoder_backend(backend)
    if resolved == ENCODER_BACKEND_V6_POTATO:
        return MAX_WORKERS
    if resolved == ENCODER_BACKEND_V6_STANDARD:
        return V6_STANDARD_TARGET_THREADS
    if resolved == ENCODER_BACKEND_V6_HIGH:
        return max(1, logical_cpus // 2)
    if resolved == ENCODER_BACKEND_V6_EXPERIMENTAL:
        return max(1, logical_cpus)
    raise ValueError(f"resolve_v6_target_threads requires a V6 encoder backend, got {backend!r}")


def detect_parallel_worker_budget(
    *,
    backend: str | None = None,
    max_workers_override: int | None = None,
    logical_cpus: int | None = None,
    hwinfo_report: str | None = None,
    affinity_cpus: int | None = None,
    avail_memory_bytes: int | None = None,
    total_memory_bytes: int | None = None,
) -> ParallelWorkerBudget:
    """Compute a bounded worker count for V6 encoder modes from HWI/OS logical threads, CPU affinity, and RAM."""
    resolved_mode = normalize_encoder_backend(backend)
    if resolved_mode == ENCODER_BACKEND_CLASSIC:
        raise ValueError("detect_parallel_worker_budget applies to V6 backends, not 'classic'")
    mode_spec = get_encoder_backend_spec(resolved_mode)

    if max_workers_override is not None:
        if isinstance(max_workers_override, bool) or not isinstance(max_workers_override, int) or max_workers_override < 1:
            raise ValueError(f"max_workers must be a positive integer, got {max_workers_override!r}")
    if logical_cpus is not None:
        if isinstance(logical_cpus, bool) or not isinstance(logical_cpus, int) or logical_cpus < 1:
            raise ValueError(f"logical_cpus must be a positive integer, got {logical_cpus!r}")

    os_logical, det_affinity = _detect_cpu_counts()
    if logical_cpus is not None:
        cpu_det = LogicalCpuDetection(
            logical_cpus=logical_cpus,
            source="hwi",
            provider="explicit_logical_cpus",
            cpu_models=(),
            detail=f"explicit logical_cpus={logical_cpus}",
        )
    else:
        cpu_det = detect_logical_cpu_threads(hwinfo_report=hwinfo_report)

    if affinity_cpus is not None:
        if isinstance(affinity_cpus, bool) or not isinstance(affinity_cpus, int) or affinity_cpus < 1:
            raise ValueError(f"affinity_cpus must be a positive integer, got {affinity_cpus!r}")
        eff_affinity = affinity_cpus
        eff_logical = logical_cpus if logical_cpus is not None else max(cpu_det.logical_cpus, os_logical, eff_affinity)
    else:
        eff_affinity = det_affinity
        eff_logical = cpu_det.logical_cpus

    if avail_memory_bytes is None and total_memory_bytes is None:
        det_avail_mem, det_total_mem = _detect_memory_bytes()
    else:
        det_avail_mem, det_total_mem = avail_memory_bytes, total_memory_bytes

    target_workers = resolve_v6_target_threads(resolved_mode, eff_logical)
    cpu_cap = max(1, eff_affinity)

    mem_reason = "ram_ok"
    if det_total_mem is not None and det_total_mem < PARALLEL_MIN_TOTAL_RAM_BYTES:
        memory_cap = 1
        mem_reason = "low_total_ram"
    elif det_avail_mem is not None:
        if det_avail_mem < PARALLEL_MAIN_RESERVE_BYTES + PARALLEL_PER_WORKER_BYTES:
            memory_cap = 1
            mem_reason = "low_avail_ram"
        else:
            memory_cap = max(
                1,
                int((det_avail_mem - PARALLEL_MAIN_RESERVE_BYTES) // PARALLEL_PER_WORKER_BYTES),
            )
    else:
        memory_cap = 1 if resolved_mode == ENCODER_BACKEND_V6_POTATO else 4
        mem_reason = "unknown_ram_conservative"

    if resolved_mode == ENCODER_BACKEND_V6_POTATO:
        hw_cap = 1
    else:
        hw_cap = max(1, min(target_workers, cpu_cap, memory_cap))

    clamp_reasons: list[str] = []
    if cpu_cap < target_workers:
        clamp_reasons.append("cpu_affinity")
    if memory_cap < target_workers:
        clamp_reasons.append(mem_reason if mem_reason != "ram_ok" else "avail_ram")

    if max_workers_override is not None:
        chosen = max(1, min(max_workers_override, hw_cap))
        if max_workers_override > chosen:
            if max_workers_override > target_workers and "mode_target_cap" not in clamp_reasons:
                clamp_reasons.append("mode_target_cap")
            reason = f"override_capped({max_workers_override}->{chosen})"
        else:
            reason = f"override({max_workers_override})"
    else:
        chosen = hw_cap
        if resolved_mode == ENCODER_BACKEND_V6_POTATO:
            reason = "potato_single_thread(1)"
        elif chosen == 1 and eff_affinity <= 1:
            reason = "single_cpu_affinity"
        elif mem_reason != "ram_ok" and memory_cap <= cpu_cap and memory_cap < target_workers:
            reason = mem_reason
        elif memory_cap < target_workers and memory_cap <= cpu_cap:
            reason = f"avail_ram_bounded({target_workers}->{chosen})"
        elif cpu_cap < target_workers:
            reason = f"cpu_bounded({eff_affinity}_cpus->{chosen})"
        else:
            reason = f"mode_target({resolved_mode}:{chosen})"

    clamped = chosen < (max_workers_override if max_workers_override is not None else target_workers)

    return ParallelWorkerBudget(
        logical_cpus=eff_logical,
        affinity_cpus=eff_affinity,
        avail_memory_bytes=det_avail_mem,
        total_memory_bytes=det_total_mem,
        cpu_cap=cpu_cap,
        memory_cap=memory_cap,
        max_workers=chosen,
        reason=reason,
        mode=resolved_mode,
        mode_label=mode_spec.label,
        target_workers=target_workers,
        logical_cpu_source=cpu_det.source,
        logical_cpu_detail=cpu_det.detail,
        clamped=clamped,
        clamp_reasons=tuple(clamp_reasons),
    )


def _init_parallel_worker() -> None:
    """Pin BLAS/OpenMP thread pools inside spawned workers to 1 thread to prevent oversubscription."""
    for env_key in (
        "OMP_NUM_THREADS",
        "OPENBLAS_NUM_THREADS",
        "MKL_NUM_THREADS",
        "VECLIB_MAXIMUM_THREADS",
        "NUMEXPR_NUM_THREADS",
    ):
        os.environ[env_key] = "1"

    search_roots: list[str] = []
    meipass = getattr(sys, "_MEIPASS", None)
    if isinstance(meipass, str) and meipass:
        search_roots.append(meipass)
    np_file = getattr(np, "__file__", None)
    if isinstance(np_file, str) and np_file:
        search_roots.append(os.path.dirname(os.path.dirname(os.path.abspath(np_file))))

    seen_dirs: set[str] = set()
    for root_dir in search_roots:
        for lib_dir_name in ("numpy.libs", ".libs"):
            libs_dir = os.path.join(root_dir, lib_dir_name)
            if libs_dir in seen_dirs or not os.path.isdir(libs_dir):
                continue
            seen_dirs.add(libs_dir)
            for dll_path in _glob.glob(os.path.join(libs_dir, "*openblas*")):
                try:
                    dll = ctypes.CDLL(dll_path)
                    for sym_name in ("scipy_openblas_set_num_threads64_", "openblas_set_num_threads"):
                        fn = getattr(dll, sym_name, None)
                        if fn is not None:
                            fn.argtypes = [ctypes.c_int]
                            fn.restype = None
                            fn(1)
                            break
                except (OSError, AttributeError, TypeError, ValueError) as exc:
                    warnings.warn(
                        f"Optional OpenBLAS thread-cap symbol probe failed for {dll_path!r}: {exc}",
                        RuntimeWarning,
                        stacklevel=2,
                    )


def _stage1_parallel_chunk_worker(args: tuple[int, bytes, int, int, dict]):
    """Run deterministic Stage 1 LPC + grouped Sign-LMS on one 256K-frame PCM chunk."""
    chunk_idx, raw_pcm, sample_width, channels, cfg = args
    samples_chunk = _pcm_chunk_to_int64(raw_pcm, sample_width, channels)
    return chunk_idx, _process_streaming_chunk(samples_chunk, cfg, sample_width, lambda: None)


def _stage2_pilot_shm_worker(args: tuple[int, str, int, str, np.ndarray, int, str, int, int]):
    """Evaluate one Rice ``(part_size, kind)`` pilot candidate against shared ``zz_flat`` without copying."""
    cand_idx, shm_name, n_zz, dtype_str, plens_psz, psz, kind, ecap, total_samples = args
    shm_view = _mp_shm.SharedMemory(name=shm_name, create=False)
    try:
        zz_view = np.ndarray((n_zz,), dtype=np.dtype(dtype_str), buffer=shm_view.buf)
        noop = lambda: None
        all_k = _optimize_partition_k_vectorized(zz_view, plens_psz, psz, ecap, noop)
        rem_bytes_exact = int(np.sum((plens_psz.astype(np.int64) * all_k.astype(np.int64) + 7) >> 3))
        q_main, esc_raw = _extract_quotients_and_escapes(zz_view, plens_psz, all_k, psz, ecap)
        q_packed, emode, lc = _pack_quotients_for_mode(q_main, kind)
        k_raw = _encode_k_delta(all_k)

        qp_sample = _pilot_sample_packed_by_samples(q_packed, kind, total_samples, 262144)
        qp_comp = _lzma2_compress_bounded(qp_sample, 3, 64, 0, 262144, lc=lc)
        est_qm = int(len(qp_comp) * (len(q_packed) / max(1, len(qp_sample))))

        esc_sample = _pilot_sample_bytes(esc_raw, 32768)
        esc_comp = _lzma2_compress_bounded(esc_sample, 3, 64, 0, 262144, lc=0) if esc_sample else b""
        est_qe = int(len(esc_comp) * (len(esc_raw) / max(1, len(esc_sample)))) if esc_raw else 0

        k_sample = _pilot_sample_bytes(k_raw, 32768)
        k_comp = _lzma2_compress_bounded(k_sample, 3, 64, 0, 262144, lc=0) if k_sample else b""
        est_k = int(len(k_comp) * (len(k_raw) / max(1, len(k_sample)))) if k_raw else 0

        est_total = est_k + est_qm + est_qe + rem_bytes_exact
        # Free large temporary quotient buffers inside worker before returning compact k arrays
        del q_main, q_packed, esc_raw
        return cand_idx, est_total, psz, kind, emode, lc, all_k, k_raw, rem_bytes_exact
    finally:
        shm_view.close()


def _shutdown_process_pool(
    pex: concurrent.futures.ProcessPoolExecutor | None,
    *,
    force_kill: bool,
) -> None:
    """Cleanly join or forcefully terminate & reap owned child worker processes."""
    if pex is None:
        return
    if not force_kill:
        pex.shutdown(wait=True, cancel_futures=False)
        return
    procs = list((getattr(pex, "_processes", None) or {}).values())
    try:
        pex.shutdown(wait=False, cancel_futures=True)
    except Exception:
        pass
    for proc in procs:
        if proc is not None and proc.is_alive():
            try:
                proc.terminate()
            except OSError:
                pass
    for proc in procs:
        if proc is not None:
            try:
                proc.join(timeout=2.0)
            except (OSError, ValueError):
                pass


def _await_futures_cancellable(
    futures: list[concurrent.futures.Future],
    check_cancel: Callable[[], None],
    poll_interval: float = 0.04,
) -> list:
    """Wait on futures while polling ``check_cancel`` every ``poll_interval`` seconds."""
    pending = set(futures)
    while pending:
        check_cancel()
        done, pending = concurrent.futures.wait(
            pending,
            timeout=poll_interval,
            return_when=concurrent.futures.FIRST_COMPLETED,
        )
        for fut in done:
            # Propagate worker failures immediately without waiting for remaining futures
            fut.result()
    check_cancel()
    return [fut.result() for fut in futures]


def _stage2_entropy_and_headers_parallel(
    zz_arr: np.ndarray,
    per_ch_nrs: list[np.ndarray],
    meta_raw: bytes,
    warmup_raw: bytes,
    warm_elem_bytes: int,
    cfg: dict,
    pex: concurrent.futures.ProcessPoolExecutor | None,
    shm_name: str | None,
    thread_workers: int,
    core,
    parent_cancel_flag,
    check_cancel: Callable[[], None],
    on_pilot_done: Callable[[], None] | None = None,
):
    """Run Stage 2 Rice pilot (shared-memory multi-process when ``pex`` is active) and
    GIL-releasing LZMA2 stream compression across bounded threads with bit-exact ``low_end`` output.
    """
    preset = cfg["preset"]
    nice_len = cfg["nice_len"]
    depth = cfg["depth"]
    max_dict = cfg["max_dict"]
    dict_small = min(max_dict, 1024 * 1024)
    cand_pszs = cfg.get("cand_part_sizes", (cfg["part_size"],))
    total_samples = int(len(zz_arr))

    plens_cache: dict[int, np.ndarray] = {
        psz: _build_plens_for_part_size(per_ch_nrs, psz) for psz in cand_pszs
    }

    cand_specs = [
        (idx, psz, kind, ecap)
        for idx, (psz, (kind, ecap)) in enumerate(
            (psz, ke) for psz in cand_pszs for ke in (("nibble", 15), ("crumb", 3))
        )
    ]

    pilot_compact: list[tuple] = []
    in_proc_q_cache: dict[tuple[int, str], tuple[bytes, bytes]] = {}

    if pex is not None and shm_name is not None and total_samples > 0:
        pilot_futs = [
            pex.submit(
                _stage2_pilot_shm_worker,
                (
                    cand_idx,
                    shm_name,
                    total_samples,
                    zz_arr.dtype.str,
                    plens_cache[psz],
                    psz,
                    kind,
                    ecap,
                    total_samples,
                ),
            )
            for cand_idx, psz, kind, ecap in cand_specs
        ]
        pilot_compact = sorted(
            _await_futures_cancellable(pilot_futs, check_cancel),
            key=lambda item: item[0],
        )
    else:
        for cand_idx, psz, kind, ecap in cand_specs:
            check_cancel()
            plens_psz = plens_cache[psz]
            all_k = _optimize_partition_k_vectorized(zz_arr, plens_psz, psz, ecap, check_cancel)
            rem_bytes_exact = int(np.sum((plens_psz.astype(np.int64) * all_k.astype(np.int64) + 7) >> 3))
            q_main, esc_raw = _extract_quotients_and_escapes(zz_arr, plens_psz, all_k, psz, ecap)
            q_packed, emode, lc = _pack_quotients_for_mode(q_main, kind)
            k_raw = _encode_k_delta(all_k)

            qp_sample = _pilot_sample_packed_by_samples(q_packed, kind, total_samples, 262144)
            qp_comp = _lzma2_compress_bounded(qp_sample, 3, 64, 0, 262144, lc=lc)
            est_qm = int(len(qp_comp) * (len(q_packed) / max(1, len(qp_sample))))

            esc_sample = _pilot_sample_bytes(esc_raw, 32768)
            esc_comp = _lzma2_compress_bounded(esc_sample, 3, 64, 0, 262144, lc=0) if esc_sample else b""
            est_qe = int(len(esc_comp) * (len(esc_raw) / max(1, len(esc_sample)))) if esc_raw else 0

            k_sample = _pilot_sample_bytes(k_raw, 32768)
            k_comp = _lzma2_compress_bounded(k_sample, 3, 64, 0, 262144, lc=0) if k_sample else b""
            est_k = int(len(k_comp) * (len(k_raw) / max(1, len(k_sample)))) if k_raw else 0

            est_total = est_k + est_qm + est_qe + rem_bytes_exact
            in_proc_q_cache[(psz, kind)] = (q_packed, esc_raw)
            pilot_compact.append((cand_idx, est_total, psz, kind, emode, lc, all_k, k_raw, rem_bytes_exact))

    if on_pilot_done is not None:
        on_pilot_done()

    # Byte-Planes pilot check (identical threshold to single-worker low_end)
    max_z = int(np.max(zz_arr)) if zz_arr.size else 0
    num_planes = max(1, (max_z.bit_length() + 7) // 8)
    best_rice_est = min(c[1] for c in pilot_compact)
    bp_est = 1 << 60
    if zz_arr.size > 0 and (num_planes <= 2 or best_rice_est < len(zz_arr) // 2):
        check_cancel()
        bp_est_sum = 0
        sample_zz = zz_arr[: min(len(zz_arr), 32768)]
        scale_bp = len(zz_arr) / max(1, len(sample_zz))
        for i in range(num_planes):
            pb_s = ((sample_zz >> np.uint64(8 * i)) & np.uint64(0xFF)).astype(np.uint8).tobytes()
            bp_est_sum += int(len(_lzma2_compress_bounded(pb_s, 2, 64, 0, 131072, lc=0)) * scale_bp) + 4
        bp_est = bp_est_sum

    pilot_nibble = sorted([c for c in pilot_compact if c[3] == "nibble"], key=lambda item: item[1])
    pilot_crumb = sorted([c for c in pilot_compact if c[3] == "crumb"], key=lambda item: item[1])
    finalists_compact = []
    if pilot_nibble:
        finalists_compact.append(pilot_nibble[0])
    if pilot_crumb:
        finalists_compact.append(pilot_crumb[0])
    finalists_compact.sort(key=lambda item: item[1])

    active_finalists = [finalists_compact[0]]
    if len(finalists_compact) > 1 and finalists_compact[1][1] <= int(finalists_compact[0][1] * 1.015):
        active_finalists.append(finalists_compact[1])

    # Materialize q_packed & esc_raw ONLY for the 1 or 2 active finalists
    finalist_payloads = []
    for _, c_est, c_psz, c_kind, c_emode, c_lc, c_k, c_kr, c_rem_exact in active_finalists:
        check_cancel()
        cached_qe = in_proc_q_cache.pop((c_psz, c_kind), None)
        if cached_qe is not None:
            c_qp, c_esc = cached_qe
        else:
            ecap = 15 if c_kind == "nibble" else 3
            q_main, c_esc = _extract_quotients_and_escapes(zz_arr, plens_cache[c_psz], c_k, c_psz, ecap)
            c_qp, _, _ = _pack_quotients_for_mode(q_main, c_kind)
            del q_main
        finalist_payloads.append((c_est, c_psz, c_kind, c_emode, c_lc, c_k, c_qp, c_esc, c_kr, c_rem_exact))
    in_proc_q_cache.clear()

    abort_evt = threading.Event()
    tls_obj = getattr(core, "_DECODE_TLS", None)

    def _run_lzma_in_thread(
        data: bytes,
        lz_preset: int,
        lz_nice: int,
        lz_depth: int,
        lz_dict: int,
        lz_lc: int = 0,
        lz_lp: int = 0,
        lz_pb: int = 0,
        lz_delta: int = 0,
    ) -> bytes:
        if tls_obj is not None and parent_cancel_flag is not None:
            tls_obj.cancel_flag = parent_cancel_flag
        try:
            def _thr_cancel():
                if abort_evt.is_set():
                    raise _ParallelSiblingAborted()
                check_cancel()

            return _lzma2_compress_bounded(
                data,
                lz_preset,
                lz_nice,
                lz_depth,
                lz_dict,
                lc=lz_lc,
                lp=lz_lp,
                pb=lz_pb,
                delta_dist=lz_delta,
                check_cancel=_thr_cancel,
            )
        finally:
            if tls_obj is not None and parent_cancel_flag is not None:
                tls_obj.cancel_flag = None

    if thread_workers <= 1:
        meta_blob = _lzma2_compress_bounded(meta_raw, preset, nice_len, depth, dict_small, lc=0, check_cancel=check_cancel)
        warm_plain = _lzma2_compress_bounded(warmup_raw, preset, nice_len, depth, dict_small, lc=0, check_cancel=check_cancel)
        warm_delta = (
            _lzma2_compress_bounded(
                warmup_raw, preset, nice_len, depth, dict_small, lc=2, lp=0, pb=2, delta_dist=warm_elem_bytes, check_cancel=check_cancel
            )
            if len(warmup_raw) >= 64
            else warm_plain
        )
        warmup_blob = warm_delta if len(warm_delta) < len(warm_plain) else warm_plain
        comp_finalists = []
        for _, c_psz, c_kind, c_emode, c_lc, c_k, c_qp, c_esc, c_kr, c_rem_exact in finalist_payloads:
            kb = _lzma2_compress_bounded(c_kr, preset, nice_len, depth, dict_small, lc=0, check_cancel=check_cancel)
            eb = _lzma2_compress_bounded(c_esc, preset, nice_len, depth, dict_small, lc=0, check_cancel=check_cancel)
            qmb = _lzma2_compress_bounded(c_qp, preset, nice_len, depth, max_dict, lc=c_lc, check_cancel=check_cancel)
            comp_finalists.append((len(kb) + len(eb) + len(qmb) + c_rem_exact, c_psz, c_kind, c_emode, c_k, kb, qmb, eb))
    else:
        tex = concurrent.futures.ThreadPoolExecutor(max_workers=thread_workers)
        try:
            fut_meta = tex.submit(_run_lzma_in_thread, meta_raw, preset, nice_len, depth, dict_small, 0)
            fut_wplain = tex.submit(_run_lzma_in_thread, warmup_raw, preset, nice_len, depth, dict_small, 0)
            fut_wdelta = (
                tex.submit(_run_lzma_in_thread, warmup_raw, preset, nice_len, depth, dict_small, 2, 0, 2, warm_elem_bytes)
                if len(warmup_raw) >= 64
                else None
            )
            cand_futs = []
            for _, c_psz, c_kind, c_emode, c_lc, c_k, c_qp, c_esc, c_kr, c_rem_exact in finalist_payloads:
                fk = tex.submit(_run_lzma_in_thread, c_kr, preset, nice_len, depth, dict_small, 0)
                fe = tex.submit(_run_lzma_in_thread, c_esc, preset, nice_len, depth, dict_small, 0)
                fq = tex.submit(_run_lzma_in_thread, c_qp, preset, nice_len, depth, max_dict, c_lc)
                cand_futs.append((c_psz, c_kind, c_emode, c_k, c_rem_exact, fk, fe, fq))

            all_futs = [fut_meta, fut_wplain]
            if fut_wdelta is not None:
                all_futs.append(fut_wdelta)
            for _, _, _, _, _, fk, fe, fq in cand_futs:
                all_futs.extend((fk, fe, fq))

            _await_futures_cancellable(all_futs, check_cancel)
            meta_blob = fut_meta.result()
            warm_plain = fut_wplain.result()
            warm_delta = fut_wdelta.result() if fut_wdelta is not None else warm_plain
            warmup_blob = warm_delta if len(warm_delta) < len(warm_plain) else warm_plain

            comp_finalists = []
            for c_psz, c_kind, c_emode, c_k, c_rem_exact, fk, fe, fq in cand_futs:
                kb, eb, qmb = fk.result(), fe.result(), fq.result()
                comp_finalists.append((len(kb) + len(eb) + len(qmb) + c_rem_exact, c_psz, c_kind, c_emode, c_k, kb, qmb, eb))
        except BaseException:
            abort_evt.set()
            tex.shutdown(wait=True, cancel_futures=True)
            raise
        else:
            tex.shutdown(wait=True)

    del finalist_payloads
    best_full = comp_finalists[0]
    if len(comp_finalists) > 1 and comp_finalists[1][0] < best_full[0]:
        best_full = comp_finalists[1]

    _, win_psz, win_kind, win_emode, win_k, k_blob, q_main_blob, q_esc_blob = best_full
    win_plens = plens_cache[win_psz]
    rem_raw = _pack_remainders_vectorized(zz_arr, win_plens, win_k, win_psz, check_cancel)

    rem_blob, rem_flag = rem_raw, 0
    if cfg.get("test_rem_lzma") and len(rem_raw) > 4096:
        rem_sample = _pilot_sample_bytes(rem_raw, 32768)
        rem_pilot = _lzma2_compress_bounded(rem_sample, 2, 64, 0, 131072, lc=0)
        if len(rem_pilot) < int(len(rem_sample) * 0.992):
            cand_rem = _lzma2_compress_bounded(rem_raw, preset, nice_len, depth, max_dict, lc=0, check_cancel=check_cancel)
            if len(cand_rem) < len(rem_raw):
                rem_blob, rem_flag = cand_rem, 1

    rice_total = len(k_blob) + len(q_main_blob) + len(q_esc_blob) + len(rem_blob)
    winner_label = f"{win_kind.capitalize()}-Rice (psz={win_psz}, cal-k)"
    race_summary = [(winner_label, rice_total)]

    if bp_est < int(rice_total * 1.05) and zz_arr.size > 0:
        check_cancel()
        zz_u64 = zz_arr.astype(np.uint64, copy=False)
        plane_raws = [
            ((zz_u64 >> np.uint64(8 * i)) & np.uint64(0xFF)).astype(np.uint8).tobytes()
            for i in range(num_planes)
        ]
        if thread_workers <= 1 or num_planes == 1:
            plane_blobs = [
                _lzma2_compress_bounded(p_bytes, preset, nice_len, depth, max_dict, lc=0, check_cancel=check_cancel)
                for p_bytes in plane_raws
            ]
        else:
            abort_bp = threading.Event()
            tex_bp = concurrent.futures.ThreadPoolExecutor(max_workers=min(thread_workers, num_planes))
            try:
                def _run_bp(p_bytes: bytes) -> bytes:
                    if tls_obj is not None and parent_cancel_flag is not None:
                        tls_obj.cancel_flag = parent_cancel_flag
                    try:
                        def _bp_cancel():
                            if abort_bp.is_set():
                                raise _ParallelSiblingAborted()
                            check_cancel()

                        return _lzma2_compress_bounded(
                            p_bytes, preset, nice_len, depth, max_dict, lc=0, check_cancel=_bp_cancel
                        )
                    finally:
                        if tls_obj is not None and parent_cancel_flag is not None:
                            tls_obj.cancel_flag = None

                bp_futs = [tex_bp.submit(_run_bp, p_bytes) for p_bytes in plane_raws]
                plane_blobs = _await_futures_cancellable(bp_futs, check_cancel)
            except BaseException:
                abort_bp.set()
                tex_bp.shutdown(wait=True, cancel_futures=True)
                raise
            else:
                tex_bp.shutdown(wait=True)

        packed_bp = b"".join(struct.pack("<I", len(pb)) + pb for pb in plane_blobs)
        bp_lbl = f"Byte-Planes ({num_planes}P)"
        race_summary.append((bp_lbl, len(packed_bp)))
        if len(packed_bp) < rice_total:
            return (
                meta_blob,
                warmup_blob,
                win_psz,
                0,
                num_planes,
                bp_lbl,
                b"",
                packed_bp,
                b"",
                b"",
                sorted(race_summary, key=lambda x: x[1]),
            )

    return (
        meta_blob,
        warmup_blob,
        win_psz,
        win_emode,
        rem_flag,
        winner_label,
        k_blob,
        q_main_blob,
        q_esc_blob,
        rem_blob,
        sorted(race_summary, key=lambda x: x[1]),
    )


def encode_audio_to_7zlaf_v5_low_end_parallel(
    core,
    src_path: str,
    out_path: str,
    profile_name: str,
    tags: dict | None = None,
    art_bytes: bytes = b"",
    progress_cb: Callable[[str], None] | None = None,
    cancel_check: Callable[[], None] | None = None,
    *,
    backend: str = ENCODER_BACKEND_V6_STANDARD,
    max_workers: int | None = None,
    hwinfo_report: str | None = None,
) -> dict:
    """Encode ``src_path`` to a bit-exact ``.7ZLAF`` v5 file using V6 CPU/RAM-bounded parallelism."""
    resolved_backend = normalize_encoder_backend(backend)
    if resolved_backend == ENCODER_BACKEND_V6_POTATO:
        return encode_audio_to_7zlaf_v5_low_end(
            core,
            src_path,
            out_path,
            profile_name,
            tags=tags,
            art_bytes=art_bytes,
            progress_cb=progress_cb,
            cancel_check=cancel_check,
            backend=ENCODER_BACKEND_V6_POTATO,
            max_workers=max_workers,
            hwinfo_report=hwinfo_report,
        )
    if not is_v6_parallel_backend(resolved_backend):
        raise ValueError(
            f"encode_audio_to_7zlaf_v5_low_end_parallel requires a V6 parallel backend, got {backend!r}"
        )

    t0 = time.perf_counter()
    short_profile, cfg = resolve_low_end_profile(profile_name)
    budget = detect_parallel_worker_budget(
        backend=resolved_backend,
        max_workers_override=max_workers,
        hwinfo_report=hwinfo_report,
    )
    mode_label = budget.mode_label
    clamp_suffix = (
        f" [clamped from {budget.target_workers} -> {budget.max_workers}: {', '.join(budget.clamp_reasons)}]"
        if budget.clamped and budget.clamp_reasons
        else ""
    )

    tls_obj = getattr(core, "_DECODE_TLS", None)
    parent_cancel_flag = getattr(tls_obj, "cancel_flag", None) if tls_obj is not None else None

    def check_cancel():
        if cancel_check is not None:
            cancel_check()
        if hasattr(core, "_check_decode_cancelled"):
            core._check_decode_cancelled()

    def report(msg: str):
        check_cancel()
        if progress_cb is not None:
            progress_cb(msg)

    out_dir = os.path.dirname(os.path.abspath(out_path))
    os.makedirs(out_dir, exist_ok=True)
    orig_size = os.path.getsize(src_path)

    pcm_hasher = hashlib.sha256()
    pcm_total_bytes = 0
    num_frames = 0
    channels = sample_width = sample_rate = 0

    pex: concurrent.futures.ProcessPoolExecutor | None = None
    shm_blk: _mp_shm.SharedMemory | None = None
    saved_blas_env: dict[str, str | None] = {}
    used_process_pool = False
    effective_workers = 1

    def _restore_spawn_blas_env() -> None:
        if not saved_blas_env:
            return
        for env_key, prev_val in saved_blas_env.items():
            if prev_val is None:
                os.environ.pop(env_key, None)
            else:
                os.environ[env_key] = prev_val
        saved_blas_env.clear()

    try:
        chunk_iter = iter(
            _iter_source_audio_chunks(core, src_path, STREAM_FRAMES_PER_CHUNK, check_cancel, work_dir=out_dir)
        )
        first_item = next(chunk_iter, None)
        if first_item is None:
            raise ValueError("Source audio contains 0 frames.")

        info0, samples0, raw0 = first_item
        channels = int(info0["channels"])
        sample_width = int(info0["sample_width"])
        sample_rate = int(info0["sample_rate"])
        est_total = int(info0.get("num_frames") or 0)
        if samples0.shape[0] <= 0 or channels <= 0:
            raise ValueError("Source audio contains 0 frames.")

        pcm_hasher.update(raw0)
        pcm_total_bytes += len(raw0)
        num_frames += int(samples0.shape[0])

        second_item = next(chunk_iter, None)
        ordered_tuples: list[tuple] = []

        if second_item is None or budget.max_workers <= 1:
            # Single-chunk clip (<= 256K frames) or single-worker hardware budget:
            # stay in-process for Stage 1 (zero mp.spawn overhead); use threads for Stage 2 LZMA2 when >1 CPU.
            effective_workers = 1 if budget.max_workers <= 1 else min(budget.max_workers, PARALLEL_STAGE2_MAX_LZMA_STREAMS)
            w_lbl = "1 worker" if effective_workers == 1 else f"1 chunk + {effective_workers} LZMA threads"
            report(f"{mode_label} ({short_profile}, {w_lbl}){clamp_suffix}: streaming {os.path.basename(src_path)}...")
            ordered_tuples.append(_process_streaming_chunk(samples0, cfg, sample_width, check_cancel))
            del samples0, raw0

            if second_item is not None:
                chunk_idx = 1
                cur_item = second_item
                while cur_item is not None:
                    c_info, c_samples, c_raw = cur_item
                    pcm_hasher.update(c_raw)
                    pcm_total_bytes += len(c_raw)
                    num_frames += int(c_samples.shape[0])
                    c_est = int(c_info.get("num_frames") or est_total or 0)
                    if c_est > 0:
                        pct = min(99, int(num_frames * 100 / c_est))
                        report(f"{mode_label} Stage 1/3: LPC+LMS streaming ({pct}%, 1 worker){clamp_suffix}...")
                    else:
                        report(f"{mode_label} Stage 1/3: LPC+LMS chunk {chunk_idx + 1} (1 worker){clamp_suffix}...")
                    ordered_tuples.append(_process_streaming_chunk(c_samples, cfg, sample_width, check_cancel))
                    del c_samples, c_raw
                    chunk_idx += 1
                    cur_item = next(chunk_iter, None)
        else:
            # Multi-chunk track with >= 2 worker budget: launch bounded ProcessPoolExecutor
            if _MODULE_DIR and _MODULE_DIR not in sys.path:
                sys.path.insert(0, _MODULE_DIR)
            if est_total > 0:
                est_chunks = max(2, (est_total + STREAM_FRAMES_PER_CHUNK - 1) // STREAM_FRAMES_PER_CHUNK)
                effective_workers = min(budget.max_workers, max(est_chunks, min(6, budget.max_workers)))
            else:
                effective_workers = budget.max_workers

            report(
                f"{mode_label} ({short_profile}, {effective_workers} workers){clamp_suffix}: "
                f"streaming {os.path.basename(src_path)}..."
            )
            for env_key in (
                "OMP_NUM_THREADS",
                "OPENBLAS_NUM_THREADS",
                "MKL_NUM_THREADS",
                "VECLIB_MAXIMUM_THREADS",
                "NUMEXPR_NUM_THREADS",
            ):
                saved_blas_env[env_key] = os.environ.get(env_key)
                os.environ[env_key] = "1"
            ctx = mp.get_context("spawn")
            pex = concurrent.futures.ProcessPoolExecutor(
                max_workers=effective_workers,
                mp_context=ctx,
                initializer=_init_parallel_worker,
            )
            used_process_pool = True

            # Drop parent int64 view of chunk 0 and chunk 1; pass compact raw PCM bytes to workers
            del samples0
            info1, samples1, raw1 = second_item
            frames1 = int(samples1.shape[0])
            del samples1
            pcm_hasher.update(raw1)
            pcm_total_bytes += len(raw1)
            num_frames += frames1

            inflight: dict[concurrent.futures.Future, int] = {}
            completed_map: dict[int, tuple] = {}
            max_inflight = effective_workers * 2

            f0 = pex.submit(_stage1_parallel_chunk_worker, (0, raw0, sample_width, channels, cfg))
            inflight[f0] = 0
            del raw0
            f1 = pex.submit(_stage1_parallel_chunk_worker, (1, raw1, sample_width, channels, cfg))
            inflight[f1] = 1
            del raw1
            submitted_chunks = 2
            done_chunks = 0
            source_exhausted = False

            while not source_exhausted or inflight:
                check_cancel()
                while not source_exhausted and len(inflight) < max_inflight:
                    nxt = next(chunk_iter, None)
                    if nxt is None:
                        source_exhausted = True
                        break
                    c_info, c_samples, c_raw = nxt
                    c_frames = int(c_samples.shape[0])
                    del c_samples
                    pcm_hasher.update(c_raw)
                    pcm_total_bytes += len(c_raw)
                    num_frames += c_frames
                    est_total = int(c_info.get("num_frames") or est_total or 0)
                    fut = pex.submit(
                        _stage1_parallel_chunk_worker,
                        (submitted_chunks, c_raw, sample_width, channels, cfg),
                    )
                    inflight[fut] = submitted_chunks
                    del c_raw
                    submitted_chunks += 1

                if not inflight:
                    break

                done_set, _ = concurrent.futures.wait(
                    inflight,
                    timeout=0.04,
                    return_when=concurrent.futures.FIRST_COMPLETED,
                )
                for fut in done_set:
                    inflight.pop(fut, None)
                    c_idx, c_tup = fut.result()
                    completed_map[c_idx] = c_tup
                    done_chunks += 1
                    denom_chunks = (
                        max(submitted_chunks, (est_total + STREAM_FRAMES_PER_CHUNK - 1) // STREAM_FRAMES_PER_CHUNK)
                        if est_total > 0 and not source_exhausted
                        else submitted_chunks
                    )
                    pct = min(99, int(done_chunks * 100 / max(1, denom_chunks)))
                    report(
                        f"{mode_label} Stage 1/3: LPC+LMS ({pct}%, {effective_workers} workers)..."
                    )

            ordered_tuples = [completed_map.pop(i) for i in range(submitted_chunks)]

        if num_frames == 0 or channels <= 0:
            raise ValueError("Source audio contains 0 frames.")

        orig_hash = pcm_hasher.hexdigest()
        pcm_size = pcm_total_bytes + 44

        parts_blens, parts_smodes = [], []
        parts_orders, parts_hc, parts_shifts, parts_lms = [], [], [], []
        parts_sc, parts_cc, parts_warm = [], [], []
        per_ch_zz_parts: list[list[np.ndarray]] = [[] for _ in range(channels)]
        per_ch_nr_parts: list[list[np.ndarray]] = [[] for _ in range(channels)]

        for tup in ordered_tuples:
            if tup[0].size:
                parts_blens.append(tup[0])
                parts_smodes.append(tup[1])
                parts_orders.append(tup[2])
                parts_hc.append(tup[3])
                parts_shifts.append(tup[4])
                parts_lms.append(tup[5])
            if tup[6].size:
                parts_sc.append(tup[6])
            if tup[7].size:
                parts_cc.append(tup[7])
            if tup[8].size:
                parts_warm.append(tup[8])
            for c in range(channels):
                if tup[9][c].size:
                    per_ch_zz_parts[c].append(tup[9][c])
                if tup[10][c].size:
                    per_ch_nr_parts[c].append(tup[10][c])
        ordered_tuples.clear()

        block_lens = np.concatenate(parts_blens)
        stereo_modes = np.concatenate(parts_smodes)
        all_orders = np.concatenate(parts_orders)
        all_has_cross = np.concatenate(parts_hc)
        all_shifts = np.concatenate(parts_shifts)
        all_lms_modes = np.concatenate(parts_lms)
        all_self_coeffs = np.concatenate(parts_sc) if parts_sc else np.empty(0, dtype="<i2")
        all_cross_coeffs = np.concatenate(parts_cc) if parts_cc else np.empty(0, dtype="<i2")
        all_warmups = np.concatenate(parts_warm) if parts_warm else np.empty(0, dtype=np.int64)
        del parts_blens, parts_smodes, parts_orders, parts_hc, parts_shifts, parts_lms
        del parts_sc, parts_cc, parts_warm

        use_u64 = any(arr.dtype == np.uint64 for ch_list in per_ch_zz_parts for arr in ch_list)
        target_zz_dtype = np.dtype(np.uint64 if use_u64 else np.uint32)
        total_zz_len = sum(int(arr.size) for ch_list in per_ch_zz_parts for arr in ch_list)

        if pex is not None and total_zz_len > 0:
            # Write zz_flat directly into a single SharedMemory buffer (zero extra copies per worker!)
            shm_blk = _mp_shm.SharedMemory(create=True, size=max(1, total_zz_len * target_zz_dtype.itemsize))
            zz_arr = np.ndarray((total_zz_len,), dtype=target_zz_dtype, buffer=shm_blk.buf)
            write_pos = 0
            for c in range(channels):
                for part_arr in per_ch_zz_parts[c]:
                    plen = int(part_arr.size)
                    if plen:
                        zz_arr[write_pos : write_pos + plen] = part_arr
                        write_pos += plen
                per_ch_zz_parts[c].clear()
            del per_ch_zz_parts
            shm_name = shm_blk.name
        else:
            ch_zz_arrays = [
                np.concatenate([a.astype(target_zz_dtype, copy=False) for a in per_ch_zz_parts[c]])
                if per_ch_zz_parts[c]
                else np.empty(0, dtype=target_zz_dtype)
                for c in range(channels)
            ]
            zz_arr = np.concatenate(ch_zz_arrays) if ch_zz_arrays else np.empty(0, dtype=target_zz_dtype)
            del ch_zz_arrays, per_ch_zz_parts
            shm_name = None

        per_ch_nrs = [
            np.concatenate(per_ch_nr_parts[c]) if per_ch_nr_parts[c] else np.empty(0, dtype="<u2")
            for c in range(channels)
        ]
        del per_ch_nr_parts

        cb_flags = (
            (all_shifts & 0x0F)
            | ((all_has_cross & 0x01) << 4)
            | ((all_lms_modes & 0x07) << 5)
        ).astype(np.uint8)
        meta_raw = (
            block_lens.astype("<u2").tobytes()
            + stereo_modes.astype(np.uint8).tobytes()
            + all_orders.astype(np.uint8).tobytes()
            + cb_flags.tobytes()
            + all_self_coeffs.astype("<i2").tobytes()
            + all_cross_coeffs.astype("<i2").tobytes()
        )
        warm_elem_bytes = 4 if sample_width <= 3 else 8
        warmup_raw = all_warmups.astype("<i4" if sample_width <= 3 else "<i8").tobytes()

        thread_workers = 1 if budget.max_workers <= 1 else min(budget.max_workers, PARALLEL_STAGE2_MAX_LZMA_STREAMS)
        report(
            f"{mode_label} Stage 2/3: Bounded LZMA2 entropy coding "
            f"(dict <= {cfg['max_dict'] // (1024 * 1024)} MiB, {effective_workers} workers)..."
        )

        def _release_process_pool_after_pilot():
            nonlocal pex
            if pex is not None:
                _shutdown_process_pool(pex, force_kill=False)
                pex = None
            _restore_spawn_blas_env()

        (
            meta_blob,
            warmup_blob,
            chosen_part_size,
            entropy_mode,
            flags_byte,
            winner_label,
            k_blob,
            q_main_blob,
            q_esc_blob,
            rem_blob,
            race_raw,
        ) = _stage2_entropy_and_headers_parallel(
            zz_arr=zz_arr,
            per_ch_nrs=per_ch_nrs,
            meta_raw=meta_raw,
            warmup_raw=warmup_raw,
            warm_elem_bytes=warm_elem_bytes,
            cfg=cfg,
            pex=pex,
            shm_name=shm_name,
            thread_workers=thread_workers,
            core=core,
            parent_cancel_flag=parent_cancel_flag,
            check_cancel=check_cancel,
            on_pilot_done=_release_process_pool_after_pilot,
        )

        # Release zz_arr & shared memory segment BEFORE artwork & Stage 3 decode verification
        del zz_arr
        if shm_blk is not None:
            try:
                shm_blk.close()
            finally:
                try:
                    shm_blk.unlink()
                except FileNotFoundError:
                    pass
                shm_blk = None
    except BaseException:
        if pex is not None:
            _shutdown_process_pool(pex, force_kill=True)
            pex = None
        _restore_spawn_blas_env()
        if shm_blk is not None:
            try:
                shm_blk.close()
            except OSError:
                pass
            try:
                shm_blk.unlink()
            except (FileNotFoundError, OSError):
                pass
            shm_blk = None
        raise

    clean_tags = apply_encoder_provenance_tags(tags, resolved_backend)
    if art_bytes:
        report(f"{mode_label} Stage 2b/3: Lossless artwork packaging...")
        stored_art, art_info = _compress_artwork_bounded(
            core, art_bytes, cfg["art_max_dict"], check_cancel, warn_cb=report
        )
        clean_tags["art_mime"] = core.detect_image_mime(core.decompress_artwork(stored_art))
        clean_tags["art_codec"] = art_info["codec"]
        clean_tags["art_orig_bytes"] = str(art_info["orig_bytes"])
    else:
        stored_art = b""
        art_info = {"codec": "", "orig_bytes": 0, "stored_bytes": 0, "savings_pct": 0.0}
    tag_bytes = json.dumps(clean_tags, ensure_ascii=False).encode("utf-8") if clean_tags else b""

    cross_rad_hdr = cfg["cross_radius"] if channels == 2 else 0
    header = core.MAGIC_V5 + struct.pack(
        core.HDR_V5_FMT,
        channels,
        sample_width,
        sample_rate,
        num_frames,
        len(block_lens),
        chosen_part_size,
        entropy_mode,
        cross_rad_hdr,
        flags_byte,
        0,
        len(tag_bytes),
        len(stored_art),
    )

    with open(out_path, "wb") as f:
        f.write(header)
        f.write(tag_bytes)
        f.write(stored_art)
        for blob in (meta_blob, k_blob, warmup_blob, q_main_blob, q_esc_blob, rem_blob):
            f.write(struct.pack("<I", len(blob)))
            f.write(blob)

    report(f"{mode_label} Stage 3/3: Independent SHA-256 lossless verification...")
    try:
        lossless_ok = _verify_decoded_sha256(core, out_path, orig_hash, check_cancel)
    except BaseException:
        try:
            os.remove(out_path)
        except OSError:
            pass
        raise
    if not lossless_ok:
        try:
            os.remove(out_path)
        except OSError:
            pass
        raise RuntimeError(
            "Lossless verification failed: SHA-256 verification failed (SHA-256 mismatch against source PCM)."
        )

    elapsed = time.perf_counter() - t0
    new_size = os.path.getsize(out_path)
    audio_only_size = new_size - len(tag_bytes) - len(stored_art)
    savings_pcm = (1.0 - audio_only_size / pcm_size) * 100.0 if pcm_size else 0.0
    fixed_ovh = core.HDR_V5_SIZE + 24 + len(meta_blob) + len(warmup_blob)
    race_summary = [(lbl, sz + fixed_ovh) for lbl, sz in race_raw[:4]]
    uniq_bl, cnt_bl = np.unique(block_lens, return_counts=True)

    return {
        "backend": resolved_backend,
        "backend_label": mode_label,
        "profile": short_profile,
        "target_workers": budget.target_workers,
        "max_workers": budget.max_workers,
        "effective_workers": effective_workers,
        "used_process_pool": used_process_pool,
        "clamped": budget.clamped,
        "clamp_reasons": budget.clamp_reasons,
        "worker_budget_reason": budget.reason,
        "affinity_cpus": budget.affinity_cpus,
        "logical_cpus": budget.logical_cpus,
        "logical_cpu_source": budget.logical_cpu_source,
        "logical_cpu_detail": budget.logical_cpu_detail,
        "avail_memory_bytes": budget.avail_memory_bytes,
        "total_memory_bytes": budget.total_memory_bytes,
        "max_dict": cfg["max_dict"],
        "orig_size": orig_size,
        "pcm_size": pcm_size,
        "new_size": new_size,
        "audio_only_size": audio_only_size,
        "art_bytes_len": len(stored_art),
        "art_orig_len": art_info["orig_bytes"],
        "art_codec": art_info["codec"],
        "art_savings_pct": art_info["savings_pct"],
        "savings_pcm": savings_pcm,
        "lossless_ok": lossless_ok,
        "elapsed": elapsed,
        "winner_label": winner_label,
        "race_summary": race_summary,
        "meta_bytes": len(meta_blob) + len(k_blob) + len(warmup_blob),
        "avg_order": float(np.mean(all_orders)),
        "cross_pct": float(np.mean(all_has_cross[1::2]) * 100.0) if channels == 2 else 0.0,
        "lms_pct": float(np.mean(all_lms_modes > 0) * 100.0),
        "casc_pct": float(np.mean(all_lms_modes >= 6) * 100.0),
        "blk_summary": ", ".join(f"{b}x{c}" for b, c in zip(uniq_bl.tolist(), cnt_bl.tolist())),
    }


def encode_audio_to_7zlaf_v5_for_backend(
    backend: str | None,
    core,
    src_path: str,
    out_path: str,
    profile_name: str,
    tags: dict | None = None,
    art_bytes: bytes = b"",
    progress_cb: Callable[[str], None] | None = None,
    cancel_check: Callable[[], None] | None = None,
    *,
    max_workers: int | None = None,
    hwinfo_report: str | None = None,
) -> dict:
    """Dispatch encoding explicitly to V6 modes or ``classic`` without silent fallback."""
    resolved = normalize_encoder_backend(backend)
    if resolved == ENCODER_BACKEND_V6_POTATO:
        return encode_audio_to_7zlaf_v5_low_end(
            core,
            src_path,
            out_path,
            profile_name,
            tags=tags,
            art_bytes=art_bytes,
            progress_cb=progress_cb,
            cancel_check=cancel_check,
            backend=ENCODER_BACKEND_V6_POTATO,
            max_workers=max_workers,
            hwinfo_report=hwinfo_report,
        )
    if is_v6_parallel_backend(resolved):
        return encode_audio_to_7zlaf_v5_low_end_parallel(
            core,
            src_path,
            out_path,
            profile_name,
            tags=tags,
            art_bytes=art_bytes,
            progress_cb=progress_cb,
            cancel_check=cancel_check,
            backend=resolved,
            max_workers=max_workers,
            hwinfo_report=hwinfo_report,
        )
    if resolved == ENCODER_BACKEND_CLASSIC:
        short_prof, _ = resolve_low_end_profile(profile_name)
        classic_profiles = getattr(core, "PROFILES", None) or {}
        resolved_classic_prof = profile_name
        if profile_name not in classic_profiles:
            for cand_name in classic_profiles:
                if cand_name.lower().startswith(short_prof.lower()):
                    resolved_classic_prof = cand_name
                    break
        classic_tags = apply_encoder_provenance_tags(tags, ENCODER_BACKEND_CLASSIC)
        res = core.encode_audio_to_7zlaf_v5(
            src_path,
            out_path,
            resolved_classic_prof,
            tags=classic_tags or None,
            art_bytes=art_bytes,
            progress_cb=progress_cb,
        )
        if isinstance(res, dict):
            res.setdefault("backend", ENCODER_BACKEND_CLASSIC)
            res.setdefault("backend_label", CLASSIC_ENCODER_BACKEND_SPEC.label)
        return res
    raise ValueError(f"Unsupported encoder backend: {resolved!r}")


_FREEZE_SUPPORT_HANDLED = False
_PYI_MP_HELPER_PREFIXES = (
    "from multiprocessing.resource_tracker import main",
    "from multiprocessing.forkserver import main",
    "import sys; from multiprocessing.forkserver import main",
)


def is_multiprocessing_fork_child(argv: list[str] | None = None) -> bool:
    """Return True when ``argv`` belongs to a spawned multiprocessing worker or tracker helper."""
    args = sys.argv if argv is None else argv
    if len(args) < 2:
        return False
    if mp.spawn.is_forking(args):
        return True
    try:
        cmd_idx = args.index("-c")
    except ValueError:
        return False
    if cmd_idx + 1 < len(args):
        return str(args[cmd_idx + 1]).startswith(_PYI_MP_HELPER_PREFIXES)
    return False


def ensure_frozen_multiprocessing_support() -> bool:
    """Idempotently divert frozen PyInstaller spawned workers/resource-trackers before GUI startup.

    GUI entry scripts (such as ``qt_preview.py``) should still call ``multiprocessing.freeze_support()``
    before top-level ``PySide6`` imports so spawned workers avoid loading Qt libraries; this hook also
    safely diverts frozen callers that import ``low_end_encoder`` before reaching ``__main__`` without
    re-entering inside ``spawn_main``.
    """
    global _FREEZE_SUPPORT_HANDLED
    if _FREEZE_SUPPORT_HANDLED or not getattr(sys, "frozen", False):
        return False
    if getattr(mp.spawn, "_inheriting", False) or mp.current_process().name != "MainProcess":
        _FREEZE_SUPPORT_HANDLED = True
        return False
    _FREEZE_SUPPORT_HANDLED = True
    mp.freeze_support()
    return True


_BENCHMARK_EXPORTS = (
    "BENCHMARK_DISCLOSURE",
    "BenchmarkScoreBreakdown",
    "EncoderBenchmarkResult",
    "build_deterministic_reference_pcm",
    "compute_encoder_benchmark_score",
    "format_encoder_benchmark_log",
    "run_encoder_benchmark",
    "write_encoder_benchmark_reports",
)


def __getattr__(name: str):
    if name in _BENCHMARK_EXPORTS:
        import encoder_benchmark as _eb

        val = getattr(_eb, name)
        globals()[name] = val
        return val
    raise AttributeError(f"module {__name__!r} has no attribute {name!r}")


if getattr(sys, "frozen", False) and is_multiprocessing_fork_child():
    ensure_frozen_multiprocessing_support()
