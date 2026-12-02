"""Tests for the local .7ZLAF V6/Classic encoder benchmark and deterministic 1-10 scoring."""

from __future__ import annotations

import hashlib
import json
import os
from pathlib import Path
import shutil
import sys
import unittest
from unittest.mock import patch
import wave

import numpy as np

os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")

_PREVIEW_DIR = Path(__file__).resolve().parent
if str(_PREVIEW_DIR) not in sys.path:
    sys.path.insert(0, str(_PREVIEW_DIR))

import encoder_benchmark as eb
import low_end_encoder as lee
from media_services import classic_core


_SCRATCH_BASE = _PREVIEW_DIR / f".test_encoder_benchmark_ws_{os.getpid()}"
_CASE_COUNTER = 0


def tearDownModule() -> None:
    shutil.rmtree(_SCRATCH_BASE, ignore_errors=True)


def _write_wav_pcm(path: Path, pcm_bytes: bytes, *, channels: int = 2, sample_width: int = 2, sample_rate: int = 44100) -> None:
    frame_bytes = channels * sample_width
    with wave.open(str(path), "wb") as wf:
        wf.setparams((channels, sample_width, sample_rate, len(pcm_bytes) // frame_bytes, "NONE", "not compressed"))
        wf.writeframes(pcm_bytes)


class EncoderBenchmarkTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls) -> None:
        _SCRATCH_BASE.mkdir(parents=True, exist_ok=True)
        cls.core = classic_core()

    def setUp(self) -> None:
        global _CASE_COUNTER
        _CASE_COUNTER += 1
        self.root = _SCRATCH_BASE / f"bench_case_{_CASE_COUNTER:03d}"
        self.root.mkdir(parents=True, exist_ok=True)

    def tearDown(self) -> None:
        lee.clear_cached_hwinfo_state()
        shutil.rmtree(self.root, ignore_errors=True)

    def test_score_bounds_determinism_and_monotonicity(self) -> None:
        # 1) Bounds [1.0, 10.0] hold across extreme throughput & compression combinations
        extreme_slow_poor = eb.compute_encoder_benchmark_score(
            input_bytes=10_000_000,
            output_bytes=15_000_000,
            pcm_bytes=10_000_000,
            elapsed_seconds=5_000.0,
            lossless_verified=True,
        )
        extreme_fast_great = eb.compute_encoder_benchmark_score(
            input_bytes=10_000_000,
            output_bytes=1_000_000,
            pcm_bytes=10_000_000,
            elapsed_seconds=0.005,
            lossless_verified=True,
        )
        for bd in (extreme_slow_poor, extreme_fast_great):
            self.assertIsNotNone(bd.score)
            self.assertGreaterEqual(bd.score, 1.0)
            self.assertLessEqual(bd.score, 10.0)
            self.assertGreaterEqual(bd.score_unrounded, 1.0)
            self.assertLessEqual(bd.score_unrounded, 10.0)

        # 2) Deterministic: identical inputs always produce identical score & sub-scores
        ref_a = eb.compute_encoder_benchmark_score(
            input_bytes=4_000_000,
            output_bytes=2_600_000,
            pcm_bytes=3_999_956,
            elapsed_seconds=1.80,
            lossless_verified=True,
        )
        ref_b = eb.compute_encoder_benchmark_score(
            input_bytes=4_000_000,
            output_bytes=2_600_000,
            pcm_bytes=3_999_956,
            elapsed_seconds=1.80,
            lossless_verified=True,
        )
        self.assertEqual(ref_a, ref_b)

        # 3) Speed monotonicity: faster encoding (smaller elapsed_seconds) strictly increases unrounded score
        elapsed_grid = [12.0, 6.0, 3.0, 1.5, 0.75, 0.30]
        speed_runs = [
            eb.compute_encoder_benchmark_score(
                input_bytes=5_000_000,
                output_bytes=3_400_000,
                pcm_bytes=5_000_000,
                elapsed_seconds=el,
                lossless_verified=True,
            )
            for el in elapsed_grid
        ]
        for slower, faster in zip(speed_runs, speed_runs[1:]):
            self.assertGreater(faster.speed_subscore_0_to_1, slower.speed_subscore_0_to_1)
            self.assertEqual(faster.compression_subscore_0_to_1, slower.compression_subscore_0_to_1)
            self.assertGreater(faster.score_unrounded, slower.score_unrounded)
            self.assertGreaterEqual(faster.score, slower.score)

        # 4) Compression monotonicity: smaller output_bytes strictly increases unrounded score
        output_grid = [4_800_000, 4_000_000, 3_400_000, 2_800_000, 2_200_000]
        comp_runs = [
            eb.compute_encoder_benchmark_score(
                input_bytes=5_000_000,
                output_bytes=out_b,
                pcm_bytes=5_000_000,
                elapsed_seconds=2.0,
                lossless_verified=True,
            )
            for out_b in output_grid
        ]
        for larger, smaller in zip(comp_runs, comp_runs[1:]):
            self.assertGreater(smaller.compression_subscore_0_to_1, larger.compression_subscore_0_to_1)
            self.assertEqual(smaller.speed_subscore_0_to_1, larger.speed_subscore_0_to_1)
            self.assertGreater(smaller.score_unrounded, larger.score_unrounded)
            self.assertGreaterEqual(smaller.score, larger.score)

        # 5) Failed verification NEVER receives a numeric score
        unverified = eb.compute_encoder_benchmark_score(
            input_bytes=5_000_000,
            output_bytes=2_500_000,
            pcm_bytes=5_000_000,
            elapsed_seconds=0.5,
            lossless_verified=False,
        )
        self.assertIsNone(unverified.score)
        self.assertIsNone(unverified.score_unrounded)

    def test_end_to_end_benchmark_preserves_source_writes_local_reports_and_surfaces_hwi(self) -> None:
        pcm, ch, sw, sr, _ = eb.build_deterministic_reference_pcm(duration_seconds=3.0, seed=20260412)
        src_wav = self.root / "user_source_track.wav"
        _write_wav_pcm(src_wav, pcm, channels=ch, sample_width=sw, sample_rate=sr)
        before_bytes = src_wav.read_bytes()
        before_sha = hashlib.sha256(before_bytes).hexdigest()

        hwi_mock = (
            "7ZLAF-HWINFO/1\n"
            "CPU: AMD Ryzen 7 7800X3D | cores: 8 | logical: 16\n"
        )
        reports_dir = self.root / "local_reports"
        res = eb.run_encoder_benchmark(
            self.core,
            src_wav,
            backend="v6_standard",
            profile="Insane",
            respect_ui_profile_gating=True,
            max_workers=2,
            max_excerpt_seconds=10.0,
            hwinfo_report=hwi_mock,
            work_dir=self.root,
            report_dir=reports_dir,
        )

        # Source file is untouched byte-for-byte
        self.assertEqual(hashlib.sha256(src_wav.read_bytes()).hexdigest(), before_sha)
        self.assertTrue(res.passed, res.error)
        self.assertTrue(res.lossless_verified)
        self.assertIsNone(res.error)
        self.assertIsNotNone(res.score)
        self.assertGreaterEqual(res.score, 1.0)
        self.assertLessEqual(res.score, 10.0)
        self.assertGreater(res.input_bytes, 0)
        self.assertGreater(res.output_bytes, 0)
        self.assertLess(res.output_bytes, res.input_bytes)
        self.assertGreater(res.compression_ratio, 1.0)
        self.assertGreater(res.throughput_mib_s, 0.0)
        self.assertEqual(res.pcm_sha256, res.decoded_pcm_sha256)

        # Profile gating & HWI metadata recorded accurately
        self.assertEqual(res.backend, "v6_standard")
        self.assertEqual(res.backend_label, "V6 - Standard (8 Threads mode)")
        self.assertEqual(res.stored_profile, "Insane")
        self.assertEqual(res.effective_profile, "Fast")
        self.assertFalse(res.profile_selection_enabled)
        self.assertEqual(res.logical_cpus, 16)
        self.assertEqual(res.logical_cpu_source, "hwi")
        self.assertIn("AMD Ryzen 7 7800X3D", res.cpu_models)

        # Human-readable raw log + structured JSON report written locally
        self.assertIn("7ZLAF Encoder Benchmark 0.0.6.0beta6", res.raw_log)
        self.assertIn("EXACT MATCH (SHA-256 + byte-for-byte verified)", res.raw_log)
        self.assertIn("not a universal", res.raw_log.lower())
        self.assertIsNotNone(res.txt_report_path)
        self.assertIsNotNone(res.json_report_path)
        txt_p = Path(res.txt_report_path)
        json_p = Path(res.json_report_path)
        self.assertTrue(txt_p.is_file())
        self.assertTrue(json_p.is_file())
        self.assertIn("Overall Score", txt_p.read_text(encoding="utf-8"))
        parsed_json = json.loads(json_p.read_text(encoding="utf-8"))
        self.assertEqual(parsed_json["score"], res.score)
        self.assertTrue(parsed_json["lossless_verified"])

        # Studio player helper run_studio_encoder_benchmark also succeeds on built-in synthetic signal
        studio_res = self.core.run_studio_encoder_benchmark(
            None,
            encoder_backend="v6_potato",
            profile="Aggressive v5 (Recommended — Best Balance)",
            work_dir=str(self.root),
            report_dir=str(reports_dir),
        )
        self.assertTrue(studio_res.passed, studio_res.error)
        self.assertEqual(studio_res.backend, "v6_potato")
        self.assertEqual(studio_res.effective_workers, 1)
        self.assertIsNotNone(studio_res.score)

    def test_failed_verification_silence_and_missing_input_award_no_score(self) -> None:
        # 1) Corrupted post-encode decode_7zlaf fails closed with score=None and explicit error
        pcm, ch, sw, sr, _ = eb.build_deterministic_reference_pcm(duration_seconds=2.0, seed=99)
        wav_path = self.root / "corrupt_check.wav"
        _write_wav_pcm(wav_path, pcm, channels=ch, sample_width=sw, sample_rate=sr)

        real_decode = self.core.decode_7zlaf

        def corrupted_decode(z7_file: str):
            meta, decoded = real_decode(z7_file)
            tampered = bytearray(decoded)
            tampered[0] ^= 0xFF
            return meta, bytes(tampered)

        with patch.object(self.core, "decode_7zlaf", side_effect=corrupted_decode):
            bad_res = eb.run_encoder_benchmark(
                self.core,
                wav_path,
                backend="v6_potato",
                work_dir=self.root,
            )
        self.assertFalse(bad_res.passed)
        self.assertFalse(bad_res.lossless_verified)
        self.assertIsNone(bad_res.score)
        self.assertIsNotNone(bad_res.error)
        self.assertIn("Lossless verification failed", bad_res.error)
        self.assertIn("Overall Score:       N/A", bad_res.raw_log)
        self.assertIn("Lossless Verify:     FAILED", bad_res.raw_log)

        # 2) Pure-silence WAV is rejected explicitly without awarding a misleading compression score
        silent_wav = self.root / "pure_silence.wav"
        _write_wav_pcm(silent_wav, b"\x00" * (44100 * 4), channels=2, sample_width=2, sample_rate=44100)
        silent_res = eb.run_encoder_benchmark(
            self.core,
            silent_wav,
            backend="v6_potato",
            work_dir=self.root,
        )
        self.assertFalse(silent_res.passed)
        self.assertIsNone(silent_res.score)
        self.assertIn("silence", (silent_res.error or "").lower())

        # 3) Missing file reports explicit error and awards no score
        missing_res = eb.run_encoder_benchmark(
            self.core,
            self.root / "does_not_exist.wav",
            backend="v6_standard",
            work_dir=self.root,
        )
        self.assertFalse(missing_res.passed)
        self.assertIsNone(missing_res.score)
        self.assertIn("does not exist", (missing_res.error or "").lower())

        # 4) Re-exports on low_end_encoder resolve cleanly without circular import
        self.assertIs(lee.run_encoder_benchmark, eb.run_encoder_benchmark)
        self.assertIs(lee.compute_encoder_benchmark_score, eb.compute_encoder_benchmark_score)
        self.assertEqual(lee.BENCHMARK_DISCLOSURE, eb.BENCHMARK_DISCLOSURE)


if __name__ == "__main__":
    unittest.main()
