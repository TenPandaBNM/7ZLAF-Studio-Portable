"""Native headless playback harness tests (Phase 5.3 — prefers 7zlaf-cli null sink).

Run from the repository root with:
  python -m unittest discover -s tests/playback_harness -p "test_playback.py" -v
"""

from __future__ import annotations

import json
import os
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import unittest
import wave

HARNESS_DIR = Path(__file__).resolve().parent
if str(HARNESS_DIR) not in sys.path:
    sys.path.insert(0, str(HARNESS_DIR))

import native_paths


ROOT = HARNESS_DIR.parents[1]
FIXTURE_DIR = ROOT / "tests" / "parity" / "fixtures" / "legacy_v0"


def _write_sine_wav(path: Path, *, frames: int = 2048, rate: int = 44100, channels: int = 2) -> None:
    pcm = bytearray()
    for t in range(frames):
        # Simple deterministic ramp for non-silent peak/RMS checks
        v = int((t % 256) * 100) - 12800
        v = max(-32768, min(32767, v))
        for _ in range(channels):
            pcm.extend(struct.pack("<h", v))
    with wave.open(str(path), "wb") as wf:
        wf.setnchannels(channels)
        wf.setsampwidth(2)
        wf.setframerate(rate)
        wf.writeframes(bytes(pcm))


def _run_headless(path: Path, *, sink: str = "null") -> dict:
    cli = native_paths.require_7zlaf_cli()
    with tempfile.TemporaryDirectory() as tmp:
        out = Path(tmp) / "metrics.json"
        proc = subprocess.run(
            [str(cli), "--headless-playback-test", str(path), "--sink", sink, "--json-out", str(out)],
            capture_output=True,
            text=True,
            encoding="utf-8",
            errors="replace",
        )
        if not out.is_file():
            raise AssertionError(
                f"headless-playback-test produced no JSON (rc={proc.returncode}): "
                f"stdout={proc.stdout!r} stderr={proc.stderr!r}"
            )
        metrics = json.loads(out.read_text(encoding="utf-8"))
        metrics["_returncode"] = proc.returncode
        metrics["_stderr"] = proc.stderr
        return metrics


class NativeHeadlessPlaybackTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.cli = native_paths.find_7zlaf_cli()
        if cls.cli is None:
            raise unittest.SkipTest(
                "Native 7zlaf-cli not built yet; run scripts/build.py or "
                "tests/playback_harness/build_playback_*.{sh,ps1}"
            )

    def test_wav_null_sink_completes_without_underruns(self):
        with tempfile.TemporaryDirectory() as tmp:
            wav = Path(tmp) / "tone.wav"
            _write_sine_wav(wav, frames=4096)
            metrics = _run_headless(wav, sink="null")
        self.assertEqual(metrics["_returncode"], 0, metrics.get("_stderr"))
        self.assertEqual(metrics["status"], "ok")
        self.assertEqual(metrics["sink"], "null")
        self.assertEqual(metrics["decoded_frames"], 4096)
        self.assertTrue(metrics["seek_ok"])
        self.assertEqual(metrics["underruns"], 0)
        self.assertGreater(metrics["peak"], 0.0)

    def test_legacy_v0_fixture_null_sink(self):
        fixture = FIXTURE_DIR / "c_major_16_44100_stereo_potato.7zlaf"
        if not fixture.is_file():
            self.fail(f"Required golden fixture missing: {fixture}")
        metrics = _run_headless(fixture, sink="null")
        self.assertEqual(metrics["_returncode"], 0, metrics.get("_stderr"))
        self.assertEqual(metrics["status"], "ok")
        self.assertEqual(metrics["decoded_frames"], 8000)
        self.assertEqual(metrics["underruns"], 0)
        self.assertTrue(metrics["seek_ok"])
        self.assertEqual(len(metrics["pcm_sha256"]), 64)

    def test_corrupt_input_fails_gracefully(self):
        with tempfile.TemporaryDirectory() as tmp:
            bad = Path(tmp) / "bad.7zlaf"
            bad.write_bytes(b"not a 7ZLAF file")
            cli = native_paths.require_7zlaf_cli()
            proc = subprocess.run(
                [str(cli), "--headless-playback-test", str(bad), "--sink", "null"],
                capture_output=True,
                text=True,
                encoding="utf-8",
                errors="replace",
            )
        self.assertNotEqual(proc.returncode, 0)

    def test_cli_help_lists_headless_flag(self):
        cli = native_paths.require_7zlaf_cli()
        proc = subprocess.run([str(cli)], capture_output=True, text=True, encoding="utf-8", errors="replace")
        combined = (proc.stdout or "") + (proc.stderr or "")
        self.assertIn("headless-playback-test", combined)


if __name__ == "__main__":
    unittest.main()
