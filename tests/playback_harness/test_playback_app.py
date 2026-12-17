"""Smoke tests for native playback harness wiring (no legacy player imports)."""

from pathlib import Path
import sys
import unittest

HARNESS_DIR = Path(__file__).resolve().parent
if str(HARNESS_DIR) not in sys.path:
    sys.path.insert(0, str(HARNESS_DIR))

import native_paths


ROOT = HARNESS_DIR.parents[1]


class NativePlaybackAppWiringTests(unittest.TestCase):
    def test_native_cli_resolution_helpers(self):
        # find may return None before build; require raises with a clear message
        found = native_paths.find_7zlaf_cli()
        if found is not None:
            self.assertTrue(found.is_file())
            self.assertEqual(native_paths.require_7zlaf_cli(), found)
        else:
            with self.assertRaises(FileNotFoundError):
                native_paths.require_7zlaf_cli()

    def test_build_scripts_prefer_native_cmake(self):
        linux = (ROOT / "tests" / "playback_harness" / "build_playback_linux.sh").read_text(encoding="utf-8")
        windows = (ROOT / "tests" / "playback_harness" / "build_playback_windows.ps1").read_text(encoding="utf-8")
        self.assertIn("scripts/build.py", linux)
        self.assertNotIn("python_classic", linux)
        self.assertNotIn("_7zlaf_fast.c", linux)
        self.assertIn("scripts\\build.py", windows.replace("/", "\\"))
        self.assertNotIn("python_classic", windows)
        self.assertNotIn("_7zlaf_fast", windows)
        self.assertNotIn("PyInstaller", windows)


if __name__ == "__main__":
    unittest.main()
