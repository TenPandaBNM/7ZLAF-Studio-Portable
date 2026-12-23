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


def _make_elf64_with_metadata(
    *,
    soname: str = "libtest.so",
    dt_needed: list[str] | None = None,
    add_sht_relr: bool = False,
    dt_relr_tag: int | None = None,
    undef_symbols: list[tuple[str, int]] | None = None,
) -> bytes:
    """Build a synthetic valid ELF64 binary with .dynstr, .dynamic, .dynsym and optional RELR."""
    dt_needed = dt_needed or []
    undef_symbols = undef_symbols or []

    dynstr = bytearray(b"\x00")

    def add_str(s: str) -> int:
        off = len(dynstr)
        dynstr.extend(s.encode("utf-8") + b"\x00")
        return off

    soname_off = add_str(soname) if soname else 0
    needed_offs = [add_str(dep) for dep in dt_needed]
    sym_offs = [(add_str(name), bind) for name, bind in undef_symbols]

    dynamic = bytearray()
    if soname:
        dynamic.extend(struct.pack("<qQ", 14, soname_off))  # DT_SONAME
    for noff in needed_offs:
        dynamic.extend(struct.pack("<qQ", 1, noff))  # DT_NEEDED
    if dt_relr_tag is not None:
        dynamic.extend(struct.pack("<qQ", dt_relr_tag, 0x1000))
    dynamic.extend(struct.pack("<qQ", 0, 0))  # DT_NULL

    dynsym = bytearray()
    dynsym.extend(b"\x00" * 24)  # STN_UNDEF
    for soff, bind in sym_offs:
        st_info = (bind << 4) | 0x2  # STT_FUNC
        dynsym.extend(struct.pack("<IBBHQQ", soff, st_info, 0, 0, 0, 0))

    header_size = 64
    dynstr_off = header_size
    dynamic_off = dynstr_off + len(dynstr)
    dynsym_off = dynamic_off + len(dynamic)
    relr_off = dynsym_off + len(dynsym)
    relr_data = b"\x00" * 8 if add_sht_relr else b""
    shoff = relr_off + len(relr_data)

    # Section headers: NULL, .dynstr (idx 1), .dynamic (idx 2), .dynsym (idx 3), optional .relr.dyn (idx 4)
    sh_entries = [
        (0, 0, 0, 0, 0),  # SHT_NULL
        (3, dynstr_off, len(dynstr), 0, 0),  # SHT_STRTAB
        (6, dynamic_off, len(dynamic), 1, 16),  # SHT_DYNAMIC -> link .dynstr
        (11, dynsym_off, len(dynsym), 1, 24),  # SHT_DYNSYM -> link .dynstr
    ]
    if add_sht_relr:
        sh_entries.append((0x6FFFFF00, relr_off, len(relr_data), 0, 8))

    sh_bytes = bytearray()
    for sh_type, off, sz, link, entsize in sh_entries:
        sh_bytes.extend(
            struct.pack(
                "<IIQQQQIIQQ",
                0,  # sh_name
                sh_type,
                0,  # sh_flags
                0,  # sh_addr
                off,
                sz,
                link,
                0,  # sh_info
                8,  # sh_addralign
                entsize,
            )
        )

    ehdr = bytearray(64)
    ehdr[0:4] = b"\x7fELF"
    ehdr[4] = 2  # ELFCLASS64
    ehdr[5] = 1  # ELFDATA2LSB
    ehdr[6] = 1  # EV_CURRENT
    struct.pack_into("<H", ehdr, 16, 3)  # ET_DYN
    struct.pack_into("<H", ehdr, 18, 0xB7)  # EM_AARCH64
    struct.pack_into("<I", ehdr, 20, 1)  # EV_CURRENT
    struct.pack_into("<Q", ehdr, 40, shoff)
    struct.pack_into("<H", ehdr, 52, 64)  # e_ehsize
    struct.pack_into("<H", ehdr, 58, 64)  # e_shentsize
    struct.pack_into("<H", ehdr, 60, len(sh_entries))  # e_shnum
    return bytes(ehdr) + bytes(dynstr) + bytes(dynamic) + bytes(dynsym) + relr_data + bytes(sh_bytes)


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
            (stage / "7zlaf-cli.exe").write_bytes(pe_stub)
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
            self.assertEqual(rows["7zlaf-cli.exe"]["status"], "verified-first-party-0bsd-mit-static")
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

    def test_scan_rust_cargo_lock_real_repo_has_zero_copyleft(self):
        lock_path = REPO_ROOT / "android" / "rust" / "zlaf_symphonia_jni" / "Cargo.lock"
        rows = audit_artifacts.scan_rust_cargo_lock(lock_path)
        self.assertEqual(len(rows), 56)
        needs_review = [r for r in rows if r["status"] == "needs-review"]
        self.assertEqual(needs_review, [], f"Unexpected needs-review crates: {needs_review}")
        mpl_rows = [r for r in rows if r["status"] == "verified-mpl-2.0-isolated"]
        self.assertEqual(len(mpl_rows), 14)  # 1 local + 13 Symphonia MPL-2.0 crates
        perm_rows = [r for r in rows if r["status"] == "verified-permissive-rust-crate"]
        self.assertEqual(len(perm_rows), 42)

    def test_scan_rust_cargo_lock_fails_closed_on_copyleft_and_unknown(self):
        with tempfile.TemporaryDirectory() as tmp:
            lock_path = Path(tmp) / "Cargo.lock"
            lock_path.write_text(
                'version = 4\n\n'
                '[[package]]\nname = "good_mit"\nversion = "1.0.0"\n\n'
                '[[package]]\nname = "good_mpl"\nversion = "2.0.0"\n\n'
                '[[package]]\nname = "bad_gpl"\nversion = "0.1.0"\n\n'
                '[[package]]\nname = "bad_lgpl"\nversion = "0.2.0"\n\n'
                '[[package]]\nname = "bad_agpl"\nversion = "0.3.0"\n\n'
                '[[package]]\nname = "bad_sspl"\nversion = "0.4.0"\n\n'
                '[[package]]\nname = "unknown_pkg"\nversion = "0.5.0"\n',
                encoding="utf-8",
            )
            meta = {
                ("good_mit", "1.0.0"): "MIT OR Apache-2.0",
                ("good_mpl", "2.0.0"): "MPL-2.0",
                ("bad_gpl", "0.1.0"): "GPL-3.0-or-later",
                ("bad_lgpl", "0.2.0"): "MIT OR LGPL-2.1",
                ("bad_agpl", "0.3.0"): "AGPL-3.0-only",
                ("bad_sspl", "0.4.0"): "SSPL-1.0",
            }
            rows = {
                r["soname"]: r
                for r in audit_artifacts.scan_rust_cargo_lock(
                    lock_path, report_path=Path(tmp) / "nonexistent.md", cargo_metadata_licenses=meta
                )
            }
            self.assertEqual(rows["good_mit"]["status"], "verified-permissive-rust-crate")
            self.assertEqual(rows["good_mpl"]["status"], "verified-mpl-2.0-isolated")
            for bad in ("bad_gpl", "bad_lgpl", "bad_agpl", "bad_sspl", "unknown_pkg"):
                self.assertEqual(rows[bad]["status"], "needs-review", f"{bad} must fail closed")

    def test_apk_api26_elf_rejects_relr_and_bad_dt_needed(self):
        with tempfile.TemporaryDirectory() as tmp:
            apk = Path(tmp) / "test.apk"
            relr_sec_so = _make_elf64_with_metadata(
                soname="librelr_sec.so",
                dt_needed=["libc.so"],
                add_sht_relr=True,
            )
            relr_dyn_so = _make_elf64_with_metadata(
                soname="librelr_dyn.so",
                dt_needed=["libc.so"],
                dt_relr_tag=0x6FFFE000,
            )
            bad_needed_so = _make_elf64_with_metadata(
                soname="libbad_dep.so",
                dt_needed=["libc.so", "libstdc++.so.6"],
            )
            with zipfile.ZipFile(apk, "w") as zf:
                zf.writestr("lib/arm64-v8a/librelr_sec.so", relr_sec_so)
                zf.writestr("lib/arm64-v8a/librelr_dyn.so", relr_dyn_so)
                zf.writestr("lib/arm64-v8a/libbad_dep.so", bad_needed_so)
            rows = {Path(r["file"]).name: r for r in audit_artifacts.scan_apk_entries(apk, "test.apk")}
            self.assertEqual(rows["librelr_sec.so"]["status"], "needs-review")
            self.assertIn("api26_relr_present", rows["librelr_sec.so"]["hits"])
            self.assertEqual(rows["librelr_dyn.so"]["status"], "needs-review")
            self.assertIn("api26_relr_present", rows["librelr_dyn.so"]["hits"])
            self.assertEqual(rows["libbad_dep.so"]["status"], "needs-review")
            self.assertIn("disallowed_dt_needed", rows["libbad_dep.so"]["hits"])
            self.assertIn("libstdc++.so.6", rows["libbad_dep.so"]["flagged_deps"])

    def test_apk_api26_elf_allows_weak_getrandom_but_rejects_strong_getrandom_and_fdsan(self):
        with tempfile.TemporaryDirectory() as tmp:
            apk = Path(tmp) / "sym.apk"
            weak_so = _make_elf64_with_metadata(
                soname="libzlaf_symphonia_jni.so",
                dt_needed=["libc.so", "libdl.so", "libm.so"],
                undef_symbols=[("getrandom", 2)],  # STB_WEAK optional Rust std probe
            )
            strong_so = _make_elf64_with_metadata(
                soname="libstrong.so",
                dt_needed=["libc.so"],
                undef_symbols=[("getrandom", 1)],  # STB_GLOBAL must fail closed
            )
            fdsan_so = _make_elf64_with_metadata(
                soname="libfdsan.so",
                dt_needed=["libc.so"],
                undef_symbols=[("android_fdsan_create_owner_tag", 1)],
            )
            with zipfile.ZipFile(apk, "w") as zf:
                zf.writestr("assets/OPEN_SOURCE_LICENSES.txt", "Mozilla Public License Version 2.0\n")
                zf.writestr("lib/arm64-v8a/libzlaf_symphonia_jni.so", weak_so)
                zf.writestr("lib/arm64-v8a/libstrong.so", strong_so)
                zf.writestr("lib/arm64-v8a/libfdsan.so", fdsan_so)
            rows = {Path(r["file"]).name: r for r in audit_artifacts.scan_apk_entries(apk, "sym.apk")}
            self.assertEqual(rows["libzlaf_symphonia_jni.so"]["status"], "verified-mpl-2.0-file-level-isolated")
            self.assertIn("weak optional Bionic probe", rows["libzlaf_symphonia_jni.so"]["evidence"])
            self.assertEqual(rows["libstrong.so"]["status"], "needs-review")
            self.assertIn("post_api26_strong_undef", rows["libstrong.so"]["hits"])
            self.assertEqual(rows["libfdsan.so"]["status"], "needs-review")
            self.assertIn("post_api26_strong_undef", rows["libfdsan.so"]["hits"])

    def test_apk_classifies_v7_and_symphonia_and_requires_mpl_notice(self):
        with tempfile.TemporaryDirectory() as tmp:
            v7_so = _make_elf64_with_metadata(
                soname="lib7zlaf_v7_jni.so",
                dt_needed=["libc.so", "libm.so", "libdl.so", "liblog.so"],
            )
            sym_so = _make_elf64_with_metadata(
                soname="libzlaf_symphonia_jni.so",
                dt_needed=["libc.so", "libm.so", "libdl.so"],
            )
            apk_with_mpl = Path(tmp) / "with_mpl.apk"
            with zipfile.ZipFile(apk_with_mpl, "w") as zf:
                zf.writestr("assets/OPEN_SOURCE_LICENSES.txt", "Mozilla Public License Version 2.0\nMIT License\n")
                zf.writestr("lib/arm64-v8a/lib7zlaf_v7_jni.so", v7_so)
                zf.writestr("lib/arm64-v8a/libzlaf_symphonia_jni.so", sym_so)
            rows_ok = {Path(r["file"]).name: r for r in audit_artifacts.scan_apk_entries(apk_with_mpl, "with_mpl.apk")}
            self.assertEqual(rows_ok["lib7zlaf_v7_jni.so"]["status"], "verified-first-party-mit-0bsd-static")
            self.assertEqual(rows_ok["libzlaf_symphonia_jni.so"]["status"], "verified-mpl-2.0-file-level-isolated")

            apk_no_mpl = Path(tmp) / "no_mpl.apk"
            with zipfile.ZipFile(apk_no_mpl, "w") as zf:
                zf.writestr("assets/OPEN_SOURCE_LICENSES.txt", "MIT License\n")
                zf.writestr("lib/arm64-v8a/lib7zlaf_v7_jni.so", v7_so)
                zf.writestr("lib/arm64-v8a/libzlaf_symphonia_jni.so", sym_so)
            rows_missing = {Path(r["file"]).name: r for r in audit_artifacts.scan_apk_entries(apk_no_mpl, "no_mpl.apk")}
            self.assertEqual(rows_missing["lib7zlaf_v7_jni.so"]["status"], "verified-first-party-mit-0bsd-static")
            self.assertEqual(rows_missing["libzlaf_symphonia_jni.so"]["status"], "needs-review")
            self.assertIn("missing_mpl_2_0_notice", rows_missing["libzlaf_symphonia_jni.so"]["hits"])

    def test_apk_api26_elf_allows_weak_memfd_create_but_rejects_strong(self):
        with tempfile.TemporaryDirectory() as tmp:
            apk = Path(tmp) / "v7.apk"
            weak_v7 = _make_elf64_with_metadata(
                soname="lib7zlaf_v7_jni.so",
                dt_needed=["libc.so", "libm.so", "libdl.so", "liblog.so"],
                undef_symbols=[("memfd_create", 2)],  # STB_WEAK optional NDK probe
            )
            strong_v7 = _make_elf64_with_metadata(
                soname="libstrong_memfd.so",
                dt_needed=["libc.so"],
                undef_symbols=[("memfd_create", 1)],  # STB_GLOBAL must fail closed
            )
            with zipfile.ZipFile(apk, "w") as zf:
                zf.writestr("lib/arm64-v8a/lib7zlaf_v7_jni.so", weak_v7)
                zf.writestr("lib/arm64-v8a/libstrong_memfd.so", strong_v7)
            rows = {Path(r["file"]).name: r for r in audit_artifacts.scan_apk_entries(apk, "v7.apk")}
            self.assertEqual(rows["lib7zlaf_v7_jni.so"]["status"], "verified-first-party-mit-0bsd-static")
            self.assertIn("memfd_create", rows["lib7zlaf_v7_jni.so"]["evidence"])
            self.assertEqual(rows["libstrong_memfd.so"]["status"], "needs-review")
            self.assertIn("post_api26_strong_undef", rows["libstrong_memfd.so"]["hits"])

    def test_open_source_licenses_strips_verbatim_mpl2_only(self):
        mpl_text = (REPO_ROOT / "android" / "rust" / "zlaf_symphonia_jni" / "LICENSE-MPL-2.0").read_text(
            encoding="utf-8"
        )
        with tempfile.TemporaryDirectory() as tmp:
            apk_clean = Path(tmp) / "clean_mpl.apk"
            with zipfile.ZipFile(apk_clean, "w") as zf:
                zf.writestr("assets/OPEN_SOURCE_LICENSES.txt", f"MIT License\n\n{mpl_text}\n")
            rows_clean = {Path(r["file"]).name: r for r in audit_artifacts.scan_apk_entries(apk_clean, "clean_mpl.apk")}
            self.assertNotEqual(rows_clean["OPEN_SOURCE_LICENSES.txt"]["status"], "needs-review")
            self.assertNotIn("gpl_mention", rows_clean["OPEN_SOURCE_LICENSES.txt"]["hits"])
            self.assertNotIn("lgpl_mention", rows_clean["OPEN_SOURCE_LICENSES.txt"]["hits"])

            apk_extra_gpl = Path(tmp) / "extra_gpl.apk"
            with zipfile.ZipFile(apk_extra_gpl, "w") as zf:
                zf.writestr(
                    "assets/OPEN_SOURCE_LICENSES.txt",
                    f"MIT License\n\n{mpl_text}\nSome dependency: GNU General Public License v3\n",
                )
            rows_bad = {Path(r["file"]).name: r for r in audit_artifacts.scan_apk_entries(apk_extra_gpl, "extra_gpl.apk")}
            self.assertEqual(rows_bad["OPEN_SOURCE_LICENSES.txt"]["status"], "needs-review")
            self.assertIn("gpl_mention", rows_bad["OPEN_SOURCE_LICENSES.txt"]["hits"])


if __name__ == "__main__":
    unittest.main()
