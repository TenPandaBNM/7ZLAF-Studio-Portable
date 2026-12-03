"""Local .7ZLAF V6/Classic encoder benchmark with raw log and deterministic 1-10 scoring.

Evaluates both encoding throughput and lossless compression efficiency on either a bounded
non-silent excerpt of a user-supplied audio file (without modifying the source file) or a
deterministic built-in stereo reference signal, verifies bit-exact PCM reconstruction via
independent SHA-256 round-trip decoding, and produces both structured telemetry and a
human-readable raw benchmark log. No network calls or uploads are ever performed.
"""

from __future__ import annotations

from dataclasses import asdict, dataclass
from datetime import datetime
import hashlib
import json
import math
import os
from pathlib import Path
import platform
import sys
import tempfile
import time
from typing import Callable
import wave

import numpy as np

from low_end_encoder import (
    DEFAULT_ENCODER_BACKEND,
    ENCODER_BACKEND_CLASSIC,
    ENCODER_BACKEND_V6_POTATO,
    V6_DEFAULT_EFFECTIVE_PROFILE,
    backend_supports_profile_selection,
    detect_logical_cpu_threads,
    detect_parallel_worker_budget,
    encode_audio_to_7zlaf_v5_for_backend,
    get_encoder_backend_spec,
    is_v6_parallel_backend,
    normalize_encoder_backend,
    resolve_effective_encoder_profile,
    resolve_low_end_profile,
)

BENCHMARK_VERSION = "0.0.6.0beta7"
SCORE_MIN = 1.0
SCORE_MAX = 10.0
SPEED_WEIGHT = 0.60
COMPRESSION_WEIGHT = 0.40

# Fixed deterministic normalization anchors (independent of other machines in a run):
# - SPEED_REF_MIB_S = 1.25 MiB/s raw PCM (~7.4x real-time on 44.1 kHz / 16-bit stereo CD audio)
# - COMPRESSION_REF_GAIN = 1.38x input/output (~27.5% lossless size reduction)
SPEED_REF_MIB_S = 1.25
SPEED_EXPONENT = 1.10
COMPRESSION_REF_GAIN = 1.38
COMPRESSION_EXPONENT = 5.50

DEFAULT_MAX_EXCERPT_SECONDS = 30.0
SYNTHETIC_FIXTURE_SECONDS = 14.0
SYNTHETIC_SAMPLE_RATE = 44100

BENCHMARK_DISCLOSURE = (
    "NOTE: This 1-10 score uses fixed deterministic normalization (60% encode throughput vs "
    "1.25 MiB/s PCM reference, 40% lossless compression factor vs 1.38x reference, bounded to "
    "[1.00, 10.00]). Results depend on input audio content, sample format, background system load, "
    "and chosen encoder mode/profile; this score is NOT a universal or cross-content calibrated "
    "hardware rating. Source files are never modified and reports are saved locally only (no uploads)."
)


@dataclass(frozen=True)
class BenchmarkScoreBreakdown:
    score: float | None
    score_unrounded: float | None
    speed_subscore_0_to_1: float | None
    compression_subscore_0_to_1: float | None
    composite_0_to_1: float | None
    throughput_mib_s: float
    compression_ratio: float
    compressed_size_ratio: float
    space_savings_pct: float
    speed_weight: float = SPEED_WEIGHT
    compression_weight: float = COMPRESSION_WEIGHT
    speed_ref_mib_s: float = SPEED_REF_MIB_S
    compression_ref_gain: float = COMPRESSION_REF_GAIN


@dataclass(frozen=True)
class EncoderBenchmarkResult:
    passed: bool
    status: str
    score: float | None
    score_unrounded: float | None
    speed_subscore: float | None
    compression_subscore: float | None
    error: str | None
    started_at: str
    finished_at: str
    benchmark_version: str
    input_source_label: str
    source_path: str | None
    source_file_bytes: int | None
    excerpt_start_seconds: float
    audio_duration_seconds: float
    channels: int
    sample_width: int
    sample_rate: int
    num_frames: int
    pcm_bytes: int
    input_bytes: int
    output_bytes: int
    audio_output_bytes: int
    compression_ratio: float
    compressed_size_ratio: float
    space_savings_pct: float
    elapsed_seconds: float
    throughput_mib_s: float
    input_throughput_mib_s: float
    realtime_factor: float
    lossless_verified: bool
    encoder_lossless_flag: bool
    pcm_sha256: str
    decoded_pcm_sha256: str
    backend: str
    backend_label: str
    stored_profile: str
    effective_profile: str
    profile_selection_enabled: bool
    target_workers: int | None
    max_workers: int | None
    effective_workers: int | None
    clamped: bool
    clamp_reasons: tuple[str, ...]
    worker_budget_reason: str
    logical_cpus: int
    logical_cpu_source: str
    logical_cpu_detail: str
    cpu_models: tuple[str, ...]
    affinity_cpus: int | None
    avail_memory_bytes: int | None
    total_memory_bytes: int | None
    os_summary: str
    python_version: str
    disclosure: str
    raw_log: str
    txt_report_path: str | None = None
    json_report_path: str | None = None

    def to_dict(self) -> dict[str, object]:
        data = asdict(self)
        data["clamp_reasons"] = list(self.clamp_reasons)
        data["cpu_models"] = list(self.cpu_models)
        return data

    def to_json(self, *, indent: int = 2) -> str:
        return json.dumps(self.to_dict(), indent=indent, sort_keys=False)


def compute_encoder_benchmark_score(
    *,
    input_bytes: int,
    output_bytes: int,
    pcm_bytes: int | None = None,
    elapsed_seconds: float,
    lossless_verified: bool,
) -> BenchmarkScoreBreakdown:
    """Compute the deterministic bounded 1-10 encoder score from fixed reference curves.

    Never awards a numeric score unless ``lossless_verified`` is True.
    """
    if isinstance(input_bytes, bool) or not isinstance(input_bytes, int) or input_bytes <= 0:
        raise ValueError(f"input_bytes must be a positive integer, got {input_bytes!r}")
    if isinstance(output_bytes, bool) or not isinstance(output_bytes, int) or output_bytes <= 0:
        raise ValueError(f"output_bytes must be a positive integer, got {output_bytes!r}")
    eff_pcm = input_bytes if pcm_bytes is None else pcm_bytes
    if isinstance(eff_pcm, bool) or not isinstance(eff_pcm, int) or eff_pcm <= 0:
        raise ValueError(f"pcm_bytes must be a positive integer, got {pcm_bytes!r}")
    if isinstance(elapsed_seconds, bool) or not isinstance(elapsed_seconds, (int, float)) or not math.isfinite(elapsed_seconds) or elapsed_seconds <= 0.0:
        raise ValueError(f"elapsed_seconds must be a finite positive float, got {elapsed_seconds!r}")

    mib = float(1024 * 1024)
    throughput_mib_s = (eff_pcm / mib) / float(elapsed_seconds)
    compression_ratio = float(input_bytes) / float(output_bytes)
    compressed_size_ratio = float(output_bytes) / float(input_bytes)
    space_savings_pct = (1.0 - compressed_size_ratio) * 100.0

    if not lossless_verified:
        return BenchmarkScoreBreakdown(
            score=None,
            score_unrounded=None,
            speed_subscore_0_to_1=None,
            compression_subscore_0_to_1=None,
            composite_0_to_1=None,
            throughput_mib_s=throughput_mib_s,
            compression_ratio=compression_ratio,
            compressed_size_ratio=compressed_size_ratio,
            space_savings_pct=space_savings_pct,
        )

    t_term = (throughput_mib_s / SPEED_REF_MIB_S) ** SPEED_EXPONENT
    speed_norm = t_term / (1.0 + t_term)

    g_term = (compression_ratio / COMPRESSION_REF_GAIN) ** COMPRESSION_EXPONENT
    comp_norm = g_term / (1.0 + g_term)

    composite = (SPEED_WEIGHT * speed_norm) + (COMPRESSION_WEIGHT * comp_norm)
    raw_score = SCORE_MIN + (SCORE_MAX - SCORE_MIN) * composite
    clamped_unrounded = min(SCORE_MAX, max(SCORE_MIN, raw_score))
    rounded_score = round(clamped_unrounded, 2)
    rounded_score = min(SCORE_MAX, max(SCORE_MIN, rounded_score))

    return BenchmarkScoreBreakdown(
        score=rounded_score,
        score_unrounded=clamped_unrounded,
        speed_subscore_0_to_1=speed_norm,
        compression_subscore_0_to_1=comp_norm,
        composite_0_to_1=composite,
        throughput_mib_s=throughput_mib_s,
        compression_ratio=compression_ratio,
        compressed_size_ratio=compressed_size_ratio,
        space_savings_pct=space_savings_pct,
    )


def build_deterministic_reference_pcm(
    *,
    duration_seconds: float = SYNTHETIC_FIXTURE_SECONDS,
    sample_rate: int = SYNTHETIC_SAMPLE_RATE,
    seed: int = 0,
) -> tuple[bytes, int, int, int, int]:
    """Synthesize a deterministic 16-bit stereo musical/transient reference signal (>2 chunks)."""
    num_frames = max(4096, int(round(duration_seconds * sample_rate)))
    idx = np.arange(num_frames, dtype=np.float64)
    t = idx / float(sample_rate)

    # Harmonic chord progression + subtle FM + deterministic percussive envelope + stereo side detail
    env = 0.55 + 0.35 * np.sin(2.0 * math.pi * 0.75 * t)
    transient_gate = np.exp(-((t * 4.0) % 1.0) * 6.5)
    fundamental = 110.0 * (1.0 + 0.25 * np.floor((t % 8.0) / 2.0))
    phase_mod = 0.45 * np.sin(2.0 * math.pi * (fundamental * 2.0) * t)

    mid = env * (
        0.46 * np.sin(2.0 * math.pi * fundamental * t + phase_mod)
        + 0.24 * np.sin(2.0 * math.pi * (fundamental * 1.4983) * t)
        + 0.14 * np.sin(2.0 * math.pi * (fundamental * 2.9966) * t)
        + 0.10 * transient_gate * np.sin(2.0 * math.pi * 1760.0 * t + 1.8 * np.sin(2.0 * math.pi * 55.0 * t))
    )
    side = 0.16 * np.sin(2.0 * math.pi * 0.33 * t) * np.cos(2.0 * math.pi * (fundamental * 1.2599) * t)

    # Deterministic integer LCG dither so residuals exercise Rice partitioning realistically
    seed_u64 = np.uint64(int(seed) & 0xFFFFFFFFFFFFFFFF)
    lcg = (
        ((idx.astype(np.uint64) + seed_u64) * np.uint64(6364136223846793005) + np.uint64(1442695040888963407))
        >> np.uint64(49)
    ).astype(np.int32) - 16384
    dither = lcg.astype(np.float64) / (16384.0 * 512.0)

    left = np.clip(np.rint((mid + side + dither) * 28500.0), -32768, 32767).astype("<i2")
    right = np.clip(np.rint((mid - side - dither) * 28500.0), -32768, 32767).astype("<i2")
    stereo = np.column_stack((left, right))
    return stereo.tobytes(), 2, 2, sample_rate, num_frames


def _extract_bounded_nonsilent_excerpt(
    core,
    src_path: Path,
    max_excerpt_seconds: float,
) -> tuple[bytes, int, int, int, int, float]:
    """Decode ``src_path`` read-only and select up to ``max_excerpt_seconds`` of non-silent PCM (middle preferred)."""
    meta, pcm = core.decode_any_audio(str(src_path))
    channels = int(meta["channels"])
    sample_width = int(meta["sample_width"])
    sample_rate = int(meta["sample_rate"])
    total_frames = int(meta["num_frames"])
    if channels <= 0 or sample_width not in (1, 2, 3, 4) or sample_rate <= 0 or total_frames <= 0:
        raise ValueError("Invalid source audio parameters for encoder benchmark.")
    frame_size = channels * sample_width
    if len(pcm) != total_frames * frame_size:
        raise ValueError("Decoded source PCM byte length does not match frame metadata.")

    max_frames = max(1, int(round(max_excerpt_seconds * sample_rate))) if max_excerpt_seconds > 0 else total_frames
    excerpt_frames = min(total_frames, max_frames)
    silence_byte = bytes([128 if sample_width == 1 else 0])

    def _slice_at(start_frame: int) -> bytes:
        return pcm[start_frame * frame_size : (start_frame + excerpt_frames) * frame_size]

    start_frame = (total_frames - excerpt_frames) // 2
    excerpt = _slice_at(start_frame)
    if excerpt.count(silence_byte) == len(excerpt):
        for cand_start in range(0, total_frames - excerpt_frames + 1, excerpt_frames):
            cand = _slice_at(cand_start)
            if cand.count(silence_byte) != len(cand):
                start_frame = cand_start
                excerpt = cand
                break
        else:
            cand_start = total_frames - excerpt_frames
            cand = _slice_at(cand_start)
            if cand.count(silence_byte) == len(cand):
                raise ValueError(
                    "Source audio is completely silent; refusing to award an encoder benchmark score on silence."
                )
            start_frame = cand_start
            excerpt = cand

    return excerpt, channels, sample_width, sample_rate, excerpt_frames, start_frame / float(sample_rate)


def _write_pcm_wav(path: Path, pcm: bytes, channels: int, sample_width: int, sample_rate: int) -> None:
    with wave.open(str(path), "wb") as wf:
        wf.setnchannels(channels)
        wf.setsampwidth(sample_width)
        wf.setframerate(sample_rate)
        wf.writeframes(pcm)


def _fmt_bytes(num_bytes: int | None) -> str:
    if num_bytes is None:
        return "unknown"
    if num_bytes >= 1024 * 1024 * 1024:
        return f"{num_bytes:,} B ({num_bytes / (1024 ** 3):.2f} GiB)"
    if num_bytes >= 1024 * 1024:
        return f"{num_bytes:,} B ({num_bytes / (1024 ** 2):.2f} MiB)"
    return f"{num_bytes:,} B ({num_bytes / 1024.0:.1f} KiB)"


def format_encoder_benchmark_log(data: dict[str, object]) -> str:
    """Format a complete, human-readable raw benchmark log from structured result fields."""
    passed = bool(data.get("passed"))
    score = data.get("score")
    lines = [
        f"7ZLAF Encoder Benchmark {data.get('benchmark_version', BENCHMARK_VERSION)}",
        "=" * 74,
        f"Status:              {'PASS' if passed else 'FAIL'}",
        (
            f"Overall Score:       {score:.2f} / 10.00 "
            f"(speed sub-score={float(data['speed_subscore']) * 10.0:.2f}/10 @ 60%, "
            f"compression sub-score={float(data['compression_subscore']) * 10.0:.2f}/10 @ 40%)"
            if passed and score is not None
            else f"Overall Score:       N/A — {data.get('error') or 'verification/benchmark failed'}"
        ),
        f"Started:             {data.get('started_at', '')}",
        f"Finished:            {data.get('finished_at', '')}",
        "",
        "[Mode & Hardware]",
        f"Encoder Mode:        {data.get('backend_label')} (id={data.get('backend')})",
        (
            f"Compression Profile: {data.get('effective_profile')} "
            f"(stored={data.get('stored_profile')}; profile UI={'enabled' if data.get('profile_selection_enabled') else 'disabled in V6 mode'})"
        ),
        (
            f"Worker Concurrency:  target={data.get('target_workers')}, "
            f"budget_max={data.get('max_workers')}, effective={data.get('effective_workers')}, "
            f"clamped={data.get('clamped')}"
            + (
                f" ({', '.join(data.get('clamp_reasons') or [])})"
                if data.get("clamp_reasons")
                else ""
            )
            + f" [{data.get('worker_budget_reason')}]"
        ),
        (
            f"Logical CPU Threads: {data.get('logical_cpus')} "
            f"(source={data.get('logical_cpu_source')}; {data.get('logical_cpu_detail')})"
        ),
        f"OS CPU Affinity:     {data.get('affinity_cpus')}",
        f"Detected CPU(s):     {', '.join(data.get('cpu_models') or []) or 'not reported by HWI'}",
        f"Memory (avail/tot):  {_fmt_bytes(data.get('avail_memory_bytes'))} / {_fmt_bytes(data.get('total_memory_bytes'))}",
        f"Platform / Python:   {data.get('os_summary')} | Python {data.get('python_version')}",
        "",
        "[Input & Lossless Verification]",
        f"Benchmark Input:     {data.get('input_source_label')}",
    ]
    if data.get("source_path"):
        lines.append(
            f"Source File:         {data.get('source_path')} ({_fmt_bytes(data.get('source_file_bytes'))}, preserved untouched)"
        )
    lines.extend(
        [
            (
                f"Audio Format:        {data.get('sample_rate')} Hz / {int(data.get('sample_width') or 0) * 8}-bit / "
                f"{data.get('channels')}ch, {data.get('num_frames'):,} frames "
                f"({float(data.get('audio_duration_seconds') or 0.0):.3f}s, excerpt_start={float(data.get('excerpt_start_seconds') or 0.0):.3f}s)"
            ),
            f"Raw PCM Bytes:       {_fmt_bytes(int(data.get('pcm_bytes') or 0))}",
            f"Input WAV Bytes:     {_fmt_bytes(int(data.get('input_bytes') or 0))}",
            f"Output .7ZLAF Bytes: {_fmt_bytes(int(data.get('output_bytes') or 0))} (audio payload={_fmt_bytes(int(data.get('audio_output_bytes') or 0))})",
            (
                f"Compression Ratio:   {float(data.get('compression_ratio') or 0.0):.4f}:1 "
                f"(output/input={float(data.get('compressed_size_ratio') or 0.0):.4f}, "
                f"space savings={float(data.get('space_savings_pct') or 0.0):+.2f}%)"
            ),
            (
                f"Encode Time & Speed: {float(data.get('elapsed_seconds') or 0.0):.3f}s "
                f"| PCM throughput={float(data.get('throughput_mib_s') or 0.0):.3f} MiB/s "
                f"| input throughput={float(data.get('input_throughput_mib_s') or 0.0):.3f} MiB/s "
                f"| {float(data.get('realtime_factor') or 0.0):.2f}x real-time"
            ),
            (
                f"Lossless Verify:     {'EXACT MATCH (SHA-256 + byte-for-byte verified)' if data.get('lossless_verified') else 'FAILED'}"
            ),
            f"Input PCM SHA-256:   {data.get('pcm_sha256') or 'n/a'}",
            f"Decoded PCM SHA-256: {data.get('decoded_pcm_sha256') or 'n/a'}",
        ]
    )
    if data.get("error"):
        lines.extend(["", f"ERROR: {data.get('error')}"])
    lines.extend(["", BENCHMARK_DISCLOSURE])
    return "\n".join(lines) + "\n"


def write_encoder_benchmark_reports(
    result: EncoderBenchmarkResult,
    report_dir: str | Path,
) -> EncoderBenchmarkResult:
    """Write local timestamped ``.txt`` raw log and ``.json`` structured report files (no uploads)."""
    out_dir = Path(report_dir)
    out_dir.mkdir(parents=True, exist_ok=True)
    stamp = datetime.now().strftime("%Y%m%d-%H%M%S-%f")
    txt_path = out_dir / f"7ZLAF-encoder-benchmark-{stamp}.txt"
    json_path = out_dir / f"7ZLAF-encoder-benchmark-{stamp}.json"

    updated = EncoderBenchmarkResult(
        **{
            **asdict(result),
            "txt_report_path": str(txt_path),
            "json_report_path": str(json_path),
        }
    )
    with txt_path.open("x", encoding="utf-8", newline="\n") as tf:
        tf.write(updated.raw_log)
    with json_path.open("x", encoding="utf-8", newline="\n") as jf:
        jf.write(updated.to_json(indent=2) + "\n")
    return updated


def run_encoder_benchmark(
    core,
    src_path: str | Path | None = None,
    *,
    backend: str | None = DEFAULT_ENCODER_BACKEND,
    profile: str | None = None,
    respect_ui_profile_gating: bool = False,
    max_workers: int | None = None,
    max_excerpt_seconds: float = DEFAULT_MAX_EXCERPT_SECONDS,
    hwinfo_report: str | None = None,
    work_dir: str | Path | None = None,
    report_dir: str | Path | None = None,
    progress_cb: Callable[[str], None] | None = None,
    cancel_check: Callable[[], None] | None = None,
) -> EncoderBenchmarkResult:
    """Run a non-destructive local encoder benchmark returning structured telemetry, raw log, and 1-10 score."""
    started_iso = datetime.now().astimezone().isoformat(timespec="seconds")

    def _emit(msg: str) -> None:
        if cancel_check is not None:
            cancel_check()
        if progress_cb is not None:
            progress_cb(msg)

    cpu_det = detect_logical_cpu_threads(hwinfo_report=hwinfo_report)
    os_summary = f"{platform.system()} {platform.release()} ({platform.machine()})"
    py_ver = platform.python_version()

    resolved_backend = DEFAULT_ENCODER_BACKEND
    backend_label = get_encoder_backend_spec(DEFAULT_ENCODER_BACKEND).label
    stored_prof = str(profile or V6_DEFAULT_EFFECTIVE_PROFILE).strip() or V6_DEFAULT_EFFECTIVE_PROFILE
    effective_prof = stored_prof
    profile_ui_enabled = False
    target_workers: int | None = None
    budget_max_workers: int | None = None
    effective_workers: int | None = None
    clamped = False
    clamp_reasons: tuple[str, ...] = ()
    budget_reason = ""
    affinity_cpus: int | None = None
    avail_mem: int | None = None
    total_mem: int | None = None

    source_path_str: str | None = None
    source_file_bytes: int | None = None
    source_sha256_before: str | None = None
    input_source_label = "Built-in deterministic stereo reference signal"
    excerpt_start_s = 0.0
    audio_dur_s = 0.0
    channels = sample_width = sample_rate = num_frames = 0
    pcm_bytes_len = 0
    input_wav_bytes = 0
    output_bytes = 0
    audio_output_bytes = 0
    elapsed_s = 0.0
    pcm_sha256 = ""
    decoded_sha256 = ""
    encoder_lossless_flag = False
    lossless_verified = False

    staging_parent = Path(work_dir) if work_dir is not None else (Path(report_dir) if report_dir is not None else Path.cwd())
    staging_parent.mkdir(parents=True, exist_ok=True)

    try:
        resolved_backend = normalize_encoder_backend(backend)
        spec = get_encoder_backend_spec(resolved_backend)
        backend_label = spec.label
        profile_ui_enabled = backend_supports_profile_selection(resolved_backend)
        if respect_ui_profile_gating:
            effective_prof = resolve_effective_encoder_profile(resolved_backend, stored_prof)
        else:
            effective_prof = stored_prof
        resolve_low_end_profile(effective_prof)

        if resolved_backend != ENCODER_BACKEND_CLASSIC:
            budget = detect_parallel_worker_budget(
                backend=resolved_backend,
                max_workers_override=max_workers,
                hwinfo_report=hwinfo_report,
            )
            target_workers = budget.target_workers
            budget_max_workers = budget.max_workers
            clamped = budget.clamped
            clamp_reasons = budget.clamp_reasons
            budget_reason = budget.reason
            affinity_cpus = budget.affinity_cpus
            avail_mem = budget.avail_memory_bytes
            total_mem = budget.total_memory_bytes
        else:
            affinity_cpus = max(1, int(os.cpu_count() or 1))
            budget_reason = "classic_stream_race"

        if src_path is not None:
            src_p = Path(src_path).resolve()
            if not src_p.is_file():
                raise FileNotFoundError(f"Benchmark source file does not exist: {src_p}")
            source_path_str = str(src_p)
            source_file_bytes = src_p.stat().st_size
            source_sha256_before = hashlib.sha256(src_p.read_bytes()).hexdigest()
            _emit(f"Benchmark: extracting up to {max_excerpt_seconds:.0f}s non-silent excerpt from {src_p.name}...")
            (
                pcm_excerpt,
                channels,
                sample_width,
                sample_rate,
                num_frames,
                excerpt_start_s,
            ) = _extract_bounded_nonsilent_excerpt(core, src_p, max_excerpt_seconds)
            input_source_label = f"File excerpt ({src_p.name})"
        else:
            _emit("Benchmark: synthesizing deterministic 44.1 kHz / 16-bit stereo reference signal...")
            (
                pcm_excerpt,
                channels,
                sample_width,
                sample_rate,
                num_frames,
            ) = build_deterministic_reference_pcm()

        pcm_bytes_len = len(pcm_excerpt)
        audio_dur_s = num_frames / float(sample_rate)
        pcm_sha256 = hashlib.sha256(pcm_excerpt).hexdigest()

        with tempfile.TemporaryDirectory(prefix=".7zlaf-enc-bench-", dir=str(staging_parent)) as tmp_dir:
            tmp_root = Path(tmp_dir)
            wav_in = tmp_root / "benchmark_input.wav"
            z7_out = tmp_root / "benchmark_output.7zlaf"
            _write_pcm_wav(wav_in, pcm_excerpt, channels, sample_width, sample_rate)
            input_wav_bytes = wav_in.stat().st_size

            _emit(f"Benchmark: encoding with {backend_label} ({effective_prof})...")
            t0 = time.perf_counter()
            enc_stats = encode_audio_to_7zlaf_v5_for_backend(
                resolved_backend,
                core,
                str(wav_in),
                str(z7_out),
                effective_prof,
                progress_cb=_emit,
                cancel_check=cancel_check,
                max_workers=max_workers,
                hwinfo_report=hwinfo_report,
            )
            elapsed_s = max(1e-9, time.perf_counter() - t0)

            if not z7_out.is_file() or z7_out.stat().st_size <= 0:
                raise RuntimeError("Encoder benchmark did not produce an output .7ZLAF file.")

            output_bytes = z7_out.stat().st_size
            audio_output_bytes = int(enc_stats.get("audio_only_size") or output_bytes)
            encoder_lossless_flag = bool(enc_stats.get("lossless_ok"))
            effective_workers = (
                int(enc_stats["effective_workers"])
                if enc_stats.get("effective_workers") is not None
                else (1 if resolved_backend == ENCODER_BACKEND_V6_POTATO else budget_max_workers)
            )
            if enc_stats.get("max_workers") is not None:
                budget_max_workers = int(enc_stats["max_workers"])

            _emit("Benchmark: performing independent post-encode PCM round-trip verification...")
            dec_meta, dec_pcm = core.decode_7zlaf(str(z7_out))
            decoded_sha256 = hashlib.sha256(dec_pcm).hexdigest()
            fmt_matches = (
                int(dec_meta.get("channels", -1)) == channels
                and int(dec_meta.get("sample_width", -1)) == sample_width
                and int(dec_meta.get("sample_rate", -1)) == sample_rate
                and int(dec_meta.get("num_frames", -1)) == num_frames
            )
            lossless_verified = (
                encoder_lossless_flag
                and fmt_matches
                and len(dec_pcm) == len(pcm_excerpt)
                and decoded_sha256 == pcm_sha256
                and dec_pcm == pcm_excerpt
            )
            if not lossless_verified:
                raise RuntimeError(
                    "Lossless verification failed: decoded .7ZLAF PCM or stream parameters did not match input."
                )

        if src_path is not None and source_sha256_before is not None:
            src_after = Path(source_path_str)  # type: ignore[arg-type]
            if not src_after.is_file() or hashlib.sha256(src_after.read_bytes()).hexdigest() != source_sha256_before:
                raise RuntimeError("Source file integrity check failed after benchmark.")

        breakdown = compute_encoder_benchmark_score(
            input_bytes=input_wav_bytes,
            output_bytes=output_bytes,
            pcm_bytes=pcm_bytes_len,
            elapsed_seconds=elapsed_s,
            lossless_verified=True,
        )
        finished_iso = datetime.now().astimezone().isoformat(timespec="seconds")
        mib = float(1024 * 1024)
        in_tp_mib_s = (input_wav_bytes / mib) / elapsed_s
        rt_factor = audio_dur_s / elapsed_s if elapsed_s > 0 else 0.0

        base_fields: dict[str, object] = {
            "passed": True,
            "status": "PASS",
            "score": breakdown.score,
            "score_unrounded": breakdown.score_unrounded,
            "speed_subscore": breakdown.speed_subscore_0_to_1,
            "compression_subscore": breakdown.compression_subscore_0_to_1,
            "error": None,
            "started_at": started_iso,
            "finished_at": finished_iso,
            "benchmark_version": BENCHMARK_VERSION,
            "input_source_label": input_source_label,
            "source_path": source_path_str,
            "source_file_bytes": source_file_bytes,
            "excerpt_start_seconds": excerpt_start_s,
            "audio_duration_seconds": audio_dur_s,
            "channels": channels,
            "sample_width": sample_width,
            "sample_rate": sample_rate,
            "num_frames": num_frames,
            "pcm_bytes": pcm_bytes_len,
            "input_bytes": input_wav_bytes,
            "output_bytes": output_bytes,
            "audio_output_bytes": audio_output_bytes,
            "compression_ratio": breakdown.compression_ratio,
            "compressed_size_ratio": breakdown.compressed_size_ratio,
            "space_savings_pct": breakdown.space_savings_pct,
            "elapsed_seconds": elapsed_s,
            "throughput_mib_s": breakdown.throughput_mib_s,
            "input_throughput_mib_s": in_tp_mib_s,
            "realtime_factor": rt_factor,
            "lossless_verified": True,
            "encoder_lossless_flag": encoder_lossless_flag,
            "pcm_sha256": pcm_sha256,
            "decoded_pcm_sha256": decoded_sha256,
            "backend": resolved_backend,
            "backend_label": backend_label,
            "stored_profile": stored_prof,
            "effective_profile": effective_prof,
            "profile_selection_enabled": profile_ui_enabled,
            "target_workers": target_workers,
            "max_workers": budget_max_workers,
            "effective_workers": effective_workers,
            "clamped": clamped,
            "clamp_reasons": clamp_reasons,
            "worker_budget_reason": budget_reason,
            "logical_cpus": cpu_det.logical_cpus,
            "logical_cpu_source": cpu_det.source,
            "logical_cpu_detail": cpu_det.detail,
            "cpu_models": cpu_det.cpu_models,
            "affinity_cpus": affinity_cpus,
            "avail_memory_bytes": avail_mem,
            "total_memory_bytes": total_mem,
            "os_summary": os_summary,
            "python_version": py_ver,
            "disclosure": BENCHMARK_DISCLOSURE,
        }
        raw_log = format_encoder_benchmark_log(base_fields)
        result = EncoderBenchmarkResult(**base_fields, raw_log=raw_log)  # type: ignore[arg-type]
        if report_dir is not None:
            result = write_encoder_benchmark_reports(result, report_dir)
        return result

    except Exception as exc:
        finished_iso = datetime.now().astimezone().isoformat(timespec="seconds")
        err_msg = f"{type(exc).__name__}: {exc}"
        mib = float(1024 * 1024)
        comp_ratio = (float(input_wav_bytes) / float(output_bytes)) if (input_wav_bytes > 0 and output_bytes > 0) else 0.0
        comp_sz_ratio = (float(output_bytes) / float(input_wav_bytes)) if (input_wav_bytes > 0 and output_bytes > 0) else 0.0
        savings_pct = (1.0 - comp_sz_ratio) * 100.0 if comp_sz_ratio > 0 else 0.0
        tp_mib = ((pcm_bytes_len / mib) / elapsed_s) if (pcm_bytes_len > 0 and elapsed_s > 0) else 0.0
        in_tp_mib = ((input_wav_bytes / mib) / elapsed_s) if (input_wav_bytes > 0 and elapsed_s > 0) else 0.0
        rt_fac = (audio_dur_s / elapsed_s) if (audio_dur_s > 0 and elapsed_s > 0) else 0.0

        fail_fields: dict[str, object] = {
            "passed": False,
            "status": "FAIL",
            "score": None,
            "score_unrounded": None,
            "speed_subscore": None,
            "compression_subscore": None,
            "error": err_msg,
            "started_at": started_iso,
            "finished_at": finished_iso,
            "benchmark_version": BENCHMARK_VERSION,
            "input_source_label": input_source_label,
            "source_path": source_path_str,
            "source_file_bytes": source_file_bytes,
            "excerpt_start_seconds": excerpt_start_s,
            "audio_duration_seconds": audio_dur_s,
            "channels": channels,
            "sample_width": sample_width,
            "sample_rate": sample_rate,
            "num_frames": num_frames,
            "pcm_bytes": pcm_bytes_len,
            "input_bytes": input_wav_bytes,
            "output_bytes": output_bytes,
            "audio_output_bytes": audio_output_bytes,
            "compression_ratio": comp_ratio,
            "compressed_size_ratio": comp_sz_ratio,
            "space_savings_pct": savings_pct,
            "elapsed_seconds": elapsed_s,
            "throughput_mib_s": tp_mib,
            "input_throughput_mib_s": in_tp_mib,
            "realtime_factor": rt_fac,
            "lossless_verified": False,
            "encoder_lossless_flag": encoder_lossless_flag,
            "pcm_sha256": pcm_sha256,
            "decoded_pcm_sha256": decoded_sha256,
            "backend": resolved_backend,
            "backend_label": backend_label,
            "stored_profile": stored_prof,
            "effective_profile": effective_prof,
            "profile_selection_enabled": profile_ui_enabled,
            "target_workers": target_workers,
            "max_workers": budget_max_workers,
            "effective_workers": effective_workers,
            "clamped": clamped,
            "clamp_reasons": clamp_reasons,
            "worker_budget_reason": budget_reason,
            "logical_cpus": cpu_det.logical_cpus,
            "logical_cpu_source": cpu_det.source,
            "logical_cpu_detail": cpu_det.detail,
            "cpu_models": cpu_det.cpu_models,
            "affinity_cpus": affinity_cpus,
            "avail_memory_bytes": avail_mem,
            "total_memory_bytes": total_mem,
            "os_summary": os_summary,
            "python_version": py_ver,
            "disclosure": BENCHMARK_DISCLOSURE,
        }
        raw_log = format_encoder_benchmark_log(fail_fields)
        fail_res = EncoderBenchmarkResult(**fail_fields, raw_log=raw_log)  # type: ignore[arg-type]
        if report_dir is not None:
            fail_res = write_encoder_benchmark_reports(fail_res, report_dir)
        return fail_res
