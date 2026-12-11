"""Unit tests for scripts/audit_artifacts.py classification precedence and CLI exit codes."""

from __future__ import annotations

from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import unittest
import zipfile

REPO_ROOT = Path(__file__).resolve().parents[2]
SCRIPTS_DIR = REPO_ROOT / "scripts"
if str(SCRIPTS_DIR) not in sys.path:
    sys.path.insert(0, str(SCRIPTS_DIR))

import audit_artifacts  # noqa: E402


def _make_minimal_pe64() -> bytes:
    """Construct a minimal valid x86_64 PE header so parse_pe_info identifies arch=x86_64."""
    buf = bytearray(256)
    buf[0:2] = b"MZ"
    pe_off = 0x40
    struct.pack_into("<I", buf, 0x3C, pe_off)
    buf[pe_off : pe_off + 4] = b"PE\x00\x00"
    struct.pack_into("<H", buf, pe_off + 4, 0x8664)  # IMAGE_FILE_MACHINE_AMD64
    struct.pack_into("<H", buf, pe_off + 6, 0)       # NumberOfSections
    struct.pack_into("<H", buf, pe_off + 20, 112)    # SizeOfOptionalHeader
    struct.pack_into("<H", buf, pe_off + 24, 0x20B)  # PE32+
    return bytes(buf)


def _make_clean_apk(path: Path) -> None:
    with zipfile.ZipFile(path, "w") as zf:
        zf.writestr("META-INF/LICENSE.txt", "Apache License, Version 2.0\n")


class AuditArtifactsTests(unittest.TestCase):
    def test_msi_stage_without_qwindows_is_reported(self):
        with tempfile.TemporaryDirectory() as tmp:
            stage = Path(tmp) / "msi-stage"
            (stage / "platforms").mkdir(parents=True)
            pe_stub = _make_minimal_pe64()
            (stage / "platforms" / "qoffscreen.dll").write_bytes(pe_stub)
            errs = audit_artifacts.validate_windows_msi_stage_platforms(stage)
            self.assertTrue(any("qwindows.dll" in e for e in errs))

    def test_qt6_virtualkeyboard_and_tainted_binaries_flagged_before_prefix_allowlist(self):
        with tempfile.TemporaryDirectory() as tmp:
            stage = Path(tmp) / "msi-stage"
            stage.mkdir(parents=True)
            pe_stub = _make_minimal_pe64()
            (stage / "Qt6Core.dll").write_bytes(pe_stub)
            (stage / "Qt6VirtualKeyboard.dll").write_bytes(pe_stub)
            (stage / "7ZLAF-Studio.exe").write_bytes(pe_stub + b"\x00--enable-nonfree\x00")

            rows = {Path(r["file"]).name: r for r in audit_artifacts.scan_windows_msi_stage(stage, stage)}
            self.assertEqual(rows["Qt6Core.dll"]["status"], "verified-lgpl-3.0-dynamic-qt6")
            self.assertEqual(rows["Qt6VirtualKeyboard.dll"]["status"], "needs-review")
            self.assertIn("known_copyleft_name", rows["Qt6VirtualKeyboard.dll"]["hits"])
            self.assertEqual(rows["7ZLAF-Studio.exe"]["status"], "needs-review")
            self.assertIn("nonfree_flag", rows["7ZLAF-Studio.exe"]["hits"])

    def test_cli_exits_nonzero_on_needs_review_and_missing_stage(self):
        script = SCRIPTS_DIR / "audit_artifacts.py"
        with tempfile.TemporaryDirectory() as tmp:
            tdir = Path(tmp)
            out_dir = tdir / "out"
            apk = tdir / "clean.apk"
            _make_clean_apk(apk)

            # 1. Missing msi-stage without --allow-missing must fail with exit code 1
            missing_stage = tdir / "nonexistent-msi-stage"
            res_missing = subprocess.run(
                [sys.executable, str(script), "--msi-stage", str(missing_stage), "--apk", str(apk), "--out-dir", str(out_dir)],
                capture_output=True,
                text=True,
            )
            self.assertEqual(res_missing.returncode, 1, res_missing.stderr)

            # 2. Missing msi-stage WITH --allow-missing succeeds when remaining inputs are clean
            res_allowed = subprocess.run(
                [
                    sys.executable,
                    str(script),
                    "--msi-stage",
                    str(missing_stage),
                    "--apk",
                    str(apk),
                    "--out-dir",
                    str(out_dir),
                    "--allow-missing",
                ],
                capture_output=True,
                text=True,
            )
            self.assertEqual(res_allowed.returncode, 0, res_allowed.stderr)

            # 3. Stage missing qwindows.dll must exit with returncode == 1
            stage = tdir / "msi-stage"
            (stage / "platforms").mkdir(parents=True)
            pe_stub = _make_minimal_pe64()
            (stage / "platforms" / "qoffscreen.dll").write_bytes(pe_stub)
            res_no_qwindows = subprocess.run(
                [sys.executable, str(script), "--msi-stage", str(stage), "--apk", str(apk), "--out-dir", str(out_dir)],
                capture_output=True,
                text=True,
            )
            self.assertEqual(res_no_qwindows.returncode, 1, res_no_qwindows.stderr)
            self.assertIn("qwindows.dll", res_no_qwindows.stderr)

            # 4. Stage containing Qt6VirtualKeyboard.dll must exit with returncode == 1
            (stage / "platforms" / "qwindows.dll").write_bytes(pe_stub)
            (stage / "Qt6Core.dll").write_bytes(pe_stub)
            (stage / "Qt6VirtualKeyboard.dll").write_bytes(pe_stub)
            res_flagged = subprocess.run(
                [sys.executable, str(script), "--msi-stage", str(stage), "--apk", str(apk), "--out-dir", str(out_dir)],
                capture_output=True,
                text=True,
            )
            self.assertEqual(res_flagged.returncode, 1, res_flagged.stdout + res_flagged.stderr)
            self.assertIn("Qt6VirtualKeyboard.dll", res_flagged.stdout)

            # 5. Removing Qt6VirtualKeyboard.dll (and dev-only qoffscreen) yields exit code 0
            (stage / "Qt6VirtualKeyboard.dll").unlink()
            (stage / "platforms" / "qoffscreen.dll").unlink(missing_ok=True)
            res_clean = subprocess.run(
                [sys.executable, str(script), "--msi-stage", str(stage), "--apk", str(apk), "--out-dir", str(out_dir)],
                capture_output=True,
                text=True,
            )
            self.assertEqual(res_clean.returncode, 0, res_clean.stdout + res_clean.stderr)


if __name__ == "__main__":
    unittest.main()
