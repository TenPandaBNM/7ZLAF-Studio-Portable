"""Python ctypes bridge to the native C11/C++23 lib7zlaf (7zlaf_core) engine.

Provides zero-GIL multi-threaded .7ZLAF v5/V6 encoding, v1..v5 decoding, V6 worker budget
resolution, zero-re-encode v5 metadata editing, and first-party GPL-free multi-format
tagging (.7zlaf, .flac, .mp3, .m4a, .ogg, .opus, .wav) replacing Mutagen.
"""

from __future__ import annotations

import ctypes
from ctypes import (
    CFUNCTYPE,
    POINTER,
    Structure,
    byref,
    c_char,
    c_char_p,
    c_double,
    c_float,
    c_int,
    c_int16,
    c_int32,
    c_int64,
    c_size_t,
    c_uint8,
    c_uint16,
    c_uint32,
    c_uint64,
    c_void_p,
)
import json
import os
from pathlib import Path
import sys
from typing import Any, Callable, Mapping


ZLAF_OK = 0
ZLAF_ERR_INVALID_ARG = -1
ZLAF_ERR_CORRUPT = -2
ZLAF_ERR_IO = -3
ZLAF_ERR_UNSUPPORTED = -4
ZLAF_ERR_VERIFY_FAILED = -5
ZLAF_ERR_FILE_EXISTS = -6
ZLAF_ERR_OOM = -10
ZLAF_ERR_CANCELLED = -99

PROGRESS_CB_TYPE = CFUNCTYPE(None, c_char_p, c_void_p)


class ZlafWorkerBudgetC(Structure):
    _fields_ = [
        ("backend_id", c_char * 32),
        ("mode_label", c_char * 64),
        ("logical_cpus", c_int32),
        ("affinity_cpus", c_int32),
        ("avail_memory_bytes", c_uint64),
        ("total_memory_bytes", c_uint64),
        ("target_workers", c_int32),
        ("cpu_cap", c_int32),
        ("memory_cap", c_int32),
        ("effective_workers", c_int32),
        ("clamped", c_int32),
        ("logical_source", c_char * 16),
        ("clamp_reason", c_char * 96),
    ]


class ZlafProbeInfoC(Structure):
    _fields_ = [
        ("version", c_int32),
        ("channels", c_uint16),
        ("sample_width", c_uint16),
        ("sample_rate", c_uint32),
        ("num_frames", c_uint64),
        ("duration_sec", c_double),
        ("num_blocks", c_uint32),
        ("part_size", c_uint16),
        ("entropy_mode", c_uint8),
        ("cross_radius", c_uint8),
        ("flags_byte", c_uint8),
        ("encoder_generation", c_char * 16),
        ("encoder_backend", c_char * 32),
        ("encoder_mode", c_char * 64),
        ("tags_json", c_void_p),
        ("tags_json_len", c_size_t),
        ("artwork_data", POINTER(c_uint8)),
        ("artwork_len", c_size_t),
        ("artwork_mime", c_char * 32),
        ("mode_label", c_char * 160),
        ("artwork_source", c_char * 64),
    ]


class ZlafDecodedAudioC(Structure):
    _fields_ = [
        ("info", ZlafProbeInfoC),
        ("pcm_data", POINTER(c_uint8)),
        ("pcm_len", c_size_t),
        ("pcm_sha256", c_char * 65),
    ]


class ZlafEncodeOptionsC(Structure):
    _fields_ = [
        ("backend", c_char_p),
        ("classic_profile", c_char_p),
        ("max_workers_override", c_int32),
        ("hwi_logical_cpus", c_int32),
        ("tags_json", c_char_p),
        ("artwork_data", POINTER(c_uint8)),
        ("artwork_len", c_size_t),
        ("cancel_flag", POINTER(c_int)),
        ("progress_cb", PROGRESS_CB_TYPE),
        ("progress_user_data", c_void_p),
        ("event_cb", c_void_p),
        ("event_user_data", c_void_p),
        ("art_file", c_char_p),
        ("source_path", c_char_p),
        ("cd_track_number", c_int32),
    ]


if ctypes.sizeof(c_void_p) == 8 and ctypes.sizeof(ZlafEncodeOptionsC) != 112:
    raise AssertionError(
        f"ZlafEncodeOptionsC ABI size drift: expected 112 bytes on 64-bit, got {ctypes.sizeof(ZlafEncodeOptionsC)}"
    )


class ZlafEncodeStatsC(Structure):
    _fields_ = [
        ("backend_id", c_char * 32),
        ("backend_label", c_char * 64),
        ("effective_profile", c_char * 16),
        ("winner_entropy", c_char * 48),
        ("budget", ZlafWorkerBudgetC),
        ("pcm_bytes", c_uint64),
        ("output_bytes", c_uint64),
        ("audio_only_bytes", c_uint64),
        ("artwork_orig_bytes", c_uint64),
        ("artwork_stored_bytes", c_uint64),
        ("artwork_codec", c_char * 24),
        ("savings_pct", c_double),
        ("avg_lpc_order", c_double),
        ("cross_channel_pct", c_double),
        ("lms_pct", c_double),
        ("elapsed_sec", c_double),
        ("lossless_verified", c_int32),
        ("pcm_sha256", c_char * 65),
    ]


class ZlafMediaTagsC(Structure):
    _fields_ = [
        ("title", c_char * 512),
        ("artist", c_char * 512),
        ("album", c_char * 512),
        ("year", c_char * 32),
        ("genre", c_char * 128),
        ("track_number", c_char * 32),
        ("duration_sec", c_double),
        ("sample_rate", c_uint32),
        ("channels", c_uint16),
        ("bits_per_sample", c_uint16),
        ("artwork_mime", c_char * 32),
        ("artwork_source", c_char * 48),
        ("artwork_data", POINTER(c_uint8)),
        ("artwork_len", c_size_t),
    ]


class ZlafAudioDeviceInfoC(Structure):
    _fields_ = [
        ("index", c_int32),
        ("hw_id", c_char * 256),
        ("name", c_char * 256),
        ("host_api", c_char * 64),
        ("default_sample_rate", c_uint32),
        ("max_output_channels", c_uint16),
        ("is_default_output", c_int32),
        ("is_wasapi", c_int32),
        ("supports_exclusive_bitperfect", c_int32),
    ]


class ZlafAudioStreamConfigC(Structure):
    _fields_ = [
        ("device_hw_id", c_char_p),
        ("sample_rate", c_uint32),
        ("channels", c_uint16),
        ("sample_width", c_uint16),
        ("exclusive_bitperfect", c_int32),
        ("buffer_ms", c_uint32),
    ]


class ZlafAudioStreamStateC(Structure):
    _fields_ = [
        ("active_device_hw_id", c_char * 256),
        ("active_device_name", c_char * 256),
        ("backend_label", c_char * 96),
        ("stream_sample_rate", c_uint32),
        ("stream_channels", c_uint16),
        ("stream_container_bytes", c_uint16),
        ("stream_valid_bits", c_uint16),
        ("active_exclusive", c_int32),
        ("active_bitperfect", c_int32),
        ("paused", c_int32),
        ("frames_rendered", c_uint64),
        ("underrun_count", c_uint64),
        ("last_error", c_char * 256),
    ]


class ZlafCdTrackC(Structure):
    _fields_ = [
        ("track_number", c_int32),
        ("start_lba", c_int32),
        ("end_lba", c_int32),
        ("sectors", c_int32),
        ("is_data", c_int32),
        ("duration_sec", c_double),
    ]


class ZlafCdTocC(Structure):
    _fields_ = [
        ("device", c_char * 128),
        ("first_track", c_int32),
        ("last_track", c_int32),
        ("track_count", c_int32),
        ("audio_track_count", c_int32),
        ("audio_leadout_lba", c_int32),
        ("raw_leadout_lba", c_int32),
        ("musicbrainz_disc_id", c_char * 40),
        ("cddb_disc_id", c_char * 16),
        ("ctdb_toc", c_char * 1024),
        ("tracks", ZlafCdTrackC * 99),
    ]


class ZlafCdC2ProbeC(Structure):
    _fields_ = [
        ("supported", c_int32),
        ("byte1", c_uint8),
        ("byte9", c_uint8),
        ("sector_stride", c_uint16),
        ("c2_offset", c_uint16),
        ("mode_label", c_char * 48),
        ("detail", c_char * 256),
    ]


class ZlafBenchmarkResultC(Structure):
    _fields_ = [
        ("passed", c_int32),
        ("score", c_double),
        ("score_unrounded", c_double),
        ("speed_subscore", c_double),
        ("compression_subscore", c_double),
        ("throughput_mib_s", c_double),
        ("realtime_factor", c_double),
        ("compression_ratio", c_double),
        ("space_savings_pct", c_double),
        ("elapsed_sec", c_double),
        ("audio_duration_sec", c_double),
        ("sample_rate", c_uint32),
        ("channels", c_uint16),
        ("sample_width", c_uint16),
        ("num_frames", c_uint64),
        ("pcm_bytes", c_uint64),
        ("input_bytes", c_uint64),
        ("output_bytes", c_uint64),
        ("lossless_verified", c_int32),
        ("pcm_sha256", c_char * 65),
        ("decoded_pcm_sha256", c_char * 65),
        ("backend_id", c_char * 32),
        ("backend_label", c_char * 64),
        ("effective_profile", c_char * 16),
        ("budget", ZlafWorkerBudgetC),
        ("input_source_label", c_char * 256),
        ("disclosure", c_char * 512),
        ("raw_log", c_char * 4096),
        ("error_message", c_char * 256),
    ]


class NativeZlafError(RuntimeError):
    def __init__(self, status: int, message: str):
        super().__init__(message)
        self.status = status


class NativeZlafCancelled(NativeZlafError):
    pass


_LIB_CACHE: ctypes.CDLL | None = None


def find_native_core_library() -> Path | None:
    override = os.environ.get("Z7_NATIVE_CORE_LIB", "").strip()
    if override:
        cand = Path(override)
        return cand if cand.is_file() else None

    lib_name = "7zlaf_core.dll" if sys.platform == "win32" else (
        "lib7zlaf_core.dylib" if sys.platform == "darwin" else "lib7zlaf_core.so"
    )
    here = Path(__file__).resolve().parent
    repo_root = here.parent.parent
    candidates = [
        repo_root / "build" / lib_name,
        repo_root / "build" / "Release" / lib_name,
        here / lib_name,
        here / "libs" / lib_name,
    ]
    meipass = getattr(sys, "_MEIPASS", None)
    if isinstance(meipass, str) and meipass:
        candidates.extend([Path(meipass) / lib_name, Path(meipass) / "libs" / lib_name])
    for cand in candidates:
        if cand.is_file():
            return cand
    return None


def load_native_core() -> ctypes.CDLL:
    global _LIB_CACHE
    if _LIB_CACHE is not None:
        return _LIB_CACHE

    lib_path = find_native_core_library()
    if lib_path is None:
        raise FileNotFoundError(
            "Native 7zlaf_core shared library not found. Run 'python scripts/build.py' first."
        )
    lib = ctypes.CDLL(str(lib_path))

    lib.zlaf_version_string.argtypes = []
    lib.zlaf_version_string.restype = c_char_p

    lib.zlaf_status_message.argtypes = [c_int]
    lib.zlaf_status_message.restype = c_char_p

    lib.zlaf_free_buffer.argtypes = [c_void_p]
    lib.zlaf_free_buffer.restype = None

    lib.zlaf_free_probe_info.argtypes = [POINTER(ZlafProbeInfoC)]
    lib.zlaf_free_probe_info.restype = None

    lib.zlaf_free_decoded_audio.argtypes = [POINTER(ZlafDecodedAudioC)]
    lib.zlaf_free_decoded_audio.restype = None

    lib.zlaf_free_media_tags.argtypes = [POINTER(ZlafMediaTagsC)]
    lib.zlaf_free_media_tags.restype = None

    lib.zlaf_resolve_worker_budget.argtypes = [
        c_char_p, c_int32, c_int32, c_uint64, c_uint64, c_int32, POINTER(ZlafWorkerBudgetC)
    ]
    lib.zlaf_resolve_worker_budget.restype = c_int

    lib.zlaf_probe_buffer.argtypes = [POINTER(c_uint8), c_size_t, c_int, POINTER(ZlafProbeInfoC)]
    lib.zlaf_probe_buffer.restype = c_int

    lib.zlaf_probe_file.argtypes = [c_char_p, c_int, POINTER(ZlafProbeInfoC)]
    lib.zlaf_probe_file.restype = c_int

    lib.zlaf_decode_to_pcm_buffer.argtypes = [
        POINTER(c_uint8), c_size_t, c_int32, POINTER(c_int), POINTER(ZlafDecodedAudioC)
    ]
    lib.zlaf_decode_to_pcm_buffer.restype = c_int

    lib.zlaf_decode_file_to_pcm.argtypes = [
        c_char_p, c_int32, POINTER(c_int), POINTER(ZlafDecodedAudioC)
    ]
    lib.zlaf_decode_file_to_pcm.restype = c_int

    lib.zlaf_encode_pcm_to_v5_buffer.argtypes = [
        POINTER(c_uint8), c_size_t, c_uint16, c_uint16, c_uint32,
        POINTER(ZlafEncodeOptionsC), POINTER(c_void_p), POINTER(c_size_t), POINTER(ZlafEncodeStatsC)
    ]
    lib.zlaf_encode_pcm_to_v5_buffer.restype = c_int

    lib.zlaf_encode_wav_to_v5_file.argtypes = [
        c_char_p, c_char_p, c_int, POINTER(ZlafEncodeOptionsC), POINTER(ZlafEncodeStatsC)
    ]
    lib.zlaf_encode_wav_to_v5_file.restype = c_int

    lib.zlaf_update_v5_metadata_file.argtypes = [
        c_char_p, c_char_p, c_int, c_char_p, POINTER(c_uint8), c_size_t, c_int
    ]
    lib.zlaf_update_v5_metadata_file.restype = c_int

    lib.zlaf_read_media_tags.argtypes = [c_char_p, POINTER(ZlafMediaTagsC)]
    lib.zlaf_read_media_tags.restype = c_int

    lib.zlaf_write_media_tags.argtypes = [c_char_p, POINTER(ZlafMediaTagsC), c_int, c_int, c_int]
    lib.zlaf_write_media_tags.restype = c_int

    # Backward-compatible _7zlaf_fast symbols
    lib.fast_decode_leb128.argtypes = [POINTER(c_uint8), c_size_t, POINTER(c_uint64), c_size_t]
    lib.fast_decode_leb128.restype = c_int

    lib.fast_decode_v5_all.argtypes = [
        c_int32, c_int32, c_int32, c_int32, c_int32,
        POINTER(c_uint16), POINTER(c_uint8), POINTER(c_uint8), POINTER(c_uint8),
        POINTER(c_uint8), POINTER(c_uint8), POINTER(c_int16), POINTER(c_int16),
        POINTER(c_int64), POINTER(c_int64), POINTER(c_int), POINTER(c_uint8),
    ]
    lib.fast_decode_v5_all.restype = c_int

    # Phase 2: Native FFT Spectrum, Lock-Free Ring Buffer, WASAPI/ALSA Audio, Optical CD
    lib.zlaf_compute_spectrum_db.argtypes = [
        POINTER(c_float), c_size_t, c_uint32, c_uint32, c_double, POINTER(c_double)
    ]
    lib.zlaf_compute_spectrum_db.restype = c_int

    lib.zlaf_compute_spectrum_levels.argtypes = [
        POINTER(c_float), c_size_t, c_uint32, c_uint32, c_double, POINTER(c_int32)
    ]
    lib.zlaf_compute_spectrum_levels.restype = c_int

    lib.zlaf_stage_bitperfect_pcm.argtypes = [
        POINTER(c_uint8), c_size_t, c_uint16, c_uint16,
        c_uint16, c_uint16, c_uint16,
        POINTER(c_uint8), c_size_t, POINTER(c_size_t),
    ]
    lib.zlaf_stage_bitperfect_pcm.restype = c_int

    lib.zlaf_list_audio_output_devices.argtypes = [
        POINTER(POINTER(ZlafAudioDeviceInfoC)), POINTER(c_size_t)
    ]
    lib.zlaf_list_audio_output_devices.restype = c_int

    lib.zlaf_free_audio_devices.argtypes = [POINTER(ZlafAudioDeviceInfoC)]
    lib.zlaf_free_audio_devices.restype = None

    lib.zlaf_check_bitperfect_format.argtypes = [
        c_char_p, c_uint32, c_uint16, c_uint16,
        POINTER(c_uint16), POINTER(c_uint16), c_char_p, c_size_t,
    ]
    lib.zlaf_check_bitperfect_format.restype = c_int

    lib.zlaf_audio_stream_open.argtypes = [
        POINTER(ZlafAudioStreamConfigC), POINTER(c_void_p),
        POINTER(ZlafAudioStreamStateC), c_char_p, c_size_t,
    ]
    lib.zlaf_audio_stream_open.restype = c_int

    lib.zlaf_audio_stream_write_pcm.argtypes = [
        c_void_p, POINTER(c_uint8), c_size_t, POINTER(c_size_t)
    ]
    lib.zlaf_audio_stream_write_pcm.restype = c_int

    lib.zlaf_audio_stream_available_write.argtypes = [c_void_p]
    lib.zlaf_audio_stream_available_write.restype = c_size_t

    lib.zlaf_audio_stream_set_paused.argtypes = [c_void_p, c_int]
    lib.zlaf_audio_stream_set_paused.restype = c_int

    lib.zlaf_audio_stream_set_volume.argtypes = [c_void_p, c_float]
    lib.zlaf_audio_stream_set_volume.restype = c_int

    lib.zlaf_audio_stream_flush.argtypes = [c_void_p]
    lib.zlaf_audio_stream_flush.restype = c_int

    lib.zlaf_audio_stream_get_state.argtypes = [c_void_p, POINTER(ZlafAudioStreamStateC)]
    lib.zlaf_audio_stream_get_state.restype = c_int

    lib.zlaf_audio_stream_close.argtypes = [c_void_p]
    lib.zlaf_audio_stream_close.restype = None

    lib.zlaf_cd_list_drives.argtypes = [c_void_p, c_size_t, POINTER(c_size_t)]
    lib.zlaf_cd_list_drives.restype = c_int

    lib.zlaf_cd_compute_musicbrainz_discid.argtypes = [
        c_int32, c_int32, c_int32, POINTER(c_int32), c_char_p
    ]
    lib.zlaf_cd_compute_musicbrainz_discid.restype = c_int

    lib.zlaf_cd_build_toc_ids.argtypes = [POINTER(ZlafCdTocC)]
    lib.zlaf_cd_build_toc_ids.restype = c_int

    lib.zlaf_cd_read_toc.argtypes = [c_char_p, POINTER(ZlafCdTocC), c_char_p, c_size_t]
    lib.zlaf_cd_read_toc.restype = c_int

    lib.zlaf_cd_probe_c2.argtypes = [c_char_p, c_int32, POINTER(ZlafCdC2ProbeC)]
    lib.zlaf_cd_probe_c2.restype = c_int

    lib.zlaf_cd_assemble_sector_c2.argtypes = [
        POINTER(c_uint8), POINTER(c_uint8), c_size_t,
        POINTER(c_uint8), POINTER(c_int32), POINTER(c_int32),
    ]
    lib.zlaf_cd_assemble_sector_c2.restype = c_int

    lib.zlaf_cd_consensus_sector.argtypes = [POINTER(c_uint8), c_size_t, POINTER(c_uint8)]
    lib.zlaf_cd_consensus_sector.restype = c_int

    # Phase 3: Hardware Inventory, Universal Audio Decoder, Scored V6 Benchmark
    lib.zlaf_detect_hwi_logical_cpus.argtypes = []
    lib.zlaf_detect_hwi_logical_cpus.restype = c_int32

    lib.zlaf_collect_system_info.argtypes = [c_char_p, c_size_t]
    lib.zlaf_collect_system_info.restype = c_int

    lib.zlaf_decode_any_audio_file.argtypes = [
        c_char_p, c_int32, POINTER(c_int), POINTER(ZlafDecodedAudioC), c_char_p, c_size_t
    ]
    lib.zlaf_decode_any_audio_file.restype = c_int

    lib.zlaf_convert_any_audio_to_v5_file.argtypes = [
        c_char_p, c_char_p, c_int, POINTER(ZlafEncodeOptionsC), POINTER(ZlafEncodeStatsC), c_char_p, c_size_t
    ]
    lib.zlaf_convert_any_audio_to_v5_file.restype = c_int

    lib.zlaf_compute_benchmark_score.argtypes = [
        c_uint64, c_uint64, c_uint64, c_double, c_int,
        POINTER(c_double), POINTER(c_double), POINTER(c_double),
        POINTER(c_double), POINTER(c_double), POINTER(c_double),
    ]
    lib.zlaf_compute_benchmark_score.restype = c_int

    lib.zlaf_run_encoder_benchmark.argtypes = [
        c_char_p, c_char_p, c_char_p, c_double,
        POINTER(c_int), PROGRESS_CB_TYPE, c_void_p, POINTER(ZlafBenchmarkResultC),
    ]
    lib.zlaf_run_encoder_benchmark.restype = c_int

    _LIB_CACHE = lib
    return lib


def _raise_for_status(lib: ctypes.CDLL, rc: int) -> None:
    if rc == ZLAF_OK:
        return
    raw_msg = lib.zlaf_status_message(rc)
    msg = raw_msg.decode("utf-8", errors="replace") if raw_msg else f"status {rc}"
    if rc == ZLAF_ERR_CANCELLED:
        raise NativeZlafCancelled(rc, msg)
    if rc == ZLAF_ERR_FILE_EXISTS:
        raise FileExistsError(msg)
    raise NativeZlafError(rc, f"{msg} (code {rc})")


def native_version() -> str:
    lib = load_native_core()
    raw = lib.zlaf_version_string()
    return raw.decode("utf-8", errors="replace") if raw else ""


def _budget_to_dict(b: ZlafWorkerBudgetC) -> dict[str, Any]:
    reasons = b.clamp_reason.decode("utf-8", errors="replace")
    return {
        "backend_id": b.backend_id.decode("utf-8", errors="replace"),
        "mode_label": b.mode_label.decode("utf-8", errors="replace"),
        "logical_cpus": int(b.logical_cpus),
        "affinity_cpus": int(b.affinity_cpus),
        "avail_memory_bytes": int(b.avail_memory_bytes),
        "total_memory_bytes": int(b.total_memory_bytes),
        "target_workers": int(b.target_workers),
        "cpu_cap": int(b.cpu_cap),
        "memory_cap": int(b.memory_cap),
        "effective_workers": int(b.effective_workers),
        "clamped": bool(b.clamped),
        "logical_source": b.logical_source.decode("utf-8", errors="replace"),
        "clamp_reasons": tuple(r for r in reasons.split(",") if r),
    }


def resolve_native_worker_budget(
    backend: str = "v6_standard",
    *,
    hwi_logical_cpus: int = 0,
    affinity_cpus: int = 0,
    avail_memory_bytes: int = 0,
    total_memory_bytes: int = 0,
    max_workers_override: int = 0,
) -> dict[str, Any]:
    lib = load_native_core()
    b = ZlafWorkerBudgetC()
    rc = lib.zlaf_resolve_worker_budget(
        backend.encode("utf-8"),
        int(hwi_logical_cpus),
        int(affinity_cpus),
        int(avail_memory_bytes),
        int(total_memory_bytes),
        int(max_workers_override),
        byref(b),
    )
    _raise_for_status(lib, rc)
    return _budget_to_dict(b)


def _probe_struct_to_dict(info: ZlafProbeInfoC) -> dict[str, Any]:
    tags: dict[str, Any] = {}
    if info.tags_json and info.tags_json_len > 0:
        raw_json = ctypes.string_at(info.tags_json, info.tags_json_len).decode("utf-8", errors="replace")
        try:
            loaded = json.loads(raw_json)
            if isinstance(loaded, dict):
                tags = loaded
        except ValueError:
            tags = {}
    art = (
        ctypes.string_at(info.artwork_data, info.artwork_len)
        if (bool(info.artwork_data) and info.artwork_len > 0)
        else b""
    )
    return {
        "version": int(info.version),
        "channels": int(info.channels),
        "sample_width": int(info.sample_width),
        "sample_rate": int(info.sample_rate),
        "num_frames": int(info.num_frames),
        "duration": float(info.duration_sec),
        "num_blocks": int(info.num_blocks),
        "part_size": int(info.part_size),
        "entropy_mode": int(info.entropy_mode),
        "cross_radius": int(info.cross_radius),
        "flags_byte": int(info.flags_byte),
        "encoder_generation": info.encoder_generation.decode("utf-8", errors="replace") or None,
        "encoder_backend": info.encoder_backend.decode("utf-8", errors="replace") or None,
        "encoder_mode": info.encoder_mode.decode("utf-8", errors="replace") or None,
        "tags": tags,
        "art_bytes": art,
        "art_mime": info.artwork_mime.decode("utf-8", errors="replace"),
    }


def native_decode_7zlaf(
    source: str | Path | bytes,
    *,
    n_threads: int = 0,
    cancel_flag: c_int | None = None,
) -> tuple[dict[str, Any], bytes]:
    lib = load_native_core()
    dec = ZlafDecodedAudioC()
    c_cancel = byref(cancel_flag) if cancel_flag is not None else None
    try:
        if isinstance(source, (bytes, bytearray)):
            raw = bytes(source)
            arr = (c_uint8 * len(raw)).from_buffer_copy(raw)
            rc = lib.zlaf_decode_to_pcm_buffer(arr, len(raw), int(n_threads), c_cancel, byref(dec))
        else:
            u8_path = str(Path(source)).encode("utf-8")
            rc = lib.zlaf_decode_file_to_pcm(u8_path, int(n_threads), c_cancel, byref(dec))
        _raise_for_status(lib, rc)
        meta = _probe_struct_to_dict(dec.info)
        meta["pcm_sha256"] = dec.pcm_sha256.decode("ascii", errors="replace")
        pcm = ctypes.string_at(dec.pcm_data, dec.pcm_len) if dec.pcm_len > 0 else b""
        return meta, pcm
    finally:
        lib.zlaf_free_decoded_audio(byref(dec))


def native_encode_wav_to_7zlaf(
    src_wav: str | Path,
    out_7zlaf: str | Path,
    *,
    backend: str = "v6_standard",
    classic_profile: str = "Fast",
    tags: Mapping[str, Any] | None = None,
    artwork_bytes: bytes = b"",
    overwrite: bool = False,
    max_workers_override: int = 0,
    hwi_logical_cpus: int = 0,
    cancel_flag: c_int | None = None,
    progress_cb: Callable[[str], None] | None = None,
) -> dict[str, Any]:
    lib = load_native_core()
    backend_b = backend.encode("utf-8")
    prof_b = classic_profile.encode("utf-8")
    clean_tags = {str(k): str(v) for k, v in (tags or {}).items() if str(k).strip() and str(v).strip()}
    tags_b = json.dumps(clean_tags, ensure_ascii=False).encode("utf-8") if clean_tags else None
    art_arr = (c_uint8 * len(artwork_bytes)).from_buffer_copy(artwork_bytes) if artwork_bytes else None

    @PROGRESS_CB_TYPE
    def _c_prog(msg_p, _user):
        if progress_cb is not None and msg_p:
            progress_cb(msg_p.decode("utf-8", errors="replace"))

    opts = ZlafEncodeOptionsC()
    opts.backend = backend_b
    opts.classic_profile = prof_b
    opts.max_workers_override = int(max_workers_override)
    opts.hwi_logical_cpus = int(hwi_logical_cpus)
    opts.tags_json = tags_b
    opts.artwork_data = art_arr
    opts.artwork_len = len(artwork_bytes)
    opts.cancel_flag = ctypes.pointer(cancel_flag) if cancel_flag is not None else None
    opts.progress_cb = _c_prog if progress_cb is not None else PROGRESS_CB_TYPE()
    opts.progress_user_data = None

    stats = ZlafEncodeStatsC()
    rc = lib.zlaf_encode_wav_to_v5_file(
        str(Path(src_wav)).encode("utf-8"),
        str(Path(out_7zlaf)).encode("utf-8"),
        1 if overwrite else 0,
        byref(opts),
        byref(stats),
    )
    _raise_for_status(lib, rc)
    budget_d = _budget_to_dict(stats.budget)
    return {
        "backend": stats.backend_id.decode("utf-8", errors="replace"),
        "backend_label": stats.backend_label.decode("utf-8", errors="replace"),
        "profile": stats.effective_profile.decode("utf-8", errors="replace"),
        "winner_label": stats.winner_entropy.decode("utf-8", errors="replace"),
        "effective_workers": budget_d["effective_workers"],
        "target_workers": budget_d["target_workers"],
        "clamped": budget_d["clamped"],
        "clamp_reasons": budget_d["clamp_reasons"],
        "pcm_bytes": int(stats.pcm_bytes),
        "new_size": int(stats.output_bytes),
        "audio_only_size": int(stats.audio_only_bytes),
        "art_orig_len": int(stats.artwork_orig_bytes),
        "art_bytes_len": int(stats.artwork_stored_bytes),
        "art_codec": stats.artwork_codec.decode("utf-8", errors="replace"),
        "savings_pcm": float(stats.savings_pct),
        "avg_order": float(stats.avg_lpc_order),
        "cross_pct": float(stats.cross_channel_pct),
        "lms_pct": float(stats.lms_pct),
        "elapsed": float(stats.elapsed_sec),
        "lossless_ok": bool(stats.lossless_verified),
        "pcm_sha256": stats.pcm_sha256.decode("ascii", errors="replace"),
    }


def native_read_media_tags(filepath: str | Path) -> dict[str, Any]:
    lib = load_native_core()
    t = ZlafMediaTagsC()
    try:
        rc = lib.zlaf_read_media_tags(str(Path(filepath)).encode("utf-8"), byref(t))
        _raise_for_status(lib, rc)
        art = ctypes.string_at(t.artwork_data, t.artwork_len) if (bool(t.artwork_data) and t.artwork_len > 0) else b""
        return {
            "tags": {
                "title": t.title.decode("utf-8", errors="replace"),
                "artist": t.artist.decode("utf-8", errors="replace"),
                "album": t.album.decode("utf-8", errors="replace"),
                "year": t.year.decode("utf-8", errors="replace"),
                "genre": t.genre.decode("utf-8", errors="replace"),
                "tracknumber": t.track_number.decode("utf-8", errors="replace"),
            },
            "duration": float(t.duration_sec),
            "sample_rate": int(t.sample_rate),
            "channels": int(t.channels),
            "bits_per_sample": int(t.bits_per_sample),
            "artwork": art,
            "artwork_mime": t.artwork_mime.decode("utf-8", errors="replace"),
            "artwork_source": t.artwork_source.decode("utf-8", errors="replace"),
        }
    finally:
        lib.zlaf_free_media_tags(byref(t))


def native_write_media_tags(
    filepath: str | Path,
    *,
    tags: Mapping[str, Any] | None = None,
    artwork_bytes: bytes | None = None,
    remove_artwork: bool = False,
) -> None:
    lib = load_native_core()
    t = ZlafMediaTagsC()
    apply_text = tags is not None
    if tags is not None:
        t.title = str(tags.get("title") or "").encode("utf-8")[:511]
        t.artist = str(tags.get("artist") or "").encode("utf-8")[:511]
        t.album = str(tags.get("album") or "").encode("utf-8")[:511]
        t.year = str(tags.get("year") or tags.get("date") or "").encode("utf-8")[:31]
        t.genre = str(tags.get("genre") or "").encode("utf-8")[:127]
        t.track_number = str(tags.get("tracknumber") or tags.get("track") or "").encode("utf-8")[:31]

    apply_art = artwork_bytes is not None and len(artwork_bytes) > 0
    art_arr = (c_uint8 * len(artwork_bytes)).from_buffer_copy(artwork_bytes) if apply_art else None
    if art_arr is not None:
        t.artwork_data = art_arr
        t.artwork_len = len(artwork_bytes)

    rc = lib.zlaf_write_media_tags(
        str(Path(filepath)).encode("utf-8"),
        byref(t),
        1 if apply_text else 0,
        1 if apply_art else 0,
        1 if remove_artwork else 0,
    )
    _raise_for_status(lib, rc)


# ---------------------------------------------------------------------------
# Phase 2 Python Wrappers: FFT Spectrum, Bit-Perfect Audio, Optical CD
# ---------------------------------------------------------------------------


def native_spectrum_db_list(
    flat_float32_bytes: bytes | memoryview,
    frames: int,
    channels: int,
    sample_rate: int,
    floor_db: float = -72.0,
) -> list[float]:
    lib = load_native_core()
    out = (c_double * 15)()
    if frames < 32 or channels <= 0 or sample_rate < 40:
        return [float(floor_db)] * 15
    raw = bytes(flat_float32_bytes)
    n_floats = frames * channels
    buf = (c_float * n_floats).from_buffer_copy(raw[: n_floats * 4])
    rc = lib.zlaf_compute_spectrum_db(
        buf, int(frames), int(channels), int(sample_rate), float(floor_db), out
    )
    _raise_for_status(lib, rc)
    return [float(out[i]) for i in range(15)]


def native_stage_bitperfect_pcm(
    in_pcm: bytes,
    in_frames: int,
    in_channels: int,
    in_sample_width: int,
    out_channels: int,
    out_container_bytes: int,
    out_valid_bits: int,
) -> bytes:
    lib = load_native_core()
    cap = int(in_frames) * int(out_channels) * int(out_container_bytes)
    src = (c_uint8 * len(in_pcm)).from_buffer_copy(in_pcm) if in_pcm else None
    dst = (c_uint8 * max(1, cap))()
    written = c_size_t(0)
    rc = lib.zlaf_stage_bitperfect_pcm(
        src,
        int(in_frames),
        int(in_channels),
        int(in_sample_width),
        int(out_channels),
        int(out_container_bytes),
        int(out_valid_bits),
        dst,
        cap,
        byref(written),
    )
    _raise_for_status(lib, rc)
    return ctypes.string_at(dst, written.value)


def native_list_audio_output_devices() -> list[dict[str, Any]]:
    lib = load_native_core()
    ptr = POINTER(ZlafAudioDeviceInfoC)()
    count = c_size_t(0)
    rc = lib.zlaf_list_audio_output_devices(byref(ptr), byref(count))
    _raise_for_status(lib, rc)
    try:
        out: list[dict[str, Any]] = []
        for i in range(count.value):
            d = ptr[i]
            out.append({
                "index": int(d.index),
                "hw_id": d.hw_id.decode("utf-8", errors="replace"),
                "name": d.name.decode("utf-8", errors="replace"),
                "hostapi_name": d.host_api.decode("utf-8", errors="replace"),
                "default_samplerate": int(d.default_sample_rate),
                "max_output_channels": int(d.max_output_channels),
                "is_default": bool(d.is_default_output),
                "is_wasapi": bool(d.is_wasapi),
                "supports_exclusive_bitperfect": bool(d.supports_exclusive_bitperfect),
            })
        return out
    finally:
        if bool(ptr):
            lib.zlaf_free_audio_devices(ptr)


def native_cd_compute_musicbrainz_discid(
    first_track: int,
    last_track: int,
    leadout_lba: int,
    offsets_map: Mapping[int, int],
) -> str:
    lib = load_native_core()
    arr = (c_int32 * 100)(*([-1] * 100))
    for trk, lba in offsets_map.items():
        t_int = int(trk)
        if 1 <= t_int <= 99:
            arr[t_int] = int(lba)
    out = ctypes.create_string_buffer(40)
    rc = lib.zlaf_cd_compute_musicbrainz_discid(
        int(first_track), int(last_track), int(leadout_lba), arr, out
    )
    _raise_for_status(lib, rc)
    return out.value.decode("ascii")


def native_cd_assemble_sector_c2(
    reads_with_c2: list[tuple[bytes, bytes]],
) -> tuple[bytes, int, bool]:
    lib = load_native_core()
    k = len(reads_with_c2)
    if k == 0:
        raise ValueError("reads_with_c2 must not be empty")
    aud_blob = b"".join(a for a, _ in reads_with_c2)
    c2_blob = b"".join(c for _, c in reads_with_c2)
    aud_arr = (c_uint8 * len(aud_blob)).from_buffer_copy(aud_blob)
    c2_arr = (c_uint8 * len(c2_blob)).from_buffer_copy(c2_blob)
    out_sec = (c_uint8 * 2352)()
    unres = c_int32(0)
    stitched = c_int32(0)
    rc = lib.zlaf_cd_assemble_sector_c2(
        aud_arr, c2_arr, k, out_sec, byref(unres), byref(stitched)
    )
    _raise_for_status(lib, rc)
    return ctypes.string_at(out_sec, 2352), int(unres.value), bool(stitched.value)


def native_cd_list_drives() -> list[str]:
    lib = load_native_core()
    Row = c_char * 64
    buf = (Row * 26)()
    cnt = c_size_t(0)
    rc = lib.zlaf_cd_list_drives(ctypes.cast(buf, c_void_p), 26, byref(cnt))
    _raise_for_status(lib, rc)
    return [bytes(buf[i]).split(b"\x00", 1)[0].decode("utf-8", errors="replace") for i in range(min(26, cnt.value))]


# ---------------------------------------------------------------------------
# Phase 3 Python Wrappers: Hardware Inventory, Universal Decode, Benchmark
# ---------------------------------------------------------------------------


def native_collect_system_info() -> str:
    lib = load_native_core()
    buf = ctypes.create_string_buffer(8192)
    rc = lib.zlaf_collect_system_info(buf, len(buf))
    _raise_for_status(lib, rc)
    return buf.value.decode("utf-8", errors="replace")


def native_decode_any_audio_file(filepath: str | Path) -> tuple[dict[str, Any], bytes]:
    lib = load_native_core()
    dec = ZlafDecodedAudioC()
    err = ctypes.create_string_buffer(256)
    try:
        rc = lib.zlaf_decode_any_audio_file(
            str(Path(filepath)).encode("utf-8"), 0, None, byref(dec), err, len(err)
        )
        if rc != ZLAF_OK:
            detail = err.value.decode("utf-8", errors="replace")
            raise NativeZlafError(rc, detail or f"decode failed ({rc})")
        meta = _probe_struct_to_dict(dec.info)
        meta["pcm_sha256"] = dec.pcm_sha256.decode("ascii", errors="replace")
        pcm = ctypes.string_at(dec.pcm_data, dec.pcm_len) if dec.pcm_len > 0 else b""
        return meta, pcm
    finally:
        lib.zlaf_free_decoded_audio(byref(dec))


def native_compute_benchmark_score(
    *,
    input_bytes: int,
    output_bytes: int,
    pcm_bytes: int | None = None,
    elapsed_seconds: float,
    lossless_verified: bool,
) -> dict[str, float | None]:
    lib = load_native_core()
    score = c_double(0.0)
    unrounded = c_double(0.0)
    sp = c_double(0.0)
    cp = c_double(0.0)
    mib_s = c_double(0.0)
    cr = c_double(0.0)
    rc = lib.zlaf_compute_benchmark_score(
        int(input_bytes),
        int(output_bytes),
        int(input_bytes if pcm_bytes is None else pcm_bytes),
        float(elapsed_seconds),
        1 if lossless_verified else 0,
        byref(score),
        byref(unrounded),
        byref(sp),
        byref(cp),
        byref(mib_s),
        byref(cr),
    )
    _raise_for_status(lib, rc)
    if not lossless_verified:
        return {
            "score": None,
            "score_unrounded": None,
            "speed_subscore": None,
            "compression_subscore": None,
            "throughput_mib_s": float(mib_s.value),
            "compression_ratio": float(cr.value),
        }
    return {
        "score": float(score.value),
        "score_unrounded": float(unrounded.value),
        "speed_subscore": float(sp.value),
        "compression_subscore": float(cp.value),
        "throughput_mib_s": float(mib_s.value),
        "compression_ratio": float(cr.value),
    }


def native_run_encoder_benchmark(
    source_path: str | Path | None = None,
    *,
    backend: str = "v6_standard",
    classic_profile: str = "Fast",
    max_excerpt_seconds: float = 30.0,
) -> dict[str, Any]:
    lib = load_native_core()
    res = ZlafBenchmarkResultC()
    src_b = str(Path(source_path)).encode("utf-8") if source_path else None
    rc = lib.zlaf_run_encoder_benchmark(
        src_b,
        backend.encode("utf-8"),
        classic_profile.encode("utf-8"),
        float(max_excerpt_seconds),
        None,
        PROGRESS_CB_TYPE(),
        None,
        byref(res),
    )
    if rc != ZLAF_OK:
        msg = res.error_message.decode("utf-8", errors="replace")
        raise NativeZlafError(rc, msg or f"benchmark failed ({rc})")
    return {
        "passed": bool(res.passed),
        "score": float(res.score),
        "score_unrounded": float(res.score_unrounded),
        "speed_subscore": float(res.speed_subscore),
        "compression_subscore": float(res.compression_subscore),
        "throughput_mib_s": float(res.throughput_mib_s),
        "realtime_factor": float(res.realtime_factor),
        "compression_ratio": float(res.compression_ratio),
        "space_savings_pct": float(res.space_savings_pct),
        "elapsed_seconds": float(res.elapsed_sec),
        "lossless_verified": bool(res.lossless_verified),
        "pcm_sha256": res.pcm_sha256.decode("ascii", errors="replace"),
        "decoded_pcm_sha256": res.decoded_pcm_sha256.decode("ascii", errors="replace"),
        "backend": res.backend_id.decode("utf-8", errors="replace"),
        "backend_label": res.backend_label.decode("utf-8", errors="replace"),
        "budget": _budget_to_dict(res.budget),
        "raw_log": res.raw_log.decode("utf-8", errors="replace"),
        "disclosure": res.disclosure.decode("utf-8", errors="replace"),
    }
