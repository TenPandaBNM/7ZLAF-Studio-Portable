"""Unit tests for native real-file playback harness helpers."""

from pathlib import Path
import struct
import sys
import tempfile
import unittest
import wave
import zlib

HARNESS_DIR = Path(__file__).resolve().parent
if str(HARNESS_DIR) not in sys.path:
    sys.path.insert(0, str(HARNESS_DIR))

import native_paths
import playback_real_files as harness


class RealFileHarnessTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.cli = native_paths.find_7zlaf_cli()
        if cls.cli is None:
            raise unittest.SkipTest("Native 7zlaf-cli not built yet")

    def _write_wav(self, directory: Path, name: str, pcm: bytes, *, width: int = 2) -> Path:
        path = directory / name
        frames = len(pcm) // width
        with wave.open(str(path), "wb") as wf:
            wf.setnchannels(1)
            wf.setsampwidth(width)
            wf.setframerate(44100)
            wf.writeframes(pcm)
        # Convert WAV → .7zlaf via CLI for CRC tests that expect .7zlaf names
        out = directory / (path.stem + ".7zlaf")
        # Prefer encoding only when we need .7zlaf; for CRC tests use native encode
        import subprocess

        proc = subprocess.run(
            [str(self.cli), "encode", str(path), str(out), "--backend", "v6_potato", "-f"],
            capture_output=True,
            text=True,
            encoding="utf-8",
            errors="replace",
        )
        if proc.returncode != 0 or not out.is_file():
            raise RuntimeError(f"encode failed: {proc.stderr}")
        return out

    def test_rip_log_checksums_and_errors(self):
        with tempfile.TemporaryDirectory() as directory:
            log = Path(directory) / "rip_log.txt"
            log.write_text("Track 01 (title): 100.00% | CRC32=abcdef01 | OK\n", encoding="utf-8")
            self.assertEqual(harness.read_rip_crcs(log), {1: "ABCDEF01"})
            log.write_text("Track 01: CRC32=ABCDEF01\nTrack 01: CRC32=ABCDEF01\n", encoding="utf-8")
            with self.assertRaisesRegex(ValueError, "Duplicate track"):
                harness.read_rip_crcs(log)
            log.write_text("no checksums\n", encoding="utf-8")
            with self.assertRaisesRegex(ValueError, "No track CRC32"):
                harness.read_rip_crcs(log)

    def test_null_sink_decode_and_optional_crc(self):
        pcm = struct.pack("<256h", *range(-128, 128))
        with tempfile.TemporaryDirectory() as directory:
            path = self._write_wav(Path(directory), "01 - fixture.wav", pcm)
            # Rename to match rip-log track pattern
            named = Path(directory) / "01 - fixture.7zlaf"
            if path != named:
                path.replace(named)
                path = named
            crc = f"{zlib.crc32(pcm) & 0xFFFFFFFF:08X}"
            metrics = harness.test_file(self.cli, path, {1: crc}, "null")
            self.assertEqual(metrics["status"], "ok")
            self.assertEqual(metrics.get("pcm_crc32"), crc)
            self.assertEqual(metrics["underruns"], 0)

    def test_missing_and_incorrect_checksums_fail(self):
        pcm = struct.pack("<64h", *([100] * 64))
        with tempfile.TemporaryDirectory() as directory:
            path = self._write_wav(Path(directory), "01 - fixture.wav", pcm)
            named = Path(directory) / "01 - fixture.7zlaf"
            if path != named:
                path.replace(named)
                path = named
            with self.assertRaisesRegex(ValueError, "No matching rip-log CRC"):
                harness.test_file(self.cli, path, {}, "null")
            with self.assertRaisesRegex(ValueError, "PCM CRC32 mismatch"):
                harness.test_file(self.cli, path, {1: "00000000"}, "null")


if __name__ == "__main__":
    unittest.main()
