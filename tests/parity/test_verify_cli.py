"""`7zlaf-cli verify` must report a bit-exact round trip and notice tampering."""

from __future__ import annotations

import json
import math
import os
from pathlib import Path
import struct
import subprocess
import tempfile
import unittest
import wave

REPO_ROOT = Path(__file__).resolve().parent.parent.parent
CLI = REPO_ROOT / "build" / ("7zlaf-cli.exe" if os.name == "nt" else "7zlaf-cli")


def _write_wav(path: Path, *, bits: int, frames: int = 44100 * 2, channels: int = 2) -> None:
    rate = 44100
    out = bytearray()
    seed = 12345
    for n in range(frames):
        for c in range(channels):
            seed = (seed * 1103515245 + 12345) & 0x7FFFFFFF
            noise = ((seed >> 8) & 0xFF) - 128
            tone = math.sin(2 * math.pi * (330 + 110 * c) * n / rate) * 0.5
            if bits == 16:
                out += struct.pack("<h", max(-32768, min(32767, int(tone * 30000) + noise)))
            else:
                v = max(-8388608, min(8388607, int(tone * 7_000_000) + noise * 40))
                out += struct.pack("<i", v)[:3]
    with wave.open(str(path), "wb") as wf:
        wf.setnchannels(channels)
        wf.setsampwidth(bits // 8)
        wf.setframerate(rate)
        wf.writeframes(bytes(out))


@unittest.skipUnless(CLI.is_file(), "build 7zlaf-cli first (python scripts/build.py)")
class VerifyCommandTests(unittest.TestCase):
    def run_verify(self, path: Path, *extra: str) -> tuple[int, dict]:
        proc = subprocess.run([str(CLI), "verify", str(path), "--json", *extra], capture_output=True, text=True)
        line = proc.stdout.strip().splitlines()[-1] if proc.stdout.strip() else "{}"
        return proc.returncode, json.loads(line)

    def test_round_trip_is_bit_exact_for_16_and_24_bit(self):
        with tempfile.TemporaryDirectory() as tmp:
            for bits in (16, 24):
                wav = Path(tmp) / f"t{bits}.wav"
                _write_wav(wav, bits=bits)
                code, res = self.run_verify(wav, "--tamper")
                self.assertEqual(code, 0, res)
                self.assertTrue(res["bit_exact"])
                self.assertEqual(res["source_sha256"], res["decoded_sha256"])
                self.assertEqual(res["sample_width"], bits // 8)
                self.assertGreater(res["tamper_trials"], 0)
                self.assertGreater(res["tamper_detected"], 0, "single-bit corruption must be noticed")

    def test_directory_mode_and_missing_file_exit_codes(self):
        with tempfile.TemporaryDirectory() as tmp:
            _write_wav(Path(tmp) / "a.wav", bits=16, frames=22050)
            _write_wav(Path(tmp) / "b.wav", bits=16, frames=22050, channels=1)
            proc = subprocess.run([str(CLI), "verify", tmp, "--json"], capture_output=True, text=True)
            self.assertEqual(proc.returncode, 0, proc.stderr)
            rows = [json.loads(l) for l in proc.stdout.strip().splitlines()]
            self.assertEqual(len(rows), 2)
            self.assertTrue(all(r["bit_exact"] for r in rows))
        missing = subprocess.run([str(CLI), "verify", str(Path(tmp) / "nope.wav")], capture_output=True, text=True)
        self.assertNotEqual(missing.returncode, 0)


if __name__ == "__main__":
    unittest.main()
