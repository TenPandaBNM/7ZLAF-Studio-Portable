"""Dedicated tests for the CPU/RAM-bounded parallel low-end .7ZLAF v5 encoder backend."""

from __future__ import annotations

import concurrent.futures
import hashlib
import io
import json
from multiprocessing import shared_memory as mp_shm
import os
from pathlib import Path
import shutil
import struct
import subprocess
import sys
import time
import unittest
from unittest.mock import patch
import wave

import numpy as np

os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")

_PREVIEW_DIR = Path(__file__).resolve().parent
if str(_PREVIEW_DIR) not in sys.path:
    sys.path.insert(0, str(_PREVIEW_DIR))

import low_end_encoder as lee
from media_services import (
    Cancellation,
    OperationCancelled,
    classic_core,
    convert_folder,
    convert_track,
    read_v5_metadata,
)


_SCRATCH_BASE = _PREVIEW_DIR / f".test_low_end_parallel_ws_{os.getpid()}"
_CASE_COUNTER = 0


def tearDownModule() -> None:
    shutil.rmtree(_SCRATCH_BASE, ignore_errors=True)


def build_synthetic_stereo_16bit_pcm(frames: int, seed: int = 20260405) -> bytes:
    """Generate deterministic non-trivial stereo 16-bit PCM spanning tonal, cross-correlated,
    transient, and modulated sections suitable for exercising LPC + grouped Sign-LMS + Rice.
    """
    rng = np.random.default_rng(seed)
    idx = np.arange(frames, dtype=np.float64)
    sr = 44100.0

    # Harmonic + FM musical body
    env = 0.55 + 0.35 * np.sin(2.0 * np.pi * 0.73 * idx / sr)
    vib = 0.003 * np.sin(2.0 * np.pi * 5.2 * idx / sr)
    f0 = 220.0 * (1.0 + vib)
    phase = np.cumsum(2.0 * np.pi * f0 / sr)
    tonal_l = (
        11500.0 * np.sin(phase)
        + 4800.0 * np.sin(2.0 * phase + 0.3)
        + 2300.0 * np.sin(3.0 * phase + 0.9)
        + 1100.0 * np.cos(5.0 * phase)
    ) * env

    # Filtered AR(1)-like innovation + percussion bursts for realistic residual entropy
    white_m = rng.normal(0.0, 420.0, size=frames)
    white_s = rng.normal(0.0, 190.0, size=frames)
    # Periodic transient snare-like bursts every ~0.5s
    burst_mask = ((np.arange(frames) % 22050) < 1200).astype(np.float64)
    burst = rng.normal(0.0, 4200.0, size=frames) * burst_mask * np.exp(
        -((np.arange(frames) % 22050) / 350.0)
    )

    mid = tonal_l + white_m + burst
    # Delayed/attenuated side channel so stereo cross-prediction & mid/side modes both trigger
    delayed = np.empty_like(tonal_l)
    delayed[:3] = tonal_l[:3]
    delayed[3:] = 0.28 * tonal_l[:-3]
    side = delayed + 1400.0 * np.sin(2.0 * np.pi * 659.25 * idx / sr) + white_s

    left = np.clip(np.rint(mid + side), -32768, 32767).astype("<i2")
    right = np.clip(np.rint(mid - side), -32768, 32767).astype("<i2")
    return np.column_stack((left, right)).astype("<i2").tobytes()


def write_wav_pcm(path: Path, pcm_bytes: bytes, *, channels: int, sample_width: int, sample_rate: int) -> None:
    frame_bytes = channels * sample_width
    assert len(pcm_bytes) % frame_bytes == 0
    with wave.open(str(path), "wb") as wf:
        wf.setparams((channels, sample_width, sample_rate, len(pcm_bytes) // frame_bytes, "NONE", "not compressed"))
        wf.writeframes(pcm_bytes)


class LowEndParallelEncoderTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls) -> None:
        _SCRATCH_BASE.mkdir(parents=True, exist_ok=True)
        cls.core = classic_core()
        # Shared deterministic 3-chunk (~13.4s, 589,824 frames) stereo WAV fixture
        cls.shared_dir = _SCRATCH_BASE / "_shared_fixtures"
        cls.shared_dir.mkdir(parents=True, exist_ok=True)
        cls.multi_chunk_frames = lee.STREAM_FRAMES_PER_CHUNK * 2 + 65536  # 589,824 frames (3 chunks)
        cls.multi_chunk_pcm = build_synthetic_stereo_16bit_pcm(cls.multi_chunk_frames, seed=101)
        cls.multi_chunk_wav = cls.shared_dir / "multi_chunk_stereo16.wav"
        write_wav_pcm(
            cls.multi_chunk_wav,
            cls.multi_chunk_pcm,
            channels=2,
            sample_width=2,
            sample_rate=44100,
        )
        cls.single_chunk_frames = 12288
        cls.single_chunk_pcm = build_synthetic_stereo_16bit_pcm(cls.single_chunk_frames, seed=202)
        cls.single_chunk_wav = cls.shared_dir / "single_chunk_stereo16.wav"
        write_wav_pcm(
            cls.single_chunk_wav,
            cls.single_chunk_pcm,
            channels=2,
            sample_width=2,
            sample_rate=44100,
        )

    def setUp(self) -> None:
        global _CASE_COUNTER
        _CASE_COUNTER += 1
        self.root = _SCRATCH_BASE / f"case_{_CASE_COUNTER:03d}"
        self.root.mkdir(parents=True, exist_ok=True)
        self.cancel = Cancellation()

    def tearDown(self) -> None:
        lee.clear_cached_hwinfo_state()
        shutil.rmtree(self.root, ignore_errors=True)

    def test_registry_preserves_classic_and_v6_modes_with_profile_gating_and_persistence(self) -> None:
        self.assertEqual(lee.DEFAULT_ENCODER_BACKEND, "v6_standard")
        self.assertEqual(lee.ENCODER_BACKEND_CLASSIC, "classic")
        self.assertEqual(lee.ENCODER_BACKEND_V6_STANDARD, "v6_standard")
        self.assertEqual(lee.ENCODER_BACKEND_V6_POTATO, "v6_potato")
        self.assertEqual(lee.ENCODER_BACKEND_V6_HIGH, "v6_high")
        self.assertEqual(lee.ENCODER_BACKEND_V6_EXPERIMENTAL, "v6_experimental")
        self.assertEqual(lee.ENCODER_BACKEND_LOW_END, "v6_potato")
        self.assertEqual(lee.ENCODER_BACKEND_LOW_END_PARALLEL, "v6_standard")
        self.assertEqual(lee.MAX_WORKERS, 1)
        self.assertFalse(lee.USES_MULTIPROCESSING)

        ids = [spec.id for spec in lee.ENCODER_BACKEND_SPECS]
        self.assertEqual(
            ids,
            ["v6_standard", "v6_potato", "v6_high", "v6_experimental", "classic"],
        )
        labels = [spec.label for spec in lee.ENCODER_BACKEND_SPECS]
        self.assertEqual(
            labels,
            [
                "V6 - Standard (8 Threads mode)",
                "V6 - Potato (1 Thread Mode)",
                "V6 - High (1/2 CPU Mode)",
                "V6 - Experimental (ALL THE THREADS)",
                "Standard v5 (multi-core)",
            ],
        )

        # Legacy saved IDs & labels migrate cleanly without silent fallback on unknown names
        self.assertEqual(lee.normalize_encoder_backend(None), "v6_standard")
        self.assertEqual(lee.normalize_encoder_backend("  classic  "), "classic")
        self.assertEqual(lee.normalize_encoder_backend("low_end"), "v6_potato")
        self.assertEqual(lee.normalize_encoder_backend("low_end_parallel"), "v6_standard")
        self.assertEqual(lee.resolve_saved_encoder_backend("low_end"), ("v6_potato", False, ""))
        self.assertEqual(lee.resolve_saved_encoder_backend("low_end_parallel"), ("v6_standard", False, ""))
        self.assertEqual(lee.resolve_saved_encoder_backend("classic"), ("classic", False, ""))
        bad_id, bad_flag, bad_warn = lee.resolve_saved_encoder_backend("quantum_v9")
        self.assertEqual(bad_id, "v6_standard")
        self.assertTrue(bad_flag)
        self.assertIn("quantum_v9", bad_warn)

        potato_spec = lee.get_encoder_backend_spec("v6_potato")
        self.assertEqual(potato_spec.max_workers, 1)
        self.assertFalse(potato_spec.uses_multiprocessing)
        self.assertEqual(potato_spec.max_dict_bytes, 8 * 1024 * 1024)
        self.assertFalse(potato_spec.supports_profile_selection)

        std_spec = lee.get_encoder_backend_spec("v6_standard")
        self.assertEqual(std_spec.max_workers, 8)
        self.assertTrue(std_spec.uses_multiprocessing)
        self.assertEqual(std_spec.max_dict_bytes, 8 * 1024 * 1024)
        self.assertFalse(std_spec.supports_profile_selection)

        classic_spec = lee.get_encoder_backend_spec("classic")
        self.assertTrue(classic_spec.supports_profile_selection)

        # Compression profile UI gating: enabled ONLY for classic ("Standard v5 (multi-core)")
        self.assertTrue(lee.backend_supports_profile_selection("classic"))
        for v6_mode in ("v6_standard", "v6_potato", "v6_high", "v6_experimental", "low_end", "low_end_parallel"):
            self.assertFalse(lee.backend_supports_profile_selection(v6_mode), v6_mode)
            self.assertTrue(lee.is_low_end_family_backend(v6_mode), v6_mode)
            self.assertEqual(lee.resolve_effective_encoder_profile(v6_mode, "Insane"), "Fast")
        self.assertFalse(lee.is_low_end_family_backend("classic"))
        self.assertEqual(lee.resolve_effective_encoder_profile("classic", "Insane"), "Insane")
        self.assertEqual(lee.resolve_effective_encoder_profile("classic", ""), "Fast")

        # Studio JSON settings persistence preserves stored classic profile across V6 mode switches
        settings_file = self.root / "studio_encoder_settings.json"
        avail_profs = (
            "Fast v5 (Quickest, Still Beats FLAC)",
            "Aggressive v5 (Recommended — Best Balance)",
            "Insane v5 (Archival Maximum — Slow)",
        )
        lee.save_studio_encoder_settings("classic", avail_profs[2], settings_path=settings_file)
        loaded_cls = lee.load_studio_encoder_settings(settings_file, available_profiles=avail_profs)
        self.assertEqual(loaded_cls["encoder_backend"], "classic")
        self.assertTrue(loaded_cls["supports_profile_selection"])
        self.assertEqual(loaded_cls["stored_profile"], avail_profs[2])
        self.assertEqual(loaded_cls["effective_profile"], avail_profs[2])

        # Switching to V6 Standard disables profile UI & uses Fast effectively, WITHOUT deleting stored Insane choice
        lee.save_studio_encoder_settings("v6_standard", None, settings_path=settings_file)
        loaded_v6 = lee.load_studio_encoder_settings(settings_file, available_profiles=avail_profs)
        self.assertEqual(loaded_v6["encoder_backend"], "v6_standard")
        self.assertFalse(loaded_v6["supports_profile_selection"])
        self.assertEqual(loaded_v6["stored_profile"], avail_profs[2])
        self.assertEqual(loaded_v6["effective_profile"], "Fast")

        # Switching back to Classic restores stored Insane profile intact
        lee.save_studio_encoder_settings("classic", None, settings_path=settings_file)
        loaded_back = lee.load_studio_encoder_settings(settings_file, available_profiles=avail_profs)
        self.assertEqual(loaded_back["stored_profile"], avail_profs[2])
        self.assertEqual(loaded_back["effective_profile"], avail_profs[2])

        self.assertIn("V6 - Standard (8 Threads mode)", lee.encoder_backend_notice_text("v6_standard"))
        self.assertIn("1 worker", lee.encoder_backend_notice_text("v6_potato"))
        self.assertIn("Standard v5 (multi-core)", lee.encoder_backend_notice_text("classic"))

        with self.assertRaisesRegex(ValueError, "Unknown encoder backend"):
            lee.normalize_encoder_backend("low_end_gpu")

    def test_hwi_logical_thread_detection_and_os_fallback_across_v6_modes(self) -> None:
        gib = 1024**3
        hwi_single = (
            "7ZLAF-HWINFO/1\n"
            "System: Custom Desktop\n"
            "RAM: 32.00 GiB\n"
            "CPU: AMD Ryzen 7 7800X3D | cores: 8 | logical: 16\n"
            "GPU: AMD Radeon RX 7900 XTX | vram_mib: 24560\n"
        )
        det = lee.detect_logical_cpu_threads(hwinfo_report=hwi_single)
        self.assertEqual(det.logical_cpus, 16)
        self.assertEqual(det.source, "hwi")
        self.assertEqual(det.cpu_models, ("AMD Ryzen 7 7800X3D",))

        # Multi-socket HWI report sums logical threads across sockets
        hwi_dual = (
            "7ZLAF-HWINFO/1\n"
            "CPU: Xeon Socket 0 | cores: 12 | logical: 24\n"
            "CPU: Xeon Socket 1 | cores: 12 | logical: 24\n"
        )
        det_dual = lee.detect_logical_cpu_threads(hwinfo_report=hwi_dual)
        self.assertEqual(det_dual.logical_cpus, 48)
        self.assertEqual(det_dual.source, "hwi")

        # Cached system_info report is preferred when present, and falls back cleanly to os.cpu_count() when absent
        lee.set_cached_hwinfo_report("7ZLAF-HWINFO/1\nCPU: Core i9 | cores: 10 | logical: 20\n")
        self.assertEqual(lee.detect_logical_cpu_threads().logical_cpus, 20)
        self.assertEqual(lee.detect_logical_cpu_threads().source, "hwi")
        lee.clear_cached_hwinfo_state()

        with patch.dict(os.environ, {"Z7_HWINFO_BIN": "off"}), patch.object(os, "cpu_count", return_value=12):
            det_os = lee.detect_logical_cpu_threads(force_refresh=True)
        self.assertEqual(det_os.logical_cpus, 12)
        self.assertEqual(det_os.source, "os_fallback")
        self.assertIn("os.cpu_count()=12", det_os.detail)

        # V6 mode concurrency targets across 1, 16, and 32 logical threads
        self.assertEqual(lee.resolve_v6_target_threads("v6_potato", 32), 1)
        self.assertEqual(lee.resolve_v6_target_threads("v6_standard", 32), 8)
        self.assertEqual(lee.resolve_v6_target_threads("v6_high", 1), 1)
        self.assertEqual(lee.resolve_v6_target_threads("v6_high", 16), 8)
        self.assertEqual(lee.resolve_v6_target_threads("v6_high", 32), 16)
        self.assertEqual(lee.resolve_v6_target_threads("v6_experimental", 1), 1)
        self.assertEqual(lee.resolve_v6_target_threads("v6_experimental", 16), 16)
        self.assertEqual(lee.resolve_v6_target_threads("v6_experimental", 32), 32)

        # V6 Experimental budgets all 24 logical threads when affinity & RAM permit, and surfaces clamping when restricted
        b_exp = lee.detect_parallel_worker_budget(
            backend="v6_experimental",
            logical_cpus=24,
            affinity_cpus=24,
            avail_memory_bytes=32 * gib,
            total_memory_bytes=64 * gib,
        )
        self.assertEqual(b_exp.target_workers, 24)
        self.assertEqual(b_exp.max_workers, 24)
        self.assertFalse(b_exp.clamped)

        b_exp_clamped = lee.detect_parallel_worker_budget(
            backend="v6_experimental",
            logical_cpus=24,
            affinity_cpus=6,
            avail_memory_bytes=32 * gib,
            total_memory_bytes=64 * gib,
        )
        self.assertEqual(b_exp_clamped.target_workers, 24)
        self.assertEqual(b_exp_clamped.max_workers, 6)
        self.assertTrue(b_exp_clamped.clamped)
        self.assertIn("cpu_affinity", b_exp_clamped.clamp_reasons)
        self.assertIn("clamped from 24 -> 6", b_exp_clamped.format_summary())

        b_high = lee.detect_parallel_worker_budget(
            backend="v6_high",
            logical_cpus=20,
            affinity_cpus=20,
            avail_memory_bytes=32 * gib,
            total_memory_bytes=64 * gib,
        )
        self.assertEqual(b_high.target_workers, 10)
        self.assertEqual(b_high.max_workers, 10)

        b_potato = lee.detect_parallel_worker_budget(
            backend="v6_potato",
            logical_cpus=32,
            affinity_cpus=32,
            avail_memory_bytes=64 * gib,
            total_memory_bytes=128 * gib,
        )
        self.assertEqual(b_potato.target_workers, 1)
        self.assertEqual(b_potato.max_workers, 1)
        self.assertEqual(b_potato.reason, "potato_single_thread(1)")

    def test_worker_budget_respects_cpu_affinity_and_available_memory(self) -> None:
        gib = 1024**3
        mib = 1024**2

        # 1) Single-core affinity -> 1 worker
        b1 = lee.detect_parallel_worker_budget(
            affinity_cpus=1, avail_memory_bytes=16 * gib, total_memory_bytes=32 * gib
        )
        self.assertEqual(b1.max_workers, 1)
        self.assertEqual(b1.reason, "single_cpu_affinity")
        self.assertTrue(b1.clamped)

        # 2) 2 and 4 cores with ample RAM clamp V6 Standard (target 8) to 2 and 4 workers
        b2 = lee.detect_parallel_worker_budget(
            affinity_cpus=2, avail_memory_bytes=8 * gib, total_memory_bytes=16 * gib
        )
        self.assertEqual(b2.max_workers, 2)
        self.assertTrue(b2.clamped)

        b4 = lee.detect_parallel_worker_budget(
            affinity_cpus=4, avail_memory_bytes=8 * gib, total_memory_bytes=16 * gib
        )
        self.assertEqual(b4.max_workers, 4)
        self.assertTrue(b4.clamped)

        # 3) V6 Standard targets 8 threads on 8, 16, and 64 cores with ample RAM
        b8 = lee.detect_parallel_worker_budget(
            affinity_cpus=8, avail_memory_bytes=16 * gib, total_memory_bytes=32 * gib
        )
        self.assertEqual(b8.max_workers, 8)
        self.assertFalse(b8.clamped)

        b64 = lee.detect_parallel_worker_budget(
            affinity_cpus=64, avail_memory_bytes=128 * gib, total_memory_bytes=256 * gib
        )
        self.assertEqual(b64.max_workers, lee.PARALLEL_MAX_WORKERS_CAP)
        self.assertFalse(b64.clamped)

        # 4) Low total physical RAM (< 3 GiB) -> forced 1 worker even on 8 cores
        b_low_tot = lee.detect_parallel_worker_budget(
            affinity_cpus=8, avail_memory_bytes=1500 * mib, total_memory_bytes=2 * gib
        )
        self.assertEqual(b_low_tot.max_workers, 1)
        self.assertEqual(b_low_tot.reason, "low_total_ram")

        # 5) Low available RAM scales down worker count dynamically
        b_low_avail = lee.detect_parallel_worker_budget(
            affinity_cpus=12, avail_memory_bytes=450 * mib, total_memory_bytes=16 * gib
        )
        self.assertEqual(b_low_avail.max_workers, 1)
        self.assertEqual(b_low_avail.reason, "low_avail_ram")

        b_mid_avail = lee.detect_parallel_worker_budget(
            affinity_cpus=12,
            avail_memory_bytes=384 * mib + 3 * 160 * mib + 20 * mib,
            total_memory_bytes=16 * gib,
        )
        self.assertEqual(b_mid_avail.max_workers, 3)

        # 6) Unknown RAM falls back to conservative cap (<= 4)
        with patch.object(lee, "_detect_memory_bytes", return_value=(None, None)):
            b_unk = lee.detect_parallel_worker_budget(affinity_cpus=16)
        self.assertEqual(b_unk.max_workers, 4)
        self.assertEqual(b_unk.reason, "unknown_ram_conservative")

        # 7) Explicit overrides validate inputs and still clamp to min(requested, cpu_cap, memory_cap, 8)
        b_ov_ceil = lee.detect_parallel_worker_budget(
            max_workers_override=99, affinity_cpus=16, avail_memory_bytes=32 * gib, total_memory_bytes=64 * gib
        )
        self.assertEqual(b_ov_ceil.max_workers, lee.PARALLEL_MAX_WORKERS_CAP)
        self.assertEqual(b_ov_ceil.reason, f"override_capped(99->{lee.PARALLEL_MAX_WORKERS_CAP})")

        b_ov_cpu = lee.detect_parallel_worker_budget(
            max_workers_override=6, affinity_cpus=2, avail_memory_bytes=16 * gib, total_memory_bytes=32 * gib
        )
        self.assertEqual(b_ov_cpu.max_workers, 2)
        self.assertEqual(b_ov_cpu.reason, "override_capped(6->2)")

        b_ov_tot_ram = lee.detect_parallel_worker_budget(
            max_workers_override=6, affinity_cpus=8, avail_memory_bytes=1500 * mib, total_memory_bytes=2 * gib
        )
        self.assertEqual(b_ov_tot_ram.max_workers, 1)
        self.assertEqual(b_ov_tot_ram.reason, "override_capped(6->1)")

        b_ov_avail_ram = lee.detect_parallel_worker_budget(
            max_workers_override=6,
            affinity_cpus=8,
            avail_memory_bytes=384 * mib + 2 * 160 * mib + 16 * mib,
            total_memory_bytes=16 * gib,
        )
        self.assertEqual(b_ov_avail_ram.max_workers, 2)
        self.assertEqual(b_ov_avail_ram.reason, "override_capped(6->2)")

        for bad in (0, -2, True, "4"):
            with self.assertRaises(ValueError):
                lee.detect_parallel_worker_budget(max_workers_override=bad)  # type: ignore[arg-type]

    @unittest.skipUnless(sys.platform == "win32", "Windows GetProcessAffinityMask live check")
    def test_windows_process_affinity_mask_restricts_detected_workers_in_subprocess(self) -> None:
        _, cur_avail = lee._detect_cpu_counts()
        if cur_avail < 2:
            self.skipTest("Host has fewer than 2 available CPUs")

        probe_code = (
            "import ctypes, json, sys; "
            f"sys.path.insert(0, {str(_PREVIEW_DIR)!r}); "
            "import low_end_encoder as lee; "
            "k32 = ctypes.windll.kernel32; "
            "k32.GetCurrentProcess.argtypes = []; "
            "k32.GetCurrentProcess.restype = ctypes.c_void_p; "
            "k32.GetProcessAffinityMask.argtypes = [ctypes.c_void_p, ctypes.POINTER(ctypes.c_size_t), ctypes.POINTER(ctypes.c_size_t)]; "
            "k32.SetProcessAffinityMask.argtypes = [ctypes.c_void_p, ctypes.c_size_t]; "
            "h = k32.GetCurrentProcess(); "
            "pm, sm = ctypes.c_size_t(0), ctypes.c_size_t(0); "
            "k32.GetProcessAffinityMask(h, ctypes.byref(pm), ctypes.byref(sm)); "
            "lsb = pm.value & -pm.value; "
            "k32.SetProcessAffinityMask(h, ctypes.c_size_t(lsb)); "
            "b = lee.detect_parallel_worker_budget(); "
            "print(json.dumps({'affinity_cpus': b.affinity_cpus, 'max_workers': b.max_workers, 'reason': b.reason}))"
        )
        proc = subprocess.run(
            [sys.executable, "-c", probe_code],
            capture_output=True,
            text=True,
            check=True,
            timeout=30,
        )
        payload = __import__("json").loads(proc.stdout.strip().splitlines()[-1])
        self.assertEqual(payload["affinity_cpus"], 1)
        self.assertEqual(payload["max_workers"], 1)
        self.assertEqual(payload["reason"], "single_cpu_affinity")

    @unittest.skipUnless(sys.platform.startswith("linux"), "Linux sched_setaffinity + Qt service bridge check")
    def test_linux_sched_affinity_and_spawn_service_bridge_without_vendor_leak(self) -> None:
        _, cur_avail = lee._detect_cpu_counts()
        if cur_avail >= 2 and hasattr(os, "sched_setaffinity"):
            probe_code = (
                "import json, os, sys; "
                f"sys.path.insert(0, {str(_PREVIEW_DIR)!r}); "
                "import low_end_encoder as lee; "
                "first_cpu = min(os.sched_getaffinity(0)); "
                "os.sched_setaffinity(0, {first_cpu}); "
                "b = lee.detect_parallel_worker_budget(); "
                "b_ov = lee.detect_parallel_worker_budget(max_workers_override=6); "
                "print(json.dumps({'aff': b.affinity_cpus, 'w': b.max_workers, 'r': b.reason, 'ov_w': b_ov.max_workers}))"
            )
            proc = subprocess.run(
                [sys.executable, "-c", probe_code],
                capture_output=True,
                text=True,
                check=True,
                timeout=30,
            )
            payload = __import__("json").loads(proc.stdout.strip().splitlines()[-1])
            self.assertEqual(payload["aff"], 1)
            self.assertEqual(payload["w"], 1)
            self.assertEqual(payload["r"], "single_cpu_affinity")
            self.assertEqual(payload["ov_w"], 1)

        # Fresh-process Linux service bridge check (mirrors spawn_conversion_probe.py with low_end_parallel)
        out_linux = self.root / "linux_bridge_parallel.7ZLAF"
        bridge_code = (
            "import json, multiprocessing, os, sys\n"
            "from pathlib import Path\n"
            f"sys.path.insert(0, {str(_PREVIEW_DIR)!r})\n"
            "from media_services import Cancellation, classic_core, convert_track\n"
            "def main():\n"
            "    core = classic_core()\n"
            "    vendor = str(Path(core.__file__).resolve().parent / 'vendor')\n"
            "    if vendor in sys.path:\n"
            "        raise RuntimeError(f'Legacy vendor path leaked into Linux preview workers: {vendor}')\n"
            "    msgs = []\n"
            "    convert_track(Path(sys.argv[1]), Path(sys.argv[2]), 'Fast', Cancellation(), msgs.append, encoder_backend='v6_standard')\n"
            "    print('LINUX_BRIDGE:' + json.dumps({'msgs_count': len(msgs), 'has_parallel': any('V6 - Standard (8 Threads mode)' in m for m in msgs)}), flush=True)\n"
            "if __name__ == '__main__':\n"
            "    multiprocessing.freeze_support()\n"
            "    main()\n"
        )
        env = os.environ.copy()
        env["TEMP"] = str(self.root)
        env["TMP"] = str(self.root)
        env["TMPDIR"] = str(self.root)
        env["QT_QPA_PLATFORM"] = "offscreen"
        proc2 = subprocess.run(
            [sys.executable, "-c", bridge_code, str(self.multi_chunk_wav), str(out_linux)],
            capture_output=True,
            text=True,
            check=True,
            env=env,
            timeout=120,
        )
        line = [ln for ln in proc2.stdout.splitlines() if ln.startswith("LINUX_BRIDGE:")][-1]
        info = __import__("json").loads(line[len("LINUX_BRIDGE:"):])
        self.assertTrue(info["has_parallel"])
        _, dec_pcm = self.core.decode_7zlaf(str(out_linux))
        self.assertEqual(dec_pcm, self.multi_chunk_pcm)

    def test_worker_initializer_pins_blas_thread_env_and_warns_on_bad_dll(self) -> None:
        probe_code = (
            "import json, os, sys; "
            f"sys.path.insert(0, {str(_PREVIEW_DIR)!r}); "
            "import low_end_encoder as lee; "
            "lee._init_parallel_worker(); "
            "print(json.dumps({k: os.environ.get(k) for k in ("
            "'OMP_NUM_THREADS', 'OPENBLAS_NUM_THREADS', 'MKL_NUM_THREADS', 'NUMEXPR_NUM_THREADS')}))"
        )
        proc = subprocess.run(
            [sys.executable, "-c", probe_code],
            capture_output=True,
            text=True,
            check=True,
            timeout=30,
        )
        env_out = __import__("json").loads(proc.stdout.strip().splitlines()[-1])
        for key, val in env_out.items():
            self.assertEqual(val, "1", key)

        # Simulated broken OpenBLAS shared library emits explicit RuntimeWarning instead of silent pass
        import warnings as _warnings
        fake_libs = self.root / "numpy.libs"
        fake_libs.mkdir(parents=True, exist_ok=True)
        fake_dll = fake_libs / "libscipy_openblas64_mock.dll"
        fake_dll.write_bytes(b"not-a-valid-shared-library")
        prev_env = {k: os.environ.get(k) for k in ("OMP_NUM_THREADS", "OPENBLAS_NUM_THREADS", "MKL_NUM_THREADS", "VECLIB_MAXIMUM_THREADS", "NUMEXPR_NUM_THREADS")}
        try:
            with patch.object(sys, "_MEIPASS", str(self.root), create=True), \
                 patch.object(lee._glob, "glob", side_effect=lambda pat: [str(fake_dll)] if str(fake_libs) in pat else []), \
                 _warnings.catch_warnings(record=True) as caught:
                _warnings.simplefilter("always")
                lee._init_parallel_worker()
            self.assertTrue(
                any(issubclass(w.category, RuntimeWarning) and "OpenBLAS" in str(w.message) for w in caught),
                [str(w.message) for w in caught],
            )
        finally:
            for k, v in prev_env.items():
                if v is None:
                    os.environ.pop(k, None)
                else:
                    os.environ[k] = v

        # Frozen multiprocessing helper unit checks
        self.assertFalse(lee.is_multiprocessing_fork_child(["app.exe"]))
        self.assertTrue(lee.is_multiprocessing_fork_child(["app.exe", "--multiprocessing-fork", "pipe_handle=12"]))
        self.assertTrue(
            lee.is_multiprocessing_fork_child(
                ["app", "-B", "-S", "-I", "-c", "from multiprocessing.resource_tracker import main;main(9)"]
            )
        )
        self.assertFalse(lee.ensure_frozen_multiprocessing_support())

    def _assert_identical_v5_audio_container_excluding_provenance(
        self,
        bytes_a: bytes,
        bytes_b: bytes,
        *,
        expected_backend_a: str,
        expected_backend_b: str,
    ) -> None:
        sec_a = lee.unpack_v5_container_sections(self.core, bytes_a)
        sec_b = lee.unpack_v5_container_sections(self.core, bytes_b)

        self.assertEqual(sec_a["magic"], self.core.MAGIC_V5)
        self.assertEqual(sec_b["magic"], self.core.MAGIC_V5)
        self.assertEqual(sec_a["audio_header_fields"], sec_b["audio_header_fields"])
        self.assertEqual(sec_a["art_len"], sec_b["art_len"])
        self.assertEqual(sec_a["art_bytes_stored"], sec_b["art_bytes_stored"])
        self.assertEqual(
            hashlib.sha256(sec_a["audio_payload"]).hexdigest(),
            hashlib.sha256(sec_b["audio_payload"]).hexdigest(),
        )
        self.assertEqual(sec_a["audio_payload"], sec_b["audio_payload"])

        spec_a = lee.get_encoder_backend_spec(expected_backend_a)
        spec_b = lee.get_encoder_backend_spec(expected_backend_b)
        self.assertEqual(sec_a["tags"].get(lee.ENCODER_TAG_GENERATION), lee.ENCODER_GENERATION_V6)
        self.assertEqual(sec_a["tags"].get(lee.ENCODER_TAG_BACKEND), spec_a.id)
        self.assertEqual(sec_a["tags"].get(lee.ENCODER_TAG_MODE), spec_a.label)
        self.assertEqual(sec_b["tags"].get(lee.ENCODER_TAG_GENERATION), lee.ENCODER_GENERATION_V6)
        self.assertEqual(sec_b["tags"].get(lee.ENCODER_TAG_BACKEND), spec_b.id)
        self.assertEqual(sec_b["tags"].get(lee.ENCODER_TAG_MODE), spec_b.label)

        non_prov_a = {
            k: v for k, v in sec_a["tags"].items() if k not in lee.ENCODER_PROVENANCE_TAG_KEYS
        }
        non_prov_b = {
            k: v for k, v in sec_b["tags"].items() if k not in lee.ENCODER_PROVENANCE_TAG_KEYS
        }
        self.assertEqual(non_prov_a, non_prov_b)

    def test_bit_exact_equivalence_with_single_worker_and_legacy_decoders(self) -> None:
        """Multi-chunk parallel encoding must produce bit-for-bit identical encoded audio payloads
        to single-worker Potato (differing only in stored V6 mode provenance tags), identical full
        containers across worker counts for the same V6 mode, and decode losslessly under C/Python.
        """
        for profile in ("Fast", "Aggressive", "Insane"):
            with self.subTest(profile=profile):
                out_single = self.root / f"single_{profile}.7ZLAF"
                out_parallel_1w = self.root / f"parallel_1w_{profile}.7ZLAF"
                out_parallel = self.root / f"parallel_{profile}.7ZLAF"

                res_s = lee.encode_audio_to_7zlaf_v5_low_end(
                    self.core,
                    str(self.multi_chunk_wav),
                    str(out_single),
                    profile,
                )
                res_p1 = lee.encode_audio_to_7zlaf_v5_low_end_parallel(
                    self.core,
                    str(self.multi_chunk_wav),
                    str(out_parallel_1w),
                    profile,
                    max_workers=1,
                )
                res_p = lee.encode_audio_to_7zlaf_v5_low_end_parallel(
                    self.core,
                    str(self.multi_chunk_wav),
                    str(out_parallel),
                    profile,
                    max_workers=3,
                )

                self.assertEqual(res_s["backend"], "v6_potato")
                self.assertEqual(res_p1["backend"], "v6_standard")
                self.assertEqual(res_p["backend"], "v6_standard")
                self.assertFalse(res_p1["used_process_pool"])
                self.assertTrue(res_p["used_process_pool"])
                self.assertEqual(res_p["effective_workers"], 3)
                self.assertTrue(res_s["lossless_ok"])
                self.assertTrue(res_p1["lossless_ok"])
                self.assertTrue(res_p["lossless_ok"])

                bytes_single = out_single.read_bytes()
                bytes_parallel_1w = out_parallel_1w.read_bytes()
                bytes_parallel = out_parallel.read_bytes()
                self.assertEqual(
                    hashlib.sha256(bytes_parallel).hexdigest(),
                    hashlib.sha256(bytes_parallel_1w).hexdigest(),
                    f"Same-mode V6 Standard 3-worker container differed from 1-worker container on {profile}",
                )
                self._assert_identical_v5_audio_container_excluding_provenance(
                    bytes_single,
                    bytes_parallel,
                    expected_backend_a="v6_potato",
                    expected_backend_b="v6_standard",
                )

                meta_c, pcm_c = self.core.decode_7zlaf(str(out_parallel))
                self.assertEqual(pcm_c, self.multi_chunk_pcm)
                self.assertEqual(meta_c["num_frames"], self.multi_chunk_frames)
                self.assertEqual(meta_c["version"], 5)
                self.assertIn("V6 - Standard (8 Threads mode)", meta_c["mode_label"])
                self.assertNotIn("v5", meta_c["mode_label"].lower())

                with patch.object(self.core, "_FAST_LIB", None):
                    meta_py, pcm_py = self.core.decode_7zlaf(str(out_parallel))
                self.assertEqual(pcm_py, self.multi_chunk_pcm)
                self.assertEqual(meta_py["num_frames"], self.multi_chunk_frames)
                self.assertEqual(meta_py["version"], 5)
                self.assertIn("V6 - Standard (8 Threads mode)", meta_py["mode_label"])
                self.assertTrue(meta_py["mode_label"].endswith("[Python-Slow]"))
                self.assertNotIn("v5", meta_py["mode_label"].lower())

    def test_lossless_8_16_24_32bit_multichannel_tags_artwork_and_byte_planes(self) -> None:
        # 1) 8-bit unsigned mono WAV (single-chunk fast path)
        wav8 = self.root / "mono8.wav"
        pcm8 = bytes(((i * 41 + (i // 128) * 19) & 0xFF) for i in range(9000))
        write_wav_pcm(wav8, pcm8, channels=1, sample_width=1, sample_rate=22050)

        # 2) 24-bit signed stereo multi-chunk FLAC with metadata + PNG cover art
        flac24 = self.root / "stereo24_multi.flac"
        frames24 = lee.STREAM_FRAMES_PER_CHUNK + 24000  # 2 chunks
        idx24 = np.arange(frames24, dtype=np.float64)
        s24 = np.empty((frames24, 2), dtype=np.int32)
        s24[:, 0] = np.clip(
            np.rint(3_200_000.0 * np.sin(2.0 * np.pi * 330.0 * idx24 / 48000.0))
            + (((np.arange(frames24, dtype=np.int64) * 65537) % 8192) - 4096),
            -8388608,
            8388607,
        ).astype(np.int32)
        s24[0, 0], s24[1, 0] = -8388608, 8388607
        s24[:, 1] = np.clip(
            (s24[:, 0] * 3) // 4 + (((np.arange(frames24, dtype=np.int64) * 7919) % 4096) - 2048),
            -8388608,
            8388607,
        ).astype(np.int32)
        self.core.sf.write(str(flac24), s24 << 8, 48000, subtype="PCM_24")
        art_buf = io.BytesIO()
        self.core.Image.new("RGB", (20, 20), "teal").save(art_buf, format="PNG")
        art_png = art_buf.getvalue()
        self.core.write_tags_art_to_file(
            str(flac24),
            {"title": "Parallel 24-Bit", "artist": "Studio", "album": "Verification"},
            art_png,
        )
        _, expected_pcm24 = self.core.decode_any_audio(str(flac24))

        # 3) 32-bit signed 4-channel (quad) multi-chunk WAV with extreme int32 values
        wav32_4ch = self.root / "quad32_multi.wav"
        frames32 = lee.STREAM_FRAMES_PER_CHUNK + 8192
        idx32 = np.arange(frames32, dtype=np.int64)
        ch0 = np.clip((idx32 * 524287) % (1 << 31) - (1 << 30), -(1 << 31), (1 << 31) - 1).astype("<i4")
        ch0[0], ch0[1] = -(1 << 31), (1 << 31) - 1
        ch1 = (ch0 // 2).astype("<i4")
        ch2 = (-ch0 // 3).astype("<i4")
        ch3 = ((idx32 * 99991) % 131072 - 65536).astype("<i4")
        pcm32_4ch = np.column_stack((ch0, ch1, ch2, ch3)).astype("<i4").tobytes()
        write_wav_pcm(wav32_4ch, pcm32_4ch, channels=4, sample_width=4, sample_rate=48000)

        # 4) Stepped/silence-heavy 16-bit WAV that exercises the Byte-Planes candidate path
        wav_bp = self.root / "stepped_bp.wav"
        bp_vals = np.zeros((20000, 2), dtype="<i2")
        bp_vals[::256, 0] = 256
        bp_vals[::512, 1] = -256
        pcm_bp = bp_vals.tobytes()
        write_wav_pcm(wav_bp, pcm_bp, channels=2, sample_width=2, sample_rate=44100)

        cases = [
            ("mono8", wav8, pcm8, "Fast", 1, 1, 22050, {}, b"", False),
            (
                "stereo24",
                flac24,
                expected_pcm24,
                "Aggressive",
                2,
                3,
                48000,
                {"title": "Parallel 24-Bit", "artist": "Studio", "album": "Verification"},
                art_png,
                True,
            ),
            ("quad32", wav32_4ch, pcm32_4ch, "Fast", 4, 4, 48000, {}, b"", True),
            ("stepped_bp", wav_bp, pcm_bp, "Fast", 2, 2, 44100, {}, b"", False),
        ]

        for name, src, exp_pcm, prof, exp_ch, exp_sw, exp_sr, tags, art, expect_pool in cases:
            with self.subTest(case=name):
                out = self.root / f"{name}.7ZLAF"
                res = lee.encode_audio_to_7zlaf_v5_for_backend(
                    "low_end_parallel",
                    self.core,
                    str(src),
                    str(out),
                    prof,
                    tags=tags,
                    art_bytes=art,
                    max_workers=2,
                )
                self.assertEqual(res["used_process_pool"], expect_pool)
                self.assertEqual(out.read_bytes()[:6], self.core.MAGIC_V5)

                meta_c, dec_c = self.core.decode_7zlaf(str(out))
                self.assertEqual(dec_c, exp_pcm)
                self.assertEqual(
                    (meta_c["channels"], meta_c["sample_width"], meta_c["sample_rate"]),
                    (exp_ch, exp_sw, exp_sr),
                )
                with patch.object(self.core, "_FAST_LIB", None):
                    _, dec_py = self.core.decode_7zlaf(str(out))
                self.assertEqual(dec_py, exp_pcm)

                if art:
                    tags_r, art_r = read_v5_metadata(out, self.cancel, lambda _: None)
                    self.assertEqual(tags_r["title"], "Parallel 24-Bit")
                    with self.core.Image.open(io.BytesIO(art)) as exp_img, self.core.Image.open(io.BytesIO(art_r)) as got_img:
                        self.assertEqual(got_img.size, exp_img.size)
                        self.assertEqual(got_img.convert("RGBA").tobytes(), exp_img.convert("RGBA").tobytes())

    def test_short_clip_and_single_worker_budget_avoid_process_pool(self) -> None:
        short_wav = self.root / "short_clip.wav"
        short_pcm = build_synthetic_stereo_16bit_pcm(16384, seed=7)
        write_wav_pcm(short_wav, short_pcm, channels=2, sample_width=2, sample_rate=44100)

        with patch.object(
            concurrent.futures,
            "ProcessPoolExecutor",
            side_effect=AssertionError("Single-chunk clip must not spawn ProcessPoolExecutor"),
        ):
            out_short = self.root / "short.7ZLAF"
            res_short = lee.encode_audio_to_7zlaf_v5_low_end_parallel(
                self.core, str(short_wav), str(out_short), "Fast", max_workers=4
            )
            self.assertFalse(res_short["used_process_pool"])
            _, dec_short = self.core.decode_7zlaf(str(out_short))
            self.assertEqual(dec_short, short_pcm)

            out_1w = self.root / "multi_1w.7ZLAF"
            res_1w = lee.encode_audio_to_7zlaf_v5_low_end_parallel(
                self.core, str(self.multi_chunk_wav), str(out_1w), "Fast", max_workers=1
            )
            self.assertFalse(res_1w["used_process_pool"])
            self.assertEqual(res_1w["effective_workers"], 1)
            _, dec_1w = self.core.decode_7zlaf(str(out_1w))
            self.assertEqual(dec_1w, self.multi_chunk_pcm)

    def test_media_services_convert_track_and_folder_support_v6_modes_and_legacy_aliases(self) -> None:
        # 1) Default convert_track (omitting encoder_backend) uses v6_standard + auto worker budget
        out_default = self.root / "service_default_parallel.7ZLAF"
        default_msgs: list[str] = []
        observed_backends: list[str | None] = []
        real_detect = lee.detect_parallel_worker_budget

        def spy_budget(*args, **kwargs):
            observed_backends.append(kwargs.get("backend"))
            return real_detect(*args, **kwargs)

        with patch.object(lee, "detect_parallel_worker_budget", side_effect=spy_budget), patch.object(
            self.core,
            "encode_audio_to_7zlaf_v5",
            side_effect=AssertionError("classic encoder must not run on default V6 backend"),
        ):
            convert_track(
                self.multi_chunk_wav,
                out_default,
                "Fast",
                self.cancel,
                default_msgs.append,
            )
        self.assertTrue(out_default.exists())
        self.assertIn("v6_standard", observed_backends)
        self.assertTrue(any("V6 - Standard (8 Threads mode)" in m for m in default_msgs), default_msgs[:5])
        self.assertEqual(self.core.decode_7zlaf(str(out_default))[1], self.multi_chunk_pcm)

        # 2) V6 Potato retains single-worker Low-End Compatible algorithm and NEVER invokes classic or ProcessPoolExecutor
        short_wav = self.root / "short_classic_in.wav"
        short_pcm = build_synthetic_stereo_16bit_pcm(8192, seed=21)
        write_wav_pcm(short_wav, short_pcm, channels=2, sample_width=2, sample_rate=44100)
        out_potato = self.root / "service_v6_potato.7ZLAF"
        potato_msgs: list[str] = []
        with patch.object(
            self.core,
            "encode_audio_to_7zlaf_v5",
            side_effect=AssertionError("V6 Potato must never invoke classic encoder"),
        ), patch.object(
            concurrent.futures,
            "ProcessPoolExecutor",
            side_effect=AssertionError("V6 Potato must never spawn ProcessPoolExecutor"),
        ):
            convert_track(
                short_wav,
                out_potato,
                "Fast",
                self.cancel,
                potato_msgs.append,
                encoder_backend="v6_potato",
            )
        self.assertTrue(any("V6 - Potato (1 Thread Mode)" in m for m in potato_msgs), potato_msgs[:5])
        self.assertEqual(self.core.decode_7zlaf(str(out_potato))[1], short_pcm)

        # 3) Explicit classic backend remains preserved without calling V6/low_end family
        out_classic = self.root / "service_explicit_classic.7ZLAF"
        with patch(
            "media_services.encode_audio_to_7zlaf_v5_low_end",
            side_effect=AssertionError("low_end family must not run when classic is explicitly selected"),
        ), patch.object(self.core.os, "cpu_count", return_value=2):
            convert_track(
                short_wav,
                out_classic,
                "Fast",
                self.cancel,
                lambda _: None,
                encoder_backend="classic",
            )
        self.assertEqual(self.core.decode_7zlaf(str(out_classic))[1], short_pcm)

        # 4) Legacy low_end_parallel alias + V6 High / V6 Experimental dispatch cleanly
        out_file = self.root / "service_parallel.7ZLAF"
        msgs: list[str] = []
        convert_track(
            self.multi_chunk_wav,
            out_file,
            "Fast",
            self.cancel,
            msgs.append,
            encoder_backend="low_end_parallel",
        )
        self.assertTrue(out_file.exists())
        self.assertTrue(any("V6 - Standard (8 Threads mode)" in m for m in msgs), msgs[:5])
        _, dec_pcm = self.core.decode_7zlaf(str(out_file))
        self.assertEqual(dec_pcm, self.multi_chunk_pcm)

        for v6_mode, expected_lbl in (
            ("v6_high", "V6 - High (1/2 CPU Mode)"),
            ("v6_experimental", "V6 - Experimental (ALL THE THREADS)"),
        ):
            out_m = self.root / f"service_{v6_mode}.7ZLAF"
            m_msgs: list[str] = []
            convert_track(
                short_wav,
                out_m,
                "Fast",
                self.cancel,
                m_msgs.append,
                encoder_backend=v6_mode,
            )
            self.assertTrue(any(expected_lbl in m for m in m_msgs), m_msgs[:5])
            self.assertEqual(self.core.decode_7zlaf(str(out_m))[1], short_pcm)

        # Batch folder conversion with v6_standard
        src_batch = self.root / "batch_in"
        out_batch = self.root / "batch_out"
        src_batch.mkdir()
        p1 = build_synthetic_stereo_16bit_pcm(8192, seed=11)
        p2 = build_synthetic_stereo_16bit_pcm(8192, seed=12)
        write_wav_pcm(src_batch / "a.wav", p1, channels=2, sample_width=2, sample_rate=44100)
        write_wav_pcm(src_batch / "b.wav", p2, channels=2, sample_width=2, sample_rate=44100)
        convert_folder(
            src_batch,
            out_batch,
            "Fast",
            False,
            self.cancel,
            lambda _: None,
            encoder_backend="v6_standard",
        )
        self.assertEqual(self.core.decode_7zlaf(str(out_batch / "a.7ZLAF"))[1], p1)
        self.assertEqual(self.core.decode_7zlaf(str(out_batch / "b.7ZLAF"))[1], p2)

    def test_windows_and_linux_studio_player_v6_pipeline_and_beta6_preservation(self) -> None:
        import ast

        repo_root = _PREVIEW_DIR.parent
        win_player = repo_root / "windows" / "src" / "7zlaf_player.py"
        lin_player = repo_root / "linux" / "7ZLAF_Studio_Portable" / "7zlaf_player.py"

        for platform_path in (win_player, lin_player):
            src_text = platform_path.read_text(encoding="utf-8")
            tree = ast.parse(src_text, filename=str(platform_path))
            self.assertIn("7ZLAF-Studio/0.0.6.0-rc1", src_text, str(platform_path))
            self.assertIn("def encode_audio_with_backend(", src_text, str(platform_path))
            self.assertIn("def run_studio_encoder_benchmark(", src_text, str(platform_path))
            self.assertIn("def list_audio_output_devices(", src_text, str(platform_path))
            self.assertIn("def _bootstrap_shared_v6_encoder(", src_text, str(platform_path))
            class_names = {n.name for n in ast.walk(tree) if isinstance(n, ast.ClassDef)}
            self.assertTrue(
                class_names.isdisjoint(
                    {"SevenZLAFStudioApp", "OnlineLookupDialog", "SpectrumVisualizer", "VerboseTerminalDock", "AeroGPURenderer"}
                ),
                str(platform_path),
            )
            self.assertNotIn("import tkinter", src_text, str(platform_path))
            self.assertNotIn("from tkinter", src_text, str(platform_path))

        # Exercise loaded platform player's encode_audio_with_backend across V6 + Classic modes
        clip_wav = self.root / "studio_clip.wav"
        clip_pcm = build_synthetic_stereo_16bit_pcm(12288, seed=77)
        write_wav_pcm(clip_wav, clip_pcm, channels=2, sample_width=2, sample_rate=44100)
        art_buf = io.BytesIO()
        self.core.Image.new("RGB", (16, 16), "navy").save(art_buf, format="PNG")
        art_png = art_buf.getvalue()
        tags = {"title": "Studio V6 Track", "artist": "7ZLAF", "album": "Beta6"}

        # V6 modes enforce profile gating (stored Insane -> effective Fast) while preserving tags/art & lossless PCM
        for mode_id in ("v6_potato", "v6_standard", "v6_high", "v6_experimental"):
            out_z7 = self.root / f"studio_{mode_id}.7ZLAF"
            res = self.core.encode_audio_with_backend(
                str(clip_wav),
                str(out_z7),
                "Insane v5 (Archival Maximum — Slow)",
                encoder_backend=mode_id,
                respect_ui_profile_gating=True,
                tags=tags,
                art_bytes=art_png,
                max_workers=1 if mode_id == "v6_potato" else 2,
            )
            self.assertEqual(res["backend"], mode_id)
            self.assertEqual(res["profile"], "Fast")
            self.assertTrue(res["lossless_ok"])
            self.assertEqual(self.core.decode_7zlaf(str(out_z7))[1], clip_pcm)
            got_tags, got_art = read_v5_metadata(out_z7, self.cancel, lambda _: None)
            self.assertEqual(got_tags["title"], "Studio V6 Track")
            self.assertTrue(len(got_art) > 0)

        # Classic mode honors explicit profile selection and bare encode_audio_to_7zlaf_v5 stays pure classic
        out_cls = self.root / "studio_classic.7ZLAF"
        with patch.object(self.core.os, "cpu_count", return_value=2):
            res_cls = self.core.encode_audio_with_backend(
                str(clip_wav),
                str(out_cls),
                "Fast v5 (Quickest, Still Beats FLAC)",
                encoder_backend="classic",
                tags=tags,
                art_bytes=art_png,
            )
        self.assertTrue(res_cls["lossless_ok"])
        self.assertEqual(self.core.decode_7zlaf(str(out_cls))[1], clip_pcm)

    def test_cancellation_cleans_up_workers_shared_memory_and_partial_outputs(self) -> None:
        # Build a 6-chunk WAV so workers are actively busy during Stage 1 and Stage 2
        big_wav = self.root / "cancel_fixture.wav"
        big_pcm = build_synthetic_stereo_16bit_pcm(lee.STREAM_FRAMES_PER_CHUNK * 5 + 32768, seed=303)
        write_wav_pcm(big_wav, big_pcm, channels=2, sample_width=2, sample_rate=44100)

        created_shms: list[str] = []
        created_pools: list[concurrent.futures.ProcessPoolExecutor] = []
        real_shm = mp_shm.SharedMemory
        real_ppe = concurrent.futures.ProcessPoolExecutor

        def tracking_shm(*args, **kwargs):
            blk = real_shm(*args, **kwargs)
            if kwargs.get("create"):
                created_shms.append(blk.name)
            return blk

        def tracking_ppe(*args, **kwargs):
            pool = real_ppe(*args, **kwargs)
            created_pools.append(pool)
            return pool

        # 1) Cancel during Stage 1 multi-process LPC+LMS
        cancel_s1 = Cancellation()
        out_s1 = self.root / "cancelled_stage1.7ZLAF"

        def on_prog_s1(msg: str) -> None:
            if "Stage 1/3" in msg:
                cancel_s1.cancel()

        with patch.object(lee._mp_shm, "SharedMemory", side_effect=tracking_shm), \
             patch.object(concurrent.futures, "ProcessPoolExecutor", side_effect=tracking_ppe):
            with self.assertRaises(OperationCancelled):
                convert_track(
                    big_wav,
                    out_s1,
                    "Aggressive",
                    cancel_s1,
                    on_prog_s1,
                    encoder_backend="low_end_parallel",
                )

        self.assertFalse(out_s1.exists())
        self.assertFalse(any(self.root.glob(".7zlaf-*")))
        for pool in created_pools:
            for proc in (getattr(pool, "_processes", None) or {}).values():
                if proc is not None:
                    self.assertFalse(proc.is_alive(), f"Orphan worker PID {proc.pid} still alive after Stage 1 cancel")

        # 2) Cancel during Stage 2 after SharedMemory allocation
        created_shms.clear()
        created_pools.clear()
        cancel_s2 = Cancellation()
        out_s2 = self.root / "cancelled_stage2.7ZLAF"

        def on_prog_s2(msg: str) -> None:
            if "Stage 2/3" in msg:
                cancel_s2.cancel()

        with patch.object(lee._mp_shm, "SharedMemory", side_effect=tracking_shm), \
             patch.object(concurrent.futures, "ProcessPoolExecutor", side_effect=tracking_ppe):
            with self.assertRaises(OperationCancelled):
                convert_track(
                    big_wav,
                    out_s2,
                    "Aggressive",
                    cancel_s2,
                    on_prog_s2,
                    encoder_backend="low_end_parallel",
                )

        self.assertFalse(out_s2.exists())
        self.assertFalse(any(self.root.glob(".7zlaf-*")))
        self.assertGreaterEqual(len(created_shms), 1, "Expected SharedMemory segment prior to Stage 2 cancel")
        for shm_name in created_shms:
            with self.assertRaises(FileNotFoundError):
                leaked = real_shm(name=shm_name, create=False)
                leaked.close()
        for pool in created_pools:
            for proc in (getattr(pool, "_processes", None) or {}).values():
                if proc is not None:
                    self.assertFalse(proc.is_alive(), f"Orphan worker PID {proc.pid} still alive after Stage 2 cancel")

    def test_explicit_failures_never_silently_fallback_or_leave_outputs(self) -> None:
        # 1) Truncated WAV fails explicitly and never invokes classic encoder
        trunc_wav = self.root / "truncated.wav"
        with open(trunc_wav, "wb") as fp:
            hdr = struct.pack(
                "<4sI4s4sIHHIIHH4sI",
                b"RIFF",
                36 + 4000,
                b"WAVE",
                b"fmt ",
                16,
                1,
                2,
                44100,
                176400,
                4,
                16,
                b"data",
                4000,
            )
            fp.write(hdr + b"\x00" * 400)

        out_trunc = self.root / "trunc.7ZLAF"
        with patch.object(
            self.core,
            "encode_audio_to_7zlaf_v5",
            side_effect=AssertionError("Must never fall back to classic on error"),
        ):
            with self.assertRaisesRegex(ValueError, "Truncated WAV"):
                lee.encode_audio_to_7zlaf_v5_low_end_parallel(
                    self.core, str(trunc_wav), str(out_trunc), "Fast", max_workers=2
                )
        self.assertFalse(out_trunc.exists())

        # 2) Zero-frame WAV fails explicitly
        zero_wav = self.root / "empty.wav"
        write_wav_pcm(zero_wav, b"", channels=2, sample_width=2, sample_rate=44100)
        out_zero = self.root / "empty.7ZLAF"
        with self.assertRaisesRegex(ValueError, r"0 (frames|audio bytes)"):
            lee.encode_audio_to_7zlaf_v5_low_end_parallel(
                self.core, str(zero_wav), str(out_zero), "Fast", max_workers=2
            )
        self.assertFalse(out_zero.exists())

        # 3) Stage 3 SHA-256 verification failure deletes output and raises RuntimeError
        out_corrupt = self.root / "verify_fail.7ZLAF"
        with patch.object(lee, "_verify_decoded_sha256", return_value=False):
            with self.assertRaisesRegex(RuntimeError, "SHA-256 verification failed"):
                lee.encode_audio_to_7zlaf_v5_low_end_parallel(
                    self.core, str(self.multi_chunk_wav), str(out_corrupt), "Fast", max_workers=2
                )
        self.assertFalse(out_corrupt.exists())

        # 4) Unknown profile raises ValueError explicitly
        with self.assertRaisesRegex(ValueError, "Unknown compression profile"):
            lee.encode_audio_to_7zlaf_v5_low_end_parallel(
                self.core, str(self.multi_chunk_wav), str(self.root / "bad_prof.7ZLAF"), "UltraTurbo"
            )

        # 5) Passing max_workers != 1 to single-worker low_end raises ValueError explicitly
        with self.assertRaisesRegex(ValueError, "requires max_workers=1"):
            lee.encode_audio_to_7zlaf_v5_low_end(
                self.core,
                str(self.multi_chunk_wav),
                str(self.root / "bad_workers.7ZLAF"),
                "Fast",
                max_workers=4,
            )

        # 6) Classic dispatch via encode_audio_to_7zlaf_v5_for_backend resolves short profile names
        short_wav = self.root / "classic_short.wav"
        short_pcm = build_synthetic_stereo_16bit_pcm(4096, seed=91)
        write_wav_pcm(short_wav, short_pcm, channels=2, sample_width=2, sample_rate=44100)
        out_classic = self.root / "classic_short.7ZLAF"
        with patch.object(self.core.os, "cpu_count", return_value=2):
            res_cls = lee.encode_audio_to_7zlaf_v5_for_backend(
                "classic", self.core, str(short_wav), str(out_classic), "Fast"
            )
        self.assertTrue(res_cls["lossless_ok"])
        self.assertEqual(self.core.decode_7zlaf(str(out_classic))[1], short_pcm)

        # 7) Parent BLAS env vars are restored cleanly after parallel pool shutdown
        prev_ob = os.environ.get("OPENBLAS_NUM_THREADS")
        os.environ["OPENBLAS_NUM_THREADS"] = "6"
        try:
            out_env = self.root / "env_restore.7ZLAF"
            lee.encode_audio_to_7zlaf_v5_low_end_parallel(
                self.core, str(self.multi_chunk_wav), str(out_env), "Fast", max_workers=2
            )
            self.assertEqual(os.environ.get("OPENBLAS_NUM_THREADS"), "6")
        finally:
            if prev_ob is None:
                os.environ.pop("OPENBLAS_NUM_THREADS", None)
            else:
                os.environ["OPENBLAS_NUM_THREADS"] = prev_ob

    def test_multicore_parallel_speedup_on_representative_synthetic_track(self) -> None:
        budget = lee.detect_parallel_worker_budget()
        if budget.max_workers < 3:
            self.skipTest(f"Host worker budget ({budget.max_workers}) too small for multi-core speedup assertion")

        # 8 chunks = 2,097,152 stereo frames (~47.55 seconds @ 44.1 kHz, 8.0 MiB raw PCM)
        perf_frames = lee.STREAM_FRAMES_PER_CHUNK * 8
        perf_pcm = build_synthetic_stereo_16bit_pcm(perf_frames, seed=8080)
        perf_wav = self.root / "perf_8chunk.wav"
        write_wav_pcm(perf_wav, perf_pcm, channels=2, sample_width=2, sample_rate=44100)

        out_1w = self.root / "perf_1w.7ZLAF"
        out_par = self.root / "perf_par.7ZLAF"

        t0 = time.perf_counter()
        res_1w = lee.encode_audio_to_7zlaf_v5_low_end(
            self.core, str(perf_wav), str(out_1w), "Aggressive"
        )
        wall_1w = time.perf_counter() - t0

        workers = min(4, budget.max_workers)
        t1 = time.perf_counter()
        res_par = lee.encode_audio_to_7zlaf_v5_low_end_parallel(
            self.core, str(perf_wav), str(out_par), "Aggressive", max_workers=workers
        )
        wall_par = time.perf_counter() - t1

        self.assertTrue(res_1w["lossless_ok"])
        self.assertTrue(res_par["lossless_ok"])
        self.assertTrue(res_par["used_process_pool"])
        self._assert_identical_v5_audio_container_excluding_provenance(
            out_1w.read_bytes(),
            out_par.read_bytes(),
            expected_backend_a="v6_potato",
            expected_backend_b="v6_standard",
        )
        self.assertEqual(self.core.decode_7zlaf(str(out_par))[1], perf_pcm)
        self.assertLess(
            wall_par,
            wall_1w * 0.85,
            f"Expected multi-core speedup (workers={workers}), got 1w={wall_1w:.2f}s vs par={wall_par:.2f}s",
        )

    @unittest.skipUnless(
        sys.platform == "win32" or sys.platform.startswith("linux"),
        "Packaged PyInstaller spawned worker verification (Windows & Linux)",
    )
    def test_pyinstaller_frozen_parallel_roundtrip_no_gui_recursion(self) -> None:
        try:
            import PyInstaller  # noqa: F401
        except ImportError:
            self.skipTest("PyInstaller not installed in current Python environment")

        budget = lee.detect_parallel_worker_budget()
        if budget.max_workers < 2:
            self.skipTest("Host worker budget < 2; cannot exercise spawned frozen worker processes")

        pyi_root = self.root / "pyi_frozen_verify"
        pyi_root.mkdir(parents=True, exist_ok=True)
        entry_py = pyi_root / "frozen_qt_preview_probe.py"

        # Mirrors qt_preview.py's exact structure: top-level PySide6 + low_end_encoder + media_services
        # imports, Linux prepare_wayland() inside main(), and multiprocessing.freeze_support() at
        # bottom __main__, proving zero GUI recursion in spawned frozen workers and resource_tracker.
        entry_py.write_text(
            "import json\n"
            "import multiprocessing\n"
            "import os\n"
            "from pathlib import Path\n"
            "import socket\n"
            "import sys\n"
            "os.environ.setdefault('QT_QPA_PLATFORM', 'offscreen')\n"
            "from PySide6.QtWidgets import QApplication\n"
            "from low_end_encoder import (\n"
            "    ENCODER_BACKEND_LOW_END_PARALLEL,\n"
            "    encode_audio_to_7zlaf_v5_low_end_parallel,\n"
            ")\n"
            "from media_services import Cancellation, classic_core, convert_track\n"
            "\n"
            "def main() -> int:\n"
            "    if sys.platform.startswith('linux'):\n"
            "        from linux_runtime import prepare_wayland\n"
            "        wl_a, wl_b = socket.socketpair(socket.AF_UNIX, socket.SOCK_STREAM)\n"
            "        try:\n"
            "            os.environ['WAYLAND_SOCKET'] = str(wl_a.fileno())\n"
            "            prepare_wayland()\n"
            "        finally:\n"
            "            os.environ.pop('WAYLAND_SOCKET', None)\n"
            "            wl_a.close()\n"
            "            wl_b.close()\n"
            "        os.environ['QT_QPA_PLATFORM'] = 'offscreen'\n"
            "    marker_path = Path(sys.argv[1])\n"
            "    src_wav = Path(sys.argv[2])\n"
            "    out_svc = Path(sys.argv[3])\n"
            "    out_dir = Path(sys.argv[4])\n"
            "    result_json = Path(sys.argv[5])\n"
            "    with open(marker_path, 'a', encoding='utf-8') as fp:\n"
            "        fp.write(f'{os.getpid()}\\n')\n"
            "    app = QApplication(sys.argv[:1])\n"
            "    msgs = []\n"
            "    convert_track(src_wav, out_svc, 'Fast', Cancellation(), msgs.append, encoder_backend=ENCODER_BACKEND_LOW_END_PARALLEL)\n"
            "    core = classic_core()\n"
            "    direct = encode_audio_to_7zlaf_v5_low_end_parallel(core, str(src_wav), str(out_dir), 'Fast', max_workers=2)\n"
            "    app.quit()\n"
            "    result_json.write_text(json.dumps({\n"
            "        'frozen': bool(getattr(sys, 'frozen', False)),\n"
            "        'used_process_pool': bool(direct['used_process_pool']),\n"
            "        'effective_workers': int(direct['effective_workers']),\n"
            "        'lossless_ok': bool(direct['lossless_ok']),\n"
            "        'tkinter_loaded': ('tkinter' in sys.modules or '_tkinter' in sys.modules),\n"
            "        'classic_ui_attrs': [n for n in ('SevenZLAFStudioApp', 'OnlineLookupDialog', 'SpectrumVisualizer', 'VerboseTerminalDock', 'AeroGPURenderer', 'tk', 'ttk', 'ImageTk') if hasattr(core, n)],\n"
            "        'msgs_head': msgs[:4],\n"
            "    }), encoding='utf-8')\n"
            "    return 0\n"
            "\n"
            "if __name__ == '__main__':\n"
            "    multiprocessing.freeze_support()\n"
            "    sys.exit(main())\n",
            encoding="utf-8",
        )

        repo_root = _PREVIEW_DIR.parent
        is_win = sys.platform == "win32"
        platform_src = (
            repo_root / "windows" / "src"
            if is_win
            else repo_root / "linux" / "7ZLAF_Studio_Portable"
        )
        fast_bin = None
        if is_win:
            cand = repo_root / "windows" / "build" / "native-codec" / "_7zlaf_fast.dll"
            if cand.is_file():
                fast_bin = cand
        else:
            for cand in (
                platform_src / "libs" / "_7zlaf_fast.so",
                platform_src / "_7zlaf_fast.so",
                Path.home() / ".cache" / "7zlaf-ui-upgrade" / "native-codec" / "_7zlaf_fast.so",
            ):
                if cand.is_file():
                    fast_bin = cand
                    break
        add_bin_sep = ";" if is_win else ":"

        cmd = [
            sys.executable,
            "-m",
            "PyInstaller",
            "--noconfirm",
            "--clean",
            "--onedir",
            "--windowed",
            "--name",
            "FrozenPreviewParallelProbe",
            "--paths",
            str(_PREVIEW_DIR),
            "--paths",
            str(platform_src),
            "--hidden-import",
            "7zlaf_player",
            "--hidden-import",
            "linux_runtime",
            "--distpath",
            str(pyi_root / "dist"),
            "--workpath",
            str(pyi_root / "work"),
            "--specpath",
            str(pyi_root / "spec"),
        ]
        if not is_win and (platform_src / "libs").is_dir():
            cmd.extend(["--add-data", f"{platform_src / 'libs'}{add_bin_sep}libs"])
            cmd.extend(["--collect-all", "sounddevice"])
        if fast_bin is not None and fast_bin.is_file():
            cmd.extend(["--add-binary", f"{fast_bin}{add_bin_sep}libs"])
        for excl in (
            "PySide6.QtWebEngineCore",
            "PySide6.QtWebEngineWidgets",
            "PySide6.QtQuick",
            "PySide6.QtQuick3D",
            "PySide6.QtQml",
            "PySide6.QtPdf",
            "PySide6.QtCharts",
            "PySide6.QtDataVisualization",
            "PySide6.QtGraphs",
            "PySide6.QtMultimedia",
            "moderngl",
            "glcontext",
        ):
            cmd.extend(["--exclude-module", excl])
        cmd.append(str(entry_py))

        env = os.environ.copy()
        env["TEMP"] = str(pyi_root)
        env["TMP"] = str(pyi_root)
        env["TMPDIR"] = str(pyi_root)
        env["PYINSTALLER_CONFIG_DIR"] = str(pyi_root / "pyi_cfg")
        env["QT_QPA_PLATFORM"] = "offscreen"

        build_proc = subprocess.run(cmd, capture_output=True, text=True, env=env, timeout=240)
        self.assertEqual(
            build_proc.returncode,
            0,
            f"PyInstaller build failed:\nSTDOUT:\n{build_proc.stdout[-1500:]}\nSTDERR:\n{build_proc.stderr[-1500:]}",
        )

        exe_name = "FrozenPreviewParallelProbe.exe" if is_win else "FrozenPreviewParallelProbe"
        exe_path = pyi_root / "dist" / "FrozenPreviewParallelProbe" / exe_name
        self.assertTrue(exe_path.is_file(), f"Missing frozen executable: {exe_path}")
        if not is_win:
            ld_dirs = [
                str(exe_path.parent / "_internal" / "libs"),
                str(platform_src / "libs"),
            ]
            if env.get("LD_LIBRARY_PATH"):
                ld_dirs.append(env["LD_LIBRARY_PATH"])
            env["LD_LIBRARY_PATH"] = ":".join(ld_dirs)

        marker_file = pyi_root / "gui_main_entries.txt"
        out_svc = pyi_root / "frozen_service.7ZLAF"
        out_direct = pyi_root / "frozen_direct.7ZLAF"
        result_json = pyi_root / "frozen_result.json"

        run_proc = subprocess.run(
            [
                str(exe_path),
                str(marker_file),
                str(self.multi_chunk_wav),
                str(out_svc),
                str(out_direct),
                str(result_json),
            ],
            capture_output=True,
            text=True,
            env=env,
            timeout=180,
        )
        self.assertEqual(
            run_proc.returncode,
            0,
            f"Frozen exe failed (rc={run_proc.returncode}):\nSTDOUT:\n{run_proc.stdout}\nSTDERR:\n{run_proc.stderr}",
        )

        # Prove GUI main() ran ONCE (zero worker GUI recursion!)
        gui_pids = [ln.strip() for ln in marker_file.read_text(encoding="utf-8").splitlines() if ln.strip()]
        self.assertEqual(len(gui_pids), 1, f"GUI recursion detected in frozen workers! PIDs: {gui_pids}")

        telemetry = __import__("json").loads(result_json.read_text(encoding="utf-8"))
        self.assertTrue(telemetry["frozen"])
        self.assertTrue(telemetry["used_process_pool"])
        self.assertEqual(telemetry["effective_workers"], 2)
        self.assertTrue(telemetry["lossless_ok"])
        self.assertFalse(telemetry["tkinter_loaded"])
        self.assertEqual(telemetry["classic_ui_attrs"], [])

        import types
        from PyInstaller.archive.readers import CArchiveReader

        pkg_reader = CArchiveReader(str(exe_path))
        pyz_entry = next(k for k in pkg_reader.toc if k.endswith(".pyz"))
        pyz_reader = pkg_reader.open_embedded_archive(pyz_entry)
        self.assertIn("7zlaf_player", pyz_reader.toc)
        self.assertNotIn("tkinter", pyz_reader.toc)
        self.assertFalse(any("_tkinter" in k.lower() for k in pkg_reader.toc))

        backend_code = pyz_reader.extract("7zlaf_player")
        self.assertIsInstance(backend_code, types.CodeType)
        code_stack = [backend_code]
        packaged_names: set[str] = set()
        while code_stack:
            cobj = code_stack.pop()
            packaged_names.update(cobj.co_names)
            for const in cobj.co_consts:
                if isinstance(const, types.CodeType):
                    code_stack.append(const)
        for forbidden_sym in (
            "tkinter",
            "ImageTk",
            "moderngl",
            "SevenZLAFStudioApp",
            "OnlineLookupDialog",
            "SpectrumVisualizer",
            "VerboseTerminalDock",
            "AeroGPURenderer",
        ):
            self.assertNotIn(forbidden_sym, packaged_names)

        # Bit-exact roundtrip verification + container identity against unfrozen single-worker low_end
        import media_services as ms

        ref_direct = pyi_root / "unfrozen_ref_direct.7ZLAF"
        lee.encode_audio_to_7zlaf_v5_low_end(self.core, str(self.multi_chunk_wav), str(ref_direct), "Fast")
        ref_svc = pyi_root / "unfrozen_ref_svc.7ZLAF"
        ms.convert_track(
            self.multi_chunk_wav,
            ref_svc,
            "Fast",
            ms.Cancellation(),
            lambda _msg: None,
            encoder_backend=lee.ENCODER_BACKEND_LOW_END,
        )
        ref_std_svc = pyi_root / "unfrozen_ref_std_svc.7ZLAF"
        ms.convert_track(
            self.multi_chunk_wav,
            ref_std_svc,
            "Fast",
            ms.Cancellation(),
            lambda _msg: None,
            encoder_backend=lee.ENCODER_BACKEND_V6_STANDARD,
        )

        self.assertEqual(out_svc.read_bytes(), ref_std_svc.read_bytes())
        self._assert_identical_v5_audio_container_excluding_provenance(
            out_svc.read_bytes(),
            ref_svc.read_bytes(),
            expected_backend_a="v6_standard",
            expected_backend_b="v6_potato",
        )
        self._assert_identical_v5_audio_container_excluding_provenance(
            out_direct.read_bytes(),
            ref_direct.read_bytes(),
            expected_backend_a="v6_standard",
            expected_backend_b="v6_potato",
        )
        self.assertEqual(self.core.decode_7zlaf(str(out_svc))[1], self.multi_chunk_pcm)
        self.assertEqual(self.core.decode_7zlaf(str(out_direct))[1], self.multi_chunk_pcm)

    def test_v6_four_modes_and_legacy_aliases_provenance_tags_and_c_python_mode_labels(self) -> None:
        """Issue #24: All 4 V6 modes + legacy aliases must persist V6 generation/mode metadata
        in the unchanged MAGIC_V5 container (version 5) and report V6 (never v5) in both C & Python decoders.
        """
        cases = [
            ("v6_standard", "v6_standard", "V6 - Standard (8 Threads mode)"),
            ("v6_potato", "v6_potato", "V6 - Potato (1 Thread Mode)"),
            ("v6_high", "v6_high", "V6 - High (1/2 CPU Mode)"),
            ("v6_experimental", "v6_experimental", "V6 - Experimental (ALL THE THREADS)"),
            ("low_end", "v6_potato", "V6 - Potato (1 Thread Mode)"),
            ("low_end_parallel", "v6_standard", "V6 - Standard (8 Threads mode)"),
            (
                "Low-end compatible v5 (single-worker, lower memory)",
                "v6_potato",
                "V6 - Potato (1 Thread Mode)",
            ),
            (
                "Low-end v5 parallel (CPU/RAM-bounded multi-core)",
                "v6_standard",
                "V6 - Standard (8 Threads mode)",
            ),
        ]

        for idx, (requested_backend, expected_id, expected_label) in enumerate(cases):
            with self.subTest(requested_backend=requested_backend):
                out_path = self.root / f"issue24_v6_{idx}_{expected_id}.7ZLAF"
                mw = 1 if expected_id == "v6_potato" else 2
                res = self.core.encode_audio_with_backend(
                    str(self.single_chunk_wav),
                    str(out_path),
                    "Fast",
                    encoder_backend=requested_backend,
                    tags={"title": f"Track {idx}", "artist": "Issue24"},
                    max_workers=mw,
                )
                self.assertTrue(res["lossless_ok"])
                self.assertEqual(res["backend"], expected_id)

                raw_bytes = out_path.read_bytes()
                sec = lee.unpack_v5_container_sections(self.core, raw_bytes)
                self.assertEqual(sec["magic"], self.core.MAGIC_V5)
                self.assertEqual(sec["tags"].get("title"), f"Track {idx}")
                self.assertEqual(sec["tags"].get("artist"), "Issue24")
                self.assertEqual(sec["tags"].get(lee.ENCODER_TAG_GENERATION), "V6")
                self.assertEqual(sec["tags"].get(lee.ENCODER_TAG_BACKEND), expected_id)
                self.assertEqual(sec["tags"].get(lee.ENCODER_TAG_MODE), expected_label)

                if self.core._FAST_LIB is not None:
                    meta_c, pcm_c = self.core.decode_7zlaf(str(out_path))
                    self.assertEqual(pcm_c, self.single_chunk_pcm)
                    self.assertEqual(meta_c["version"], 5)
                    self.assertTrue(
                        meta_c["mode_label"].startswith(f"{expected_label}: Cov-LPC ("),
                        meta_c["mode_label"],
                    )
                    self.assertTrue(meta_c["mode_label"].endswith("[C-SIMD]"), meta_c["mode_label"])
                    self.assertNotIn("v5", meta_c["mode_label"].lower())

                with patch.object(self.core, "_FAST_LIB", None):
                    meta_py, pcm_py = self.core.decode_7zlaf(str(out_path))
                self.assertEqual(pcm_py, self.single_chunk_pcm)
                self.assertEqual(meta_py["version"], 5)
                self.assertTrue(
                    meta_py["mode_label"].startswith(f"{expected_label}: Cov-LPC ("),
                    meta_py["mode_label"],
                )
                self.assertTrue(meta_py["mode_label"].endswith("[Python-Slow]"), meta_py["mode_label"])
                self.assertNotIn("v5", meta_py["mode_label"].lower())

    def test_unmarked_legacy_v5_and_classic_preserve_v5_label_and_clear_stale_provenance(self) -> None:
        """Issue #24: Old unmarked v5 and classic files must stay labeled v5 even when settings
        choose V6, and re-encoding a tagged V6 track with classic must clear stale V6 provenance.
        """
        import media_services as ms

        studio_cfg = self.root / "studio_settings_v6.json"
        lee.save_studio_encoder_settings(
            "v6_experimental",
            "Insane",
            settings_path=studio_cfg,
        )

        # 1) Encode a V6 Experimental source track with user tags + cover art
        art_buf = io.BytesIO()
        self.core.Image.new("RGB", (16, 16), "navy").save(art_buf, format="PNG")
        art_png = art_buf.getvalue()

        v6_src = self.root / "source_v6_exp.7ZLAF"
        self.core.encode_audio_with_backend(
            str(self.single_chunk_wav),
            str(v6_src),
            "Fast",
            encoder_backend="v6_experimental",
            tags={"title": "V6 Origin", "artist": "Studio", "album": "Gen6", "year": "2026"},
            art_bytes=art_png,
            max_workers=2,
        )
        meta_v6, pcm_v6 = self.core.decode_7zlaf(str(v6_src))
        self.assertEqual(pcm_v6, self.single_chunk_pcm)
        self.assertEqual(meta_v6["tags"].get(lee.ENCODER_TAG_GENERATION), "V6")
        self.assertEqual(meta_v6["tags"].get(lee.ENCODER_TAG_BACKEND), "v6_experimental")

        # 2) Build an unmarked legacy pre-beta7 v5 file (same MAGIC_V5 + audio payload, no encoder_* tags)
        sec_v6 = lee.unpack_v5_container_sections(self.core, v6_src.read_bytes())
        legacy_tags = {"title": "PreBeta7 Track", "artist": "Legacy"}
        legacy_tag_bytes = json.dumps(legacy_tags).encode("utf-8")
        legacy_fields = list(sec_v6["header_fields"])
        legacy_fields[10] = len(legacy_tag_bytes)
        legacy_fields[11] = 0
        legacy_v5_path = self.root / "legacy_unmarked_v5.7ZLAF"
        legacy_v5_path.write_bytes(
            self.core.MAGIC_V5
            + struct.pack(self.core.HDR_V5_FMT, *legacy_fields)
            + legacy_tag_bytes
            + sec_v6["audio_payload"]
        )

        # Even when saved settings select V6 Experimental, unmarked v5 decodes as v5 in C & Python
        with patch.object(lee, "default_studio_encoder_settings_path", return_value=studio_cfg):
            if self.core._FAST_LIB is not None:
                meta_leg_c, pcm_leg_c = self.core.decode_7zlaf(str(legacy_v5_path))
                self.assertEqual(pcm_leg_c, self.single_chunk_pcm)
                self.assertTrue(meta_leg_c["mode_label"].startswith("v5 Cov-LPC ("))
                self.assertTrue(meta_leg_c["mode_label"].endswith("[C-SIMD]"))
                self.assertNotIn("v6", meta_leg_c["mode_label"].lower())

            with patch.object(self.core, "_FAST_LIB", None):
                meta_leg_py, pcm_leg_py = self.core.decode_7zlaf(str(legacy_v5_path))
            self.assertEqual(pcm_leg_py, self.single_chunk_pcm)
            self.assertTrue(meta_leg_py["mode_label"].startswith("v5 Cov-LPC ("))
            self.assertTrue(meta_leg_py["mode_label"].endswith("[Python-Slow]"))
            self.assertNotIn("v6", meta_leg_py["mode_label"].lower())

        # 3) Re-encode the tagged V6 source using classic (both via convert_track and with explicit stale tags)
        classic_via_svc = self.root / "reencoded_classic_svc.7ZLAF"
        ms.convert_track(
            v6_src,
            classic_via_svc,
            "Fast",
            ms.Cancellation(),
            lambda _msg: None,
            encoder_backend="classic",
        )
        classic_with_stale_tags = self.root / "reencoded_classic_stale_tags.7ZLAF"
        self.core.encode_audio_with_backend(
            str(v6_src),
            str(classic_with_stale_tags),
            "Fast",
            encoder_backend="classic",
            tags=dict(meta_v6["tags"]),
        )

        for classic_out in (classic_via_svc, classic_with_stale_tags):
            sec_cls = lee.unpack_v5_container_sections(self.core, classic_out.read_bytes())
            for prov_key in lee.ENCODER_PROVENANCE_TAG_KEYS:
                self.assertNotIn(prov_key, sec_cls["tags"])
            self.assertEqual(sec_cls["tags"].get("title"), "V6 Origin")
            self.assertEqual(sec_cls["tags"].get("artist"), "Studio")

            meta_cls, pcm_cls = self.core.decode_7zlaf(str(classic_out))
            self.assertEqual(pcm_cls, self.single_chunk_pcm)
            self.assertEqual(meta_cls["version"], 5)
            self.assertTrue(meta_cls["mode_label"].startswith("v5 Cov-LPC ("), meta_cls["mode_label"])
            self.assertNotIn("v6", meta_cls["mode_label"].lower())

            with patch.object(self.core, "_FAST_LIB", None):
                meta_cls_py, pcm_cls_py = self.core.decode_7zlaf(str(classic_out))
            self.assertEqual(pcm_cls_py, self.single_chunk_pcm)
            self.assertTrue(meta_cls_py["mode_label"].startswith("v5 Cov-LPC ("))
            self.assertTrue(meta_cls_py["mode_label"].endswith("[Python-Slow]"))

        # 4) Re-encoding a tagged V6 Experimental source using V6 Potato replaces provenance cleanly
        reencoded_potato = self.root / "reencoded_potato.7ZLAF"
        self.core.encode_audio_with_backend(
            str(v6_src),
            str(reencoded_potato),
            "Fast",
            encoder_backend="v6_potato",
            tags=dict(meta_v6["tags"]),
        )
        meta_pot, pcm_pot = self.core.decode_7zlaf(str(reencoded_potato))
        self.assertEqual(pcm_pot, self.single_chunk_pcm)
        self.assertEqual(meta_pot["tags"].get(lee.ENCODER_TAG_GENERATION), "V6")
        self.assertEqual(meta_pot["tags"].get(lee.ENCODER_TAG_BACKEND), "v6_potato")
        self.assertEqual(meta_pot["tags"].get(lee.ENCODER_TAG_MODE), "V6 - Potato (1 Thread Mode)")
        self.assertTrue(meta_pot["mode_label"].startswith("V6 - Potato (1 Thread Mode): Cov-LPC ("))

    def test_metadata_and_artwork_copy_retains_provenance_and_legacy_v5_decoder_compat(self) -> None:
        """Issue #24: Metadata/artwork-only copy & instant update paths must preserve V6 provenance
        without re-encoding audio, keep classic files unmarked, and stay readable by v5 container parsers.
        """
        import media_services as ms

        art_buf = io.BytesIO()
        self.core.Image.new("RGB", (24, 24), "crimson").save(art_buf, format="PNG")
        art_png = art_buf.getvalue()

        v6_high = self.root / "meta_copy_v6_high.7ZLAF"
        self.core.encode_audio_with_backend(
            str(self.single_chunk_wav),
            str(v6_high),
            "Fast",
            encoder_backend="v6_high",
            tags={"title": "Original Title", "artist": "Original Artist", "year": "2025"},
            art_bytes=art_png,
            max_workers=2,
        )
        orig_sec = lee.unpack_v5_container_sections(self.core, v6_high.read_bytes())

        # 1) Qt media_services.save_v5_metadata_copy with edited tags + removed artwork
        meta_copy = self.root / "meta_copy_v6_high_edited.7ZLAF"
        ms.save_v5_metadata_copy(
            v6_high,
            meta_copy,
            {"title": "Remastered Title", "artist": "Updated Artist", "album": "New Album", "year": "2026"},
            True,
            None,
            True,
            True,
            ms.Cancellation(),
            lambda _msg: None,
        )
        copy_sec = lee.unpack_v5_container_sections(self.core, meta_copy.read_bytes())
        self.assertEqual(copy_sec["audio_payload"], orig_sec["audio_payload"])
        self.assertEqual(copy_sec["art_len"], 0)
        self.assertEqual(copy_sec["tags"].get("title"), "Remastered Title")
        self.assertEqual(copy_sec["tags"].get(lee.ENCODER_TAG_GENERATION), "V6")
        self.assertEqual(copy_sec["tags"].get(lee.ENCODER_TAG_BACKEND), "v6_high")
        self.assertEqual(copy_sec["tags"].get(lee.ENCODER_TAG_MODE), "V6 - High (1/2 CPU Mode)")

        # 2) Direct Studio update_7zlaf_v5_tags_art when caller supplies only user tags
        self.core.update_7zlaf_v5_tags_art(str(meta_copy), {"title": "Direct Tag Edit"}, art_png)
        meta_after, pcm_after = self.core.decode_7zlaf(str(meta_copy))
        self.assertEqual(pcm_after, self.single_chunk_pcm)
        self.assertEqual(meta_after["tags"].get("title"), "Direct Tag Edit")
        self.assertEqual(meta_after["tags"].get(lee.ENCODER_TAG_GENERATION), "V6")
        self.assertEqual(meta_after["tags"].get(lee.ENCODER_TAG_BACKEND), "v6_high")
        self.assertEqual(meta_after["tags"].get(lee.ENCODER_TAG_MODE), "V6 - High (1/2 CPU Mode)")
        self.assertTrue(meta_after["mode_label"].startswith("V6 - High (1/2 CPU Mode): Cov-LPC ("))

        # 3) Classic file edited via save_v5_metadata_copy stays unmarked v5
        classic_src = self.root / "classic_meta_src.7ZLAF"
        self.core.encode_audio_with_backend(
            str(self.single_chunk_wav),
            str(classic_src),
            "Fast",
            encoder_backend="classic",
            tags={"title": "Classic Track"},
        )
        classic_copy = self.root / "classic_meta_copy.7ZLAF"
        ms.save_v5_metadata_copy(
            classic_src,
            classic_copy,
            {"title": "Classic Edited", "artist": "Classic Artist", "album": "", "year": ""},
            True,
            None,
            False,
            False,
            ms.Cancellation(),
            lambda _msg: None,
        )
        cls_sec = lee.unpack_v5_container_sections(self.core, classic_copy.read_bytes())
        for prov_key in lee.ENCODER_PROVENANCE_TAG_KEYS:
            self.assertNotIn(prov_key, cls_sec["tags"])
        meta_cls_copy, pcm_cls_copy = self.core.decode_7zlaf(str(classic_copy))
        self.assertEqual(pcm_cls_copy, self.single_chunk_pcm)
        self.assertTrue(meta_cls_copy["mode_label"].startswith("v5 Cov-LPC ("))

        # 4) Verify unchanged v5 container structure for older v5 decoders (standard MAGIC_V5 + 6 blobs)
        v6_raw = meta_copy.read_bytes()
        self.assertTrue(v6_raw.startswith(self.core.MAGIC_V5))
        hdr_fields = struct.unpack(
            self.core.HDR_V5_FMT,
            v6_raw[len(self.core.MAGIC_V5) : self.core.HDR_V5_SIZE],
        )
        pos = self.core.HDR_V5_SIZE + hdr_fields[10] + hdr_fields[11]
        for _ in range(6):
            (blob_len,) = struct.unpack_from("<I", v6_raw, pos)
            pos += 4 + blob_len
        self.assertEqual(pos, len(v6_raw))

    def test_safe_decoded_provenance_rejects_arbitrary_unsupported_or_corrupt_tags(self) -> None:
        """Issue #24: Decoded provenance helper and _decode_v5 must safely ignore unsupported,
        contradictory, or malformed tag payloads instead of trusting arbitrary strings or crashing.
        """
        v6_base = self.root / "safe_prov_base.7ZLAF"
        self.core.encode_audio_with_backend(
            str(self.single_chunk_wav),
            str(v6_base),
            "Fast",
            encoder_backend="v6_potato",
        )
        base_sec = lee.unpack_v5_container_sections(self.core, v6_base.read_bytes())

        bad_tag_payloads = [
            json.dumps({"encoder_backend": "quantum_v99"}).encode("utf-8"),
            json.dumps(
                {
                    "encoder_generation": "V6",
                    "encoder_backend": "unsupported_custom_backend",
                    "encoder_mode": "V6 - Standard (8 Threads mode)",
                }
            ).encode("utf-8"),
            json.dumps({"encoder_generation": "V6", "encoder_backend": "classic"}).encode("utf-8"),
            json.dumps({"encoder_generation": "V5", "encoder_backend": "v6_standard"}).encode("utf-8"),
            json.dumps({"encoder_generation": "V6", "encoder_mode": "Arbitrary Injected Label"}).encode("utf-8"),
            b'["unexpected", "json", "array"]',
            b"{corrupt_json_bytes",
        ]

        for idx, raw_tag_bytes in enumerate(bad_tag_payloads):
            with self.subTest(case_idx=idx, raw_tag_bytes=raw_tag_bytes):
                fields = list(base_sec["header_fields"])
                fields[10] = len(raw_tag_bytes)
                fields[11] = 0
                crafted = self.root / f"crafted_bad_tags_{idx}.7ZLAF"
                crafted.write_bytes(
                    self.core.MAGIC_V5
                    + struct.pack(self.core.HDR_V5_FMT, *fields)
                    + raw_tag_bytes
                    + base_sec["audio_payload"]
                )

                if self.core._FAST_LIB is not None:
                    meta_c, pcm_c = self.core.decode_7zlaf(str(crafted))
                    self.assertEqual(pcm_c, self.single_chunk_pcm)
                    self.assertTrue(meta_c["mode_label"].startswith("v5 Cov-LPC ("), meta_c["mode_label"])
                    self.assertTrue(meta_c["mode_label"].endswith("[C-SIMD]"))
                    self.assertNotIn("quantum", meta_c["mode_label"].lower())
                    self.assertNotIn("arbitrary", meta_c["mode_label"].lower())
                    self.assertNotIn("v6", meta_c["mode_label"].lower())

                with patch.object(self.core, "_FAST_LIB", None):
                    meta_py, pcm_py = self.core.decode_7zlaf(str(crafted))
                self.assertEqual(pcm_py, self.single_chunk_pcm)
                self.assertTrue(meta_py["mode_label"].startswith("v5 Cov-LPC ("), meta_py["mode_label"])
                self.assertTrue(meta_py["mode_label"].endswith("[Python-Slow]"))
                self.assertNotIn("quantum", meta_py["mode_label"].lower())
                self.assertNotIn("arbitrary", meta_py["mode_label"].lower())
                self.assertNotIn("v6", meta_py["mode_label"].lower())


class QtOnlyPackagingAndSpecRegressionTests(unittest.TestCase):
    """Guard Qt-only packaging scripts, 7zlaf_player backend hidden-imports, and frozen V6 bootstrap."""

    def setUp(self) -> None:
        global _CASE_COUNTER
        _CASE_COUNTER += 1
        self.root = _SCRATCH_BASE / f"pkg_case_{_CASE_COUNTER}"
        self.root.mkdir(parents=True, exist_ok=True)
        self.repo_root = _PREVIEW_DIR.parent

    def tearDown(self) -> None:
        shutil.rmtree(self.root, ignore_errors=True)

    @staticmethod
    def _collect_top_imports(path: Path) -> set[str]:
        import ast

        tree = ast.parse(path.read_text(encoding="utf-8"), filename=str(path))
        roots: set[str] = set()
        for node in ast.walk(tree):
            if isinstance(node, ast.Import):
                for alias in node.names:
                    roots.add(alias.name.split(".", 1)[0])
            elif isinstance(node, ast.ImportFrom) and node.module:
                roots.add(node.module.split(".", 1)[0])
        return roots

    def test_windows_and_linux_qt_only_packaging_scripts_and_module_dependencies(self) -> None:
        import ast

        win_qt_build = _PREVIEW_DIR / "build_qt_preview.ps1"
        win_msi = self.repo_root / "windows" / "build_msi.ps1"
        lin_flatpak = self.repo_root / "linux" / "build_linux_flatpak.sh"
        lin_appimage = self.repo_root / "linux" / "build_linux_appimage.sh"

        qt_build_text = win_qt_build.read_text(encoding="utf-8")
        for expected in (
            "qt_preview.py",
            "--paths $coreSource",
            "--hidden-import '7zlaf_player'",
            "--collect-all sounddevice",
            "--collect-all soundfile",
            "--collect-all PIL",
            "--collect-all mutagen",
        ):
            self.assertIn(expected, qt_build_text)

        msi_text = win_msi.read_text(encoding="utf-8")
        for expected in (
            "_internal\\PySide6",
            "CArchiveReader",
            "'qt_preview', 'pyi_rth_pyside6'",
            "'7zlaf_player', 'media_services', 'low_end_encoder', 'encoder_benchmark'",
        ):
            self.assertIn(expected, msi_text)

        lin_text = lin_flatpak.read_text(encoding="utf-8")
        self.assertNotIn("--name '7ZLAF Qt Preview'", lin_text)
        self.assertNotIn('"$APP_ROOT/7zlaf_player.py"', lin_text)
        for expected in (
            'PREVIEW_ROOT="$(cd "$ROOT/../UI-Overhaul preview" && pwd)"',
            "--name '7ZLAF Studio'",
            '--paths "$PREVIEW_ROOT"',
            '--paths "$APP_ROOT"',
            "--hidden-import 7zlaf_player",
            "--hidden-import low_end_encoder",
            "--hidden-import encoder_benchmark",
            "--hidden-import linux_audio",
            "--hidden-import linux_runtime",
            '"$PREVIEW_ROOT/qt_preview.py"',
            "CArchiveReader",
            '"qt_preview", "pyi_rth_pyside6"',
            '"7zlaf_player", "media_services", "low_end_encoder", "encoder_benchmark", "linux_audio", "linux_runtime"',
        ):
            self.assertIn(expected, lin_text)

        appimage_text = lin_appimage.read_text(encoding="utf-8")
        self.assertIn("$INPUT/app/_internal/PySide6", appimage_text)
        self.assertIn("$INPUT/qt-preview", appimage_text)

        # Shared V6 encoder & benchmark modules must remain decoupled from UI toolkits
        for shared_name in ("low_end_encoder.py", "encoder_benchmark.py"):
            imports = self._collect_top_imports(_PREVIEW_DIR / shared_name)
            for forbidden in ("PySide6", "shiboken6", "tkinter", "winrt", "qt_preview", "media_services", "system_info"):
                self.assertNotIn(forbidden, imports, f"{shared_name} unexpectedly imports {forbidden}")

        # Both platform 7zlaf_player.py backends must remain completely Tk-free
        for backend_path in (
            self.repo_root / "windows" / "src" / "7zlaf_player.py",
            self.repo_root / "linux" / "7ZLAF_Studio_Portable" / "7zlaf_player.py",
        ):
            backend_imports = self._collect_top_imports(backend_path)
            for forbidden in ("tkinter", "_tkinter", "moderngl", "PySide6"):
                self.assertNotIn(forbidden, backend_imports, f"{backend_path} unexpectedly imports {forbidden}")

        # Verify generated PyInstaller .spec AST for both Windows and Linux Qt entrypoints
        try:
            import PyInstaller  # noqa: F401
        except ImportError:
            return

        qt_entry = _PREVIEW_DIR / "qt_preview.py"
        spec_cases = [
            (
                "win_qt_studio",
                qt_entry,
                [str(_PREVIEW_DIR), str(self.repo_root / "windows" / "src")],
                ["7zlaf_player", "low_end_encoder", "encoder_benchmark"],
            ),
            (
                "lin_qt_studio",
                qt_entry,
                [str(_PREVIEW_DIR), str(self.repo_root / "linux" / "7ZLAF_Studio_Portable")],
                ["7zlaf_player", "low_end_encoder", "encoder_benchmark", "linux_audio", "linux_runtime"],
            ),
        ]
        for tag, script_path, pathex_dirs, hidden_mods in spec_cases:
            spec_out_dir = self.root / tag
            spec_out_dir.mkdir(parents=True, exist_ok=True)
            makespec_cmd = [
                sys.executable,
                "-m",
                "PyInstaller.utils.cliutils.makespec",
                "--onedir",
                "--windowed",
                "--name",
                "7ZLAF Studio",
                "--specpath",
                str(spec_out_dir),
            ]
            for path_entry in pathex_dirs:
                makespec_cmd.extend(["--paths", path_entry])
            for mod_name in hidden_mods:
                makespec_cmd.extend(["--hidden-import", mod_name])
            makespec_cmd.append(str(script_path))
            ms_proc = subprocess.run(makespec_cmd, capture_output=True, text=True, timeout=60)
            self.assertEqual(ms_proc.returncode, 0, ms_proc.stderr)
            spec_file = spec_out_dir / "7ZLAF Studio.spec"
            spec_tree = ast.parse(spec_file.read_text(encoding="utf-8"), filename=str(spec_file))
            analysis_calls = [
                n
                for n in ast.walk(spec_tree)
                if isinstance(n, ast.Call) and isinstance(n.func, ast.Name) and n.func.id == "Analysis"
            ]
            self.assertEqual(len(analysis_calls), 1)
            kw_map = {kw.arg: kw.value for kw in analysis_calls[0].keywords if kw.arg}
            pathex_vals = [os.path.normcase(os.path.abspath(v)) for v in ast.literal_eval(kw_map["pathex"])]
            for expected_dir in pathex_dirs:
                self.assertIn(os.path.normcase(os.path.abspath(expected_dir)), pathex_vals)

            hidden_kw = kw_map["hiddenimports"]
            if isinstance(hidden_kw, ast.Name):
                hidden_vals = next(
                    ast.literal_eval(n.value)
                    for n in spec_tree.body
                    if isinstance(n, ast.Assign)
                    and any(isinstance(t, ast.Name) and t.id == hidden_kw.id for t in n.targets)
                )
            else:
                hidden_vals = ast.literal_eval(hidden_kw)
            for mod_name in hidden_mods:
                self.assertIn(mod_name, hidden_vals)

    def test_frozen_backend_bootstrap_bundles_shared_v6_encoder_and_excludes_tkinter_isolated(self) -> None:
        import ast

        try:
            import PyInstaller  # noqa: F401
            from PyInstaller.archive.readers import CArchiveReader
        except ImportError:
            self.skipTest("PyInstaller not installed in current Python environment")

        win_player = self.repo_root / "windows" / "src" / "7zlaf_player.py"
        lin_player = self.repo_root / "linux" / "7ZLAF_Studio_Portable" / "7zlaf_player.py"
        win_tree = ast.parse(win_player.read_text(encoding="utf-8"), filename=str(win_player))
        lin_tree = ast.parse(lin_player.read_text(encoding="utf-8"), filename=str(lin_player))
        win_boot = next(
            n for n in win_tree.body if isinstance(n, ast.FunctionDef) and n.name == "_bootstrap_shared_v6_encoder"
        )
        lin_boot = next(
            n for n in lin_tree.body if isinstance(n, ast.FunctionDef) and n.name == "_bootstrap_shared_v6_encoder"
        )
        self.assertEqual(ast.dump(win_boot), ast.dump(lin_boot))

        boot_src = ast.unparse(win_boot)
        build_dir = self.root / "backend_pyi_build"
        src_dir = build_dir / "src"
        src_dir.mkdir(parents=True, exist_ok=True)
        probe_py = src_dir / "frozen_backend_probe.py"
        probe_py.write_text(
            "import json\n"
            "import multiprocessing as mp\n"
            "import os\n"
            "from pathlib import Path\n"
            "import sys\n\n"
            f"{boot_src}\n\n"
            "_SHARED_V6_ENCODER, _SHARED_ENCODER_BENCHMARK = _bootstrap_shared_v6_encoder()\n\n"
            "def main() -> int:\n"
            "    out_json = Path(sys.argv[1])\n"
            "    pcm, _ch, _sw, _sr, _nf = _SHARED_ENCODER_BENCHMARK.build_deterministic_reference_pcm(\n"
            "        duration_seconds=0.25, sample_rate=44100\n"
            "    )\n"
            "    score = _SHARED_ENCODER_BENCHMARK.compute_encoder_benchmark_score(\n"
            "        input_bytes=len(pcm),\n"
            "        output_bytes=max(1, len(pcm) // 2),\n"
            "        elapsed_seconds=0.05,\n"
            "        lossless_verified=True,\n"
            "    )\n"
            "    budget = _SHARED_V6_ENCODER.detect_parallel_worker_budget(\n"
            "        backend=_SHARED_V6_ENCODER.DEFAULT_ENCODER_BACKEND\n"
            "    )\n"
            "    out_json.write_text(json.dumps({\n"
            "        'frozen': bool(getattr(sys, 'frozen', False)),\n"
            "        'tkinter_loaded': any(m == 'tkinter' or m.startswith('tkinter.') or m == '_tkinter' for m in sys.modules),\n"
            "        'default_backend': _SHARED_V6_ENCODER.DEFAULT_ENCODER_BACKEND,\n"
            "        'benchmark_version': _SHARED_ENCODER_BENCHMARK.BENCHMARK_VERSION,\n"
            "        'pcm_bytes': len(pcm),\n"
            "        'score': float(score.score),\n"
            "        'max_workers': int(budget.max_workers),\n"
            "    }), encoding='utf-8')\n"
            "    return 0\n\n"
            "if __name__ == '__main__':\n"
            "    mp.freeze_support()\n"
            "    sys.exit(main())\n",
            encoding="utf-8",
        )

        cmd = [
            sys.executable,
            "-m",
            "PyInstaller",
            "--noconfirm",
            "--clean",
            "--onedir",
            "--windowed",
            "--name",
            "FrozenBackendProbe",
            "--paths",
            str(src_dir),
            "--paths",
            str(_PREVIEW_DIR),
            "--hidden-import",
            "low_end_encoder",
            "--hidden-import",
            "encoder_benchmark",
            "--exclude-module",
            "PySide6",
            "--exclude-module",
            "winrt",
            "--distpath",
            str(build_dir / "dist"),
            "--workpath",
            str(build_dir / "work"),
            "--specpath",
            str(build_dir / "spec"),
            str(probe_py),
        ]
        env = os.environ.copy()
        env["TEMP"] = str(self.root)
        env["TMP"] = str(self.root)
        env["TMPDIR"] = str(self.root)
        proc = subprocess.run(cmd, capture_output=True, text=True, env=env, timeout=240)
        self.assertEqual(proc.returncode, 0, f"PyInstaller failed:\nSTDOUT:\n{proc.stdout}\nSTDERR:\n{proc.stderr}")

        # Relocate frozen bundle >=5 levels deep so relative ../.. lookups cannot reach UI-Overhaul preview on disk
        isolated_dir = self.root / "iso_1" / "iso_2" / "iso_3" / "iso_4" / "iso_5" / "FrozenBackendProbe"
        isolated_dir.parent.mkdir(parents=True, exist_ok=True)
        shutil.move(str(build_dir / "dist" / "FrozenBackendProbe"), str(isolated_dir))
        exe_name = "FrozenBackendProbe.exe" if sys.platform == "win32" else "FrozenBackendProbe"
        frozen_exe = isolated_dir / exe_name
        self.assertTrue(frozen_exe.is_file())

        pkg = CArchiveReader(str(frozen_exe))
        pyz_name = next(k for k in pkg.toc if k.endswith(".pyz"))
        pyz = pkg.open_embedded_archive(pyz_name)
        self.assertIn("low_end_encoder", pyz.toc)
        self.assertIn("encoder_benchmark", pyz.toc)
        self.assertNotIn("tkinter", pyz.toc)
        self.assertFalse(any("_tkinter" in k.lower() for k in pkg.toc))

        result_json = self.root / "frozen_backend_result.json"
        run_proc = subprocess.run(
            [str(frozen_exe), str(result_json)],
            cwd=str(isolated_dir),
            capture_output=True,
            text=True,
            env=env,
            timeout=60,
        )
        self.assertEqual(
            run_proc.returncode,
            0,
            f"Frozen backend probe exited {run_proc.returncode}:\nSTDOUT:\n{run_proc.stdout}\nSTDERR:\n{run_proc.stderr}",
        )
        payload = json.loads(result_json.read_text(encoding="utf-8"))
        self.assertTrue(payload["frozen"])
        self.assertFalse(payload["tkinter_loaded"])
        self.assertEqual(payload["default_backend"], "v6_standard")
        self.assertEqual(payload["benchmark_version"], "0.0.6.0-rc1")
        self.assertGreater(payload["pcm_bytes"], 0)
        self.assertGreaterEqual(payload["score"], 1.0)
        self.assertGreaterEqual(payload["max_workers"], 1)


if __name__ == "__main__":
    unittest.main()
