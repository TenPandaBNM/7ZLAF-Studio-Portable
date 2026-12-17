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


def _make_minimal_elf64() -> bytes:
    buf = bytearray(64)
    buf[0:4] = b"\x7fELF"
    buf[4] = 2  # ELFCLASS64
    buf[5] = 1  # ELFDATA2LSB
    buf[6] = 1  # EV_CURRENT
    struct.pack_into("<H", buf, 18, 0x3E)  # EM_X86_64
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

    def test_slint_qt_free_msi_stage_validates_cleanly_and_requires_rf_notice(self):
        with tempfile.TemporaryDirectory() as tmp:
            stage = Path(tmp) / "msi-stage-slint"
            (stage / "licenses").mkdir(parents=True)
            pe_stub = _make_minimal_pe64()
            (stage / "7ZLAF-Studio.exe").write_bytes(pe_stub)
            (stage / "7zlaf_core.dll").write_bytes(pe_stub)
            (stage / "7ZLAF-Studio-Uninstall.exe").write_bytes(pe_stub)
            # Missing Slint-Royalty-Free-2.0.txt is flagged
            errs_missing = audit_artifacts.validate_windows_msi_stage_platforms(stage)
            self.assertTrue(any("Slint-Royalty-Free-2.0.txt" in e for e in errs_missing))
            # Adding Slint RF notice yields 0 platform errors
            (stage / "licenses" / "Slint-Royalty-Free-2.0.txt").write_text(
                "Slint Royalty-Free Desktop 2.0\n", encoding="utf-8"
            )
            self.assertEqual(audit_artifacts.validate_windows_msi_stage_platforms(stage), [])
            rows = {Path(r["file"]).name: r for r in audit_artifacts.scan_windows_msi_stage(stage, stage)}
            self.assertEqual(rows["7ZLAF-Studio.exe"]["status"], "verified-first-party-mit-slint-rf")
            self.assertEqual(rows["7ZLAF-Studio-Uninstall.exe"]["status"], "verified-first-party-mit-static")
            self.assertEqual(rows["Slint-Royalty-Free-2.0.txt"]["status"], "bundled-license-or-spdx-notice")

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

    def test_linux_stage_classifies_wayland_qt_and_flags_x11_or_copyleft(self):
        with tempfile.TemporaryDirectory() as tmp:
            stage = Path(tmp) / "linux-stage"
            (stage / "usr" / "bin").mkdir(parents=True)
            (stage / "usr" / "lib").mkdir(parents=True)
            (stage / "usr" / "plugins" / "platforms").mkdir(parents=True)
            (stage / "usr" / "share" / "licenses" / "7zlaf-studio").mkdir(parents=True)
            elf_stub = _make_minimal_elf64()

            (stage / "usr" / "bin" / "7zlaf-studio").write_bytes(elf_stub)
            (stage / "usr" / "lib" / "libQt6Core.so.6").write_bytes(elf_stub)
            (stage / "usr" / "lib" / "libwebp.so.7").write_bytes(elf_stub)
            (stage / "usr" / "plugins" / "platforms" / "libqwayland-generic.so").write_bytes(elf_stub)
            (stage / "usr" / "plugins" / "platforms" / "libqxcb.so").write_bytes(elf_stub)
            (stage / "usr" / "lib" / "libQt6VirtualKeyboard.so.6").write_bytes(elf_stub)
            (stage / "usr" / "share" / "licenses" / "7zlaf-studio" / "qtbase-6.12.1.spdx").write_text(
                "SPDXVersion: SPDX-2.3\n", encoding="utf-8"
            )

            rows = {Path(r["file"]).name: r for r in audit_artifacts.scan_linux_stage(stage, stage)}
            self.assertEqual(rows["7zlaf-studio"]["status"], "verified-first-party-0bsd-mit-static")
            self.assertEqual(rows["libQt6Core.so.6"]["status"], "verified-lgpl-3.0-dynamic-qt6")
            self.assertEqual(rows["libqwayland-generic.so"]["status"], "verified-lgpl-3.0-dynamic-qt6")
            self.assertEqual(rows["libwebp.so.7"]["status"], "verified-permissive-linux-leaf")
            self.assertEqual(rows["qtbase-6.12.1.spdx"]["status"], "bundled-license-or-spdx-notice")
            self.assertEqual(rows["libqxcb.so"]["status"], "needs-review")
            self.assertEqual(rows["libQt6VirtualKeyboard.so.6"]["status"], "needs-review")

    def test_linux_slint_qt_free_stage_classifies_rf_cleanly(self):
        with tempfile.TemporaryDirectory() as tmp:
            stage = Path(tmp) / "linux-stage-slint"
            (stage / "usr" / "bin").mkdir(parents=True)
            (stage / "usr" / "share" / "licenses" / "7zlaf-studio").mkdir(parents=True)
            elf_stub = _make_minimal_elf64()
            (stage / "usr" / "bin" / "7zlaf-studio").write_bytes(elf_stub)
            (stage / "usr" / "bin" / "7zlaf-cli").write_bytes(elf_stub)
            (stage / "usr" / "share" / "licenses" / "7zlaf-studio" / "Slint-Royalty-Free-2.0.txt").write_text(
                "Slint Royalty-Free Desktop 2.0\n", encoding="utf-8"
            )
            (stage / "usr" / "share" / "licenses" / "7zlaf-studio" / "SVGRepo-Orchid-MIT.txt").write_text(
                "MIT License (Icons from SVG Repo)\n", encoding="utf-8"
            )
            rows = {Path(r["file"]).name: r for r in audit_artifacts.scan_linux_stage(stage, stage)}
            self.assertEqual(rows["7zlaf-studio"]["status"], "verified-first-party-mit-slint-rf")
            self.assertEqual(rows["7zlaf-cli"]["status"], "verified-first-party-0bsd-mit-static")
            self.assertEqual(rows["Slint-Royalty-Free-2.0.txt"]["status"], "bundled-license-or-spdx-notice")
            self.assertEqual(rows["SVGRepo-Orchid-MIT.txt"]["status"], "bundled-license-or-spdx-notice")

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
