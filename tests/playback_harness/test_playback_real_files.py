import lzma
from pathlib import Path
import struct
import tempfile
import types
import unittest
import unittest.mock
import zlib

import playback_real_files as harness
import test_playback


class RealFileHarnessTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        code = test_playback.load_playback_code(test_playback.SOURCES["Windows"])
        cls.player = types.SimpleNamespace(**code)

    def make_fixture(self, directory, pcm, width):
        path = Path(directory) / "01 - fixture.7ZLAF"
        frames = len(pcm) // width
        path.write_bytes(b"7ZLAF\x01" + struct.pack("<HHIQB", 1, width, 44100, frames, 0) + lzma.compress(pcm))
        return path

    def test_decodes_and_verifies_integer_sample_widths(self):
        fixtures = [(1, bytes([0, 128, 255])),
                    (2, struct.pack("<3h", -32768, 0, 32767)),
                    (3, bytes.fromhex("000080 000000 ffff7f")),
                    (4, struct.pack("<3i", -2147483648, 0, 2147483647))]
        with tempfile.TemporaryDirectory() as directory:
            for width, pcm in fixtures:
                with self.subTest(width=width):
                    path = self.make_fixture(directory, pcm, width)
                    crc = f"{zlib.crc32(pcm) & 0xFFFFFFFF:08X}"
                    meta, actual, _ = harness.test_file(self.player, path, {1: crc})
                    self.assertEqual((meta["sample_width"], actual), (width, crc))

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

    def test_missing_and_incorrect_checksums_fail(self):
        with tempfile.TemporaryDirectory() as directory:
            path = self.make_fixture(directory, struct.pack("<2h", 1, 2), 2)
            with self.assertRaisesRegex(ValueError, "No matching rip-log CRC"):
                harness.test_file(self.player, path, {})
            with self.assertRaisesRegex(ValueError, "PCM CRC32 mismatch"):
                harness.test_file(self.player, path, {1: "00000000"})

    def test_linux_source_demotes_mismatched_vendor_extensions(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            core = root / "vendor" / "numpy" / "_core"
            core.mkdir(parents=True)
            (core / "_multiarray_umath.cpython-999-x86_64-linux-gnu.so").write_bytes(b"")
            player_py = root / "7zlaf_player.py"
            player_py.write_text(
                "import os, sys\n"
                "v = os.path.join(os.path.dirname(os.path.abspath(__file__)), 'vendor')\n"
                "if v not in sys.path:\n"
                "    sys.path.insert(0, v)\n"
                "VENDOR_INDEX = sys.path.index(v)\n",
                encoding="utf-8",
            )
            saved_path = list(harness.sys.path)
            try:
                with unittest.mock.patch.dict(harness.SOURCES, {"linux": player_py}), \
                     unittest.mock.patch.object(harness.sys, "platform", "linux"):
                    mod = harness.load_player("linux")
                    self.assertEqual(mod.VENDOR_INDEX, len(harness.sys.path) - 1)
            finally:
                harness.sys.path[:] = saved_path
                harness.sys.modules.pop("7zlaf_player", None)


if __name__ == "__main__":
    unittest.main()
