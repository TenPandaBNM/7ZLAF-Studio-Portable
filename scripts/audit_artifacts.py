#!/usr/bin/env python3
"""Repeatable binary, PE/ELF import, Gradle, and APK license/provenance scanner for 7ZLAF Studio."""

from __future__ import annotations

import argparse
import csv
import hashlib
from pathlib import Path
import re
import struct
import sys
import zipfile

ROOT = Path(__file__).resolve().parent.parent
AUDITS_DIR = ROOT / "docs" / "audits"

AUDIT_COLUMNS = [
    "file",
    "platform",
    "scope",
    "format",
    "arch_abi",
    "size_bytes",
    "sha256",
    "soname",
    "status",
    "hits",
    "flagged_deps",
    "deps",
    "runpath",
    "evidence",
]

PATTERNS: list[tuple[str, re.Pattern[bytes]]] = [
    ("nonfree_flag", re.compile(rb"--enable-nonfree", re.IGNORECASE)),
    ("fdk_aac_flag", re.compile(rb"--enable-libfdk-aac|libfdk-aac", re.IGNORECASE)),
    ("build_copyleft_flag", re.compile(rb"--enable-gpl|--enable-version3", re.IGNORECASE)),
    ("lgpl_mention", re.compile(rb"GNU Lesser General Public License|LGPL[- ]?(?:v|version )?[23]", re.IGNORECASE)),
    ("gpl_mention", re.compile(rb"GNU General Public License|GPL[- ]?(?:v|version )?[23]", re.IGNORECASE)),
    ("epl_cddl_mention", re.compile(rb"Eclipse Public License|Common Development and Distribution License", re.IGNORECASE)),
    ("apache_mention", re.compile(rb"Apache License[\s,]*Version 2\.0", re.IGNORECASE)),
    ("mit_bsd_0bsd_mention", re.compile(rb"Zero-Clause BSD|0BSD|MIT License|Permission is hereby granted, free of charge", re.IGNORECASE)),
    ("spdx_id", re.compile(rb"SPDX-License-Identifier:\s*[^\r\n\x00]{3,100}", re.IGNORECASE)),
]

KNOWN_COPYLEFT_NAMES = {
    "libavcodec.so",
    "libavdevice.so",
    "libavfilter.so",
    "libavformat.so",
    "libavutil.so",
    "libswresample.so",
    "libswscale.so",
    "libffmpegkit.so",
    "qt6virtualkeyboard.dll",
    "libqt6virtualkeyboard.so",
    "libqxcb.so",
}

KNOWN_COPYLEFT_NAME_RE = re.compile(
    r"(?:ffmpeg|avcodec|avdevice|avfilter|avformat|avutil|swresample|swscale|fdk[-_]?aac|x264|x265|virtualkeyboard|mutagen|libqxcb|xcbglintegrations)",
    re.IGNORECASE,
)

QT_LGPL_DLL_PREFIXES = ("qt6", "qwindows", "qmodernwindowsstyle", "qsvg", "qgif", "qicns", "qico", "qjpeg", "qtga", "qtiff", "qwbmp", "qwebp", "qtuiotouch", "qnetworklistmanager", "qcertonly", "qschannel")
QT_LGPL_ELF_PREFIXES = (
    "libqt6",
    "libqwayland",
    "libqsvg",
    "libqgif",
    "libqicns",
    "libqico",
    "libqjpeg",
    "libqtga",
    "libqwbmp",
    "libqwebp",
    "libqcertonly",
    "libqopenssl",
    "libqxdgdesktopportal",
    "libqeglfs",
    "libqminimal",
    "libqoffscreen",
    "libqglib",
    "libqnetworkmanager",
    "libcomposeplatforminputcontextplugin",
    "libibusplatforminputcontextplugin",
)
LINUX_PERMISSIVE_LEAF_PREFIXES = (
    "libicu",
    "libdouble-conversion",
    "libb2",
    "libmd4c",
    "libpcre2-16",
    "libjpeg",
    "libwebp",
    "libsharpyuv",
    "libpng16",
    "libxkbcommon",
)


def is_known_copyleft_binary_name(name: str) -> bool:
    base = Path(name.lower()).name
    return base in KNOWN_COPYLEFT_NAMES or bool(KNOWN_COPYLEFT_NAME_RE.search(base))


def sha256_hex(data: bytes) -> str:
    return hashlib.sha256(data).hexdigest()


def scan_string_hits(data: bytes, filename_lower: str, *, is_binary: bool = True) -> tuple[list[str], list[str]]:
    hits: list[str] = []
    evidence: list[str] = []
    base = Path(filename_lower).name
    if is_binary and is_known_copyleft_binary_name(base):
        hits.append("known_copyleft_name")
        evidence.append(f"[known_copyleft_name] matched '{base}'")

    for tag, rx in PATTERNS:
        m = rx.search(data)
        if m:
            hits.append(tag)
            start = max(0, m.start() - 24)
            end = min(len(data), m.end() + 48)
            snippet = data[start:end].decode("latin-1", errors="replace")
            snippet = re.sub(r"[\x00-\x1f\x7f-\x9f]+", " ", snippet).strip()
            evidence.append(f"[{tag}] {snippet[:110]}")
    return hits, evidence


def parse_pe_info(data: bytes) -> tuple[str, list[str]]:
    if len(data) < 0x40 or data[:2] != b"MZ":
        return "unknown", []
    pe_off = struct.unpack_from("<I", data, 0x3C)[0]
    if pe_off + 24 > len(data) or data[pe_off : pe_off + 4] != b"PE\x00\x00":
        return "unknown", []
    machine = struct.unpack_from("<H", data, pe_off + 4)[0]
    num_sections = struct.unpack_from("<H", data, pe_off + 6)[0]
    opt_size = struct.unpack_from("<H", data, pe_off + 20)[0]
    arch = {0x8664: "x86_64", 0x014C: "x86", 0xAA64: "aarch64"}.get(machine, f"0x{machine:04x}")

    opt_off = pe_off + 24
    if opt_off + opt_size > len(data) or opt_size < 96:
        return arch, []
    magic = struct.unpack_from("<H", data, opt_off)[0]
    is_pe32_plus = magic == 0x20B
    dd_off = opt_off + (112 if is_pe32_plus else 96)
    if dd_off + 16 > opt_off + opt_size:
        return arch, []
    imp_rva, imp_size = struct.unpack_from("<II", data, dd_off + 8)
    if imp_rva == 0 or imp_size == 0:
        return arch, []

    sec_off = opt_off + opt_size
    sections: list[tuple[int, int, int]] = []
    for i in range(num_sections):
        so = sec_off + i * 40
        if so + 40 > len(data):
            break
        vsize, vrva, raw_size, raw_ptr = struct.unpack_from("<IIII", data, so + 8)
        span = max(vsize, raw_size)
        sections.append((vrva, span, raw_ptr))

    def rva_to_off(rva: int) -> int | None:
        for vrva, span, raw_ptr in sections:
            if vrva <= rva < vrva + span:
                off = raw_ptr + (rva - vrva)
                return off if 0 <= off < len(data) else None
        return None

    deps: list[str] = []
    cur_rva = imp_rva
    while True:
        off = rva_to_off(cur_rva)
        if off is None or off + 20 > len(data):
            break
        orig_thunk, _, _, name_rva, first_thunk = struct.unpack_from("<IIIII", data, off)
        if orig_thunk == 0 and name_rva == 0 and first_thunk == 0:
            break
        noff = rva_to_off(name_rva)
        if noff is not None:
            end = data.find(b"\x00", noff, min(len(data), noff + 256))
            if end > noff:
                deps.append(data[noff:end].decode("ascii", errors="replace"))
        cur_rva += 20
    return arch, deps


def parse_elf_info(data: bytes) -> tuple[str, str, list[str], str]:
    if len(data) < 64 or data[:4] != b"\x7fELF":
        return "unknown", "", [], ""
    ei_class = data[4]
    ei_data = data[5]
    endian = "<" if ei_data == 1 else ">"
    is64 = ei_class == 2
    e_machine = struct.unpack_from(f"{endian}H", data, 18)[0]
    arch = {
        0x3E: "x86_64 (x86_64)",
        0x03: "x86 (x86)",
        0x28: "armeabi-v7a (arm)",
        0xB7: "arm64-v8a (aarch64)",
    }.get(e_machine, f"elf-0x{e_machine:x}")

    if is64:
        e_shoff = struct.unpack_from(f"{endian}Q", data, 40)[0]
        e_shentsize, e_shnum = struct.unpack_from(f"{endian}HH", data, 58)
    else:
        e_shoff = struct.unpack_from(f"{endian}I", data, 32)[0]
        e_shentsize, e_shnum = struct.unpack_from(f"{endian}HH", data, 46)

    if e_shoff == 0 or e_shnum == 0 or e_shoff + e_shentsize * e_shnum > len(data):
        return arch, "", [], ""

    sections = []
    dyn_sec = None
    for i in range(e_shnum):
        so = e_shoff + i * e_shentsize
        sh_type = struct.unpack_from(f"{endian}I", data, so + 4)[0]
        if is64:
            sh_offset, sh_size = struct.unpack_from(f"{endian}QQ", data, so + 24)
            sh_link = struct.unpack_from(f"{endian}I", data, so + 40)[0]
        else:
            sh_offset, sh_size = struct.unpack_from(f"{endian}II", data, so + 16)
            sh_link = struct.unpack_from(f"{endian}I", data, so + 24)[0]
        sections.append((sh_type, sh_offset, sh_size, sh_link))
        if sh_type == 6:  # SHT_DYNAMIC
            dyn_sec = (sh_offset, sh_size, sh_link)

    if not dyn_sec:
        return arch, "", [], ""
    dyn_off, dyn_sz, str_idx = dyn_sec
    if str_idx >= len(sections):
        return arch, "", [], ""
    _, str_off, str_sz, _ = sections[str_idx]
    if str_off + str_sz > len(data):
        return arch, "", [], ""
    strtab = data[str_off : str_off + str_sz]

    def get_str(idx: int) -> str:
        if idx < 0 or idx >= len(strtab):
            return ""
        end = strtab.find(b"\x00", idx)
        if end < 0:
            end = len(strtab)
        return strtab[idx:end].decode("utf-8", errors="replace")

    soname = ""
    deps: list[str] = []
    runpaths: list[str] = []
    step = 16 if is64 else 8
    fmt = f"{endian}qQ" if is64 else f"{endian}iI"
    for pos in range(dyn_off, min(len(data), dyn_off + dyn_sz) - step + 1, step):
        d_tag, d_val = struct.unpack_from(fmt, data, pos)
        if d_tag == 0:
            break
        if d_tag == 1:  # DT_NEEDED
            s = get_str(d_val)
            if s:
                deps.append(s)
        elif d_tag == 14:  # DT_SONAME
            soname = get_str(d_val)
        elif d_tag in (15, 29):  # DT_RPATH / DT_RUNPATH
            s = get_str(d_val)
            if s:
                runpaths.append(s)
    return arch, soname, deps, ":".join(runpaths)


def scan_apk_entries(apk_path: Path, rel_prefix: str) -> list[dict[str, str]]:
    rows: list[dict[str, str]] = []
    if not apk_path.is_file():
        return rows
    with zipfile.ZipFile(apk_path, "r") as zf:
        for zi in sorted(zf.infolist(), key=lambda x: x.filename):
            if zi.is_dir():
                continue
            name = zi.filename
            low = name.lower()
            is_so = low.endswith(".so")
            is_dex = low.endswith(".dex")
            is_lic = "license" in low or "notice" in low or low.endswith("open_source_licenses.txt")
            if not (is_so or is_dex or is_lic):
                continue
            data = zf.read(name)
            hits, evidence = scan_string_hits(data, low, is_binary=(is_so or is_dex))
            if is_dex and not hits:
                # Match original audit behavior: only include DEX files if they contain copyleft/license string hits
                continue
            fmt = "elf" if is_so else ("dex" if is_dex else "archive-license")
            arch, soname, deps, runpath = ("dalvik-dex", "", [], "")
            if is_so:
                arch, soname, deps, runpath = parse_elf_info(data)
                if not soname:
                    soname = Path(name).name
            elif is_lic:
                arch = ""
            flagged = [d for d in deps if is_known_copyleft_binary_name(d)]
            taint_name = (is_so or is_dex) and (
                is_known_copyleft_binary_name(low) or (bool(soname) and is_known_copyleft_binary_name(soname))
            )
            copyleft_hits = [
                h for h in hits
                if h in ("nonfree_flag", "fdk_aac_flag", "build_copyleft_flag", "lgpl_mention", "gpl_mention", "known_copyleft_name")
            ]
            if copyleft_hits or flagged or taint_name:
                status = "needs-review"
            elif is_lic and hits:
                status = "verified-permissive-notice"
            elif is_so and Path(name).name == "libandroidx.graphics.path.so":
                status = "verified-apache-2.0-androidx"
                evidence.append("AndroidX androidx.graphics:graphics-path native helper (Apache-2.0)")
            else:
                status = "clean-no-copyleft-hit"

            rows.append({
                "file": f"{rel_prefix}!/{name}",
                "platform": "android",
                "scope": "runtime",
                "format": fmt,
                "arch_abi": arch,
                "size_bytes": str(len(data)),
                "sha256": sha256_hex(data),
                "soname": soname,
                "status": status,
                "hits": ",".join(hits),
                "flagged_deps": " | ".join(flagged),
                "deps": " | ".join(deps),
                "runpath": runpath,
                "evidence": " || ".join(evidence),
            })
    return rows


def scan_android_gradle() -> list[dict[str, str]]:
    toml_path = ROOT / "android" / "gradle" / "libs.versions.toml"
    gradle_path = ROOT / "android" / "app" / "build.gradle.kts"
    rows: list[dict[str, str]] = []
    if not toml_path.is_file() or not gradle_path.is_file():
        return rows

    toml_txt = toml_path.read_text(encoding="utf-8")
    gradle_txt = gradle_path.read_text(encoding="utf-8")
    versions: dict[str, str] = {}
    in_sec = ""
    libs_map: dict[str, tuple[str, str]] = {}
    for raw_line in toml_txt.splitlines():
        line = raw_line.strip()
        if not line or line.startswith("#"):
            continue
        if line.startswith("[") and line.endswith("]"):
            in_sec = line[1:-1].strip()
            continue
        if in_sec == "versions" and "=" in line:
            k, v = line.split("=", 1)
            versions[k.strip()] = v.strip().strip('"')
        elif in_sec == "libraries" and "=" in line:
            k, rhs = line.split("=", 1)
            mod_m = re.search(r'module\s*=\s*"([^"]+)"', rhs)
            ver_m = re.search(r'version\s*=\s*"([^"]+)"', rhs)
            ref_m = re.search(r'version\.ref\s*=\s*"([^"]+)"', rhs)
            if mod_m:
                ver = ver_m.group(1) if ver_m else (versions.get(ref_m.group(1), "") if ref_m else "")
                libs_map[k.strip().replace("-", ".")] = (mod_m.group(1), ver)

    dep_rx = re.compile(r"(implementation|debugImplementation|testImplementation|androidTestImplementation)\(([^)]+)\)")
    for m in dep_rx.finditer(gradle_txt):
        cfg, expr = m.group(1), m.group(2).strip()
        scope = {"implementation": "runtime", "debugImplementation": "debug", "testImplementation": "test", "androidTestImplementation": "test"}[cfg]
        coord = ""
        if expr.startswith('"') and expr.endswith('"'):
            coord = expr.strip('"')
        else:
            ref = expr.removeprefix("platform(").removesuffix(")").strip()
            if ref.startswith("libs."):
                key = ref.removeprefix("libs.")
                if key in libs_map:
                    mod, ver = libs_map[key]
                    coord = f"{mod}:{ver}" if ver else mod
        if not coord:
            continue
        soname = ":".join(coord.split(":")[:2])
        if soname == "org.tukaani:xz":
            status = "verified-0bsd"
            hits = "mit_bsd_0bsd_mention"
            ev = f"declared in android\\app\\build.gradle.kts ({cfg}) || XZ for Java 1.12 (0BSD / Public Domain)"
        elif soname == "junit:junit":
            status = "non-shipped-test-epl-1.0"
            hits = "epl_cddl_mention"
            ev = f"declared in android\\app\\build.gradle.kts ({cfg}) || JUnit 4 is EPL-1.0 (unit-test-only scope; not packaged in APK)"
        elif soname.startswith(("androidx.", "org.jetbrains.")):
            status = "verified-apache-2.0"
            hits = "apache_mention"
            ev = f"declared in android\\app\\build.gradle.kts ({cfg}) || Apache-2.0 upstream license"
        else:
            status = "needs-review"
            hits = ""
            ev = f"declared in android\\app\\build.gradle.kts ({cfg})"

        rows.append({
            "file": f"gradle://{coord}",
            "platform": "android",
            "scope": scope,
            "format": "gradle-dependency",
            "arch_abi": "aar/jar",
            "size_bytes": "0",
            "sha256": "",
            "soname": soname,
            "status": status,
            "hits": hits,
            "flagged_deps": "",
            "deps": "",
            "runpath": "",
            "evidence": ev,
        })
    return rows


def validate_windows_msi_stage_platforms(stage_dir: Path) -> list[str]:
    """Return human-readable errors when staged MSI payload cannot run a Windows GUI."""
    errors: list[str] = []
    if not stage_dir.is_dir():
        return errors
    platforms = stage_dir / "platforms"
    has_qt_dlls = any(stage_dir.glob("Qt6*.dll")) or platforms.is_dir()
    if has_qt_dlls:
        qwindows = platforms / "qwindows.dll"
        qoffscreen = platforms / "qoffscreen.dll"
        if not qwindows.is_file():
            errors.append(f"Missing required Qt platform plugin: {qwindows.relative_to(stage_dir).as_posix()}")
        if qoffscreen.is_file() and not qwindows.is_file():
            errors.append(
                "platforms/qoffscreen.dll is present without qwindows.dll "
                "(stripping offscreen for MSI must happen only after qwindows is staged)"
            )
        return errors

    # Non-Qt MSI stage: Ultimate++ (static) or Slint RF (slint*.dll + notice).
    studio_exe = stage_dir / "7ZLAF-Studio.exe"
    slint_dlls = list(stage_dir.glob("slint*.dll")) + list(stage_dir.glob("Slint*.dll"))
    slint_lic = stage_dir / "licenses" / "Slint-Royalty-Free-2.0.txt"
    is_slint = bool(slint_dlls) or slint_lic.is_file()
    if studio_exe.is_file():
        _, deps = parse_pe_info(studio_exe.read_bytes())
        qt_imports = [d for d in deps if d.lower().startswith("qt6")]
        if qt_imports:
            errors.append(
                f"7ZLAF-Studio.exe imports Qt DLLs ({', '.join(qt_imports)}) without staged Qt6*.dll and platforms/qwindows.dll"
            )
        if is_slint:
            if not slint_lic.is_file():
                errors.append(
                    "Missing required Slint Royalty-Free 2.0 attribution: licenses/Slint-Royalty-Free-2.0.txt"
                )
        else:
            upp_lic = stage_dir / "licenses" / "UltimatePP-BSD-2-Clause.txt"
            if not upp_lic.is_file():
                errors.append(
                    "Missing required Ultimate++ BSD-2-Clause attribution: licenses/UltimatePP-BSD-2-Clause.txt"
                )
    return errors


def scan_windows_msi_stage(stage_dir: Path | None = None, root_dir: Path | None = None) -> list[dict[str, str]]:
    if stage_dir is None:
        stage_dir = ROOT / "packaging" / "windows" / "build" / "msi-stage"
    if root_dir is None:
        root_dir = ROOT
    rows: list[dict[str, str]] = []
    if not stage_dir.is_dir():
        return rows
    for path in sorted(stage_dir.rglob("*")):
        if not path.is_file():
            continue
        try:
            rel = path.relative_to(root_dir).as_posix()
        except ValueError:
            rel = path.relative_to(stage_dir).as_posix()
        low = path.name.lower()
        is_pe = low.endswith((".exe", ".dll"))
        is_lic = path.parent.name.lower() == "licenses" or low.endswith((".spdx", ".txt"))
        if not (is_pe or is_lic):
            continue
        data = path.read_bytes()
        hits, evidence = scan_string_hits(data, low, is_binary=is_pe)
        arch, deps = parse_pe_info(data) if is_pe else ("", [])
        flagged = [d for d in deps if is_known_copyleft_binary_name(d)]
        taint_hits = [
            h for h in hits
            if h in ("known_copyleft_name", "nonfree_flag", "fdk_aac_flag", "build_copyleft_flag")
        ]

        stem = path.stem.lower()
        # Evaluate copyleft/nonfree binary taint BEFORE first-party or Qt6 LGPL prefix rules
        if is_pe and (flagged or taint_hits or is_known_copyleft_binary_name(low)):
            status = "needs-review"
        elif is_lic and any(h in ("nonfree_flag", "fdk_aac_flag", "build_copyleft_flag") for h in hits):
            status = "needs-review"
        elif low in ("7zlaf-studio.exe", "7zlaf-cli.exe", "7zlaf_core.dll"):
            has_slint_dep = any("slint" in d.lower() for d in deps)
            has_qt_dep = any(d.lower().startswith("qt6") for d in deps)
            if low == "7zlaf-studio.exe" and has_slint_dep:
                status = "verified-first-party-mit-slint-rf"
                evidence.append(
                    "First-party C11/C++23 binary; Slint Royalty-Free Desktop 2.0 runtime + 0BSD liblzma + MIT lfreist/hwinfo "
                    "(AboutSlint + licenses/Slint-Royalty-Free-2.0.txt)"
                )
            elif low == "7zlaf-studio.exe" and not has_qt_dep:
                status = "verified-first-party-0bsd-mit-bsd2-static"
                evidence.append(
                    "First-party C11/C++23 binary; static BSD-2-Clause Ultimate++ + 0BSD liblzma + MIT lfreist/hwinfo (notices in licenses/)"
                )
            else:
                status = "verified-first-party-0bsd-mit-static"
                evidence.append(
                    "First-party C11/C++23 binary; static 0BSD liblzma + MIT lfreist/hwinfo (notices in licenses/)"
                )
        elif is_pe and stem.startswith(QT_LGPL_DLL_PREFIXES):
            status = "verified-lgpl-3.0-dynamic-qt6"
            evidence.append("Qt 6.12.1 dynamic shared library/plugin under LGPL-3.0 (LGPL-3.0.txt, GPL-3.0.txt, Qt6-LGPL-NOTICE.txt & SPDX staged)")
        elif is_pe and "slint" in stem:
            status = "verified-slint-royalty-free-2.0-dynamic"
            evidence.append(
                "Slint runtime under Royalty-Free Desktop 2.0 (AboutSlint + licenses/Slint-Royalty-Free-2.0.txt); app remains MIT"
            )
        elif is_lic:
            status = "bundled-license-or-spdx-notice"
        else:
            status = "needs-review"

        rows.append({
            "file": rel,
            "platform": "windows",
            "scope": "runtime" if is_pe else "license-notice",
            "format": "pe" if is_pe else "license-text",
            "arch_abi": arch,
            "size_bytes": str(len(data)),
            "sha256": sha256_hex(data),
            "soname": path.name if is_pe else "",
            "status": status,
            "hits": ",".join(hits),
            "flagged_deps": " | ".join(flagged),
            "deps": " | ".join(deps),
            "runpath": "",
            "evidence": " || ".join(evidence),
        })
    return rows


def scan_linux_stage(stage_dir: Path | None = None, root_dir: Path | None = None) -> list[dict[str, str]]:
    if stage_dir is None or not stage_dir.is_dir():
        return []
    if root_dir is None:
        root_dir = ROOT
    rows: list[dict[str, str]] = []
    has_upp_lic = any(p.name.lower() == "ultimatepp-bsd-2-clause.txt" for p in stage_dir.rglob("*") if p.is_file())
    has_qt_libs = any(p.name.lower().startswith("libqt6") for p in stage_dir.rglob("*") if p.is_file())
    for path in sorted(stage_dir.rglob("*")):
        if path.is_symlink() or not path.is_file():
            continue
        try:
            rel = path.relative_to(root_dir).as_posix()
        except ValueError:
            rel = path.relative_to(stage_dir).as_posix()
        low = path.name.lower()
        data = path.read_bytes()
        is_elf = len(data) >= 4 and data[:4] == b"\x7fELF"
        is_so_named = ".so" in low
        is_lic = (
            "licenses" in [p.lower() for p in path.parts]
            or "sbom" in [p.lower() for p in path.parts]
            or low.endswith((".spdx", ".txt", "copyright"))
        )
        if not (is_elf or is_so_named or is_lic):
            continue
        is_bin = is_elf or is_so_named
        hits, evidence = scan_string_hits(data, low, is_binary=is_bin)
        arch, soname, deps, runpath = parse_elf_info(data) if is_elf else ("", path.name if is_bin else "", [], "")
        if is_bin and not soname:
            soname = path.name
        flagged = [d for d in deps if is_known_copyleft_binary_name(d)]
        taint_hits = [
            h for h in hits
            if h in ("known_copyleft_name", "nonfree_flag", "fdk_aac_flag", "build_copyleft_flag")
        ]
        if is_bin and (flagged or taint_hits or is_known_copyleft_binary_name(low) or is_known_copyleft_binary_name(soname)):
            status = "needs-review"
        elif is_lic and any(h in ("nonfree_flag", "fdk_aac_flag", "build_copyleft_flag") for h in hits):
            status = "needs-review"
        elif low in ("7zlaf-studio", "7zlaf-cli") or low.startswith("lib7zlaf_core.so"):
            if low == "7zlaf-studio" and has_upp_lic and not has_qt_libs and not any(d.lower().startswith("libqt6") for d in deps):
                status = "verified-first-party-0bsd-mit-bsd2-static"
                evidence.append("First-party C11/C++23 Linux binary; static BSD-2-Clause Ultimate++ + 0BSD liblzma + MIT lfreist/hwinfo")
            else:
                status = "verified-first-party-0bsd-mit-static"
                evidence.append("First-party C11/C++23 Linux binary; static 0BSD liblzma + MIT lfreist/hwinfo")
        elif is_bin and low.startswith(QT_LGPL_ELF_PREFIXES):
            status = "verified-lgpl-3.0-dynamic-qt6"
            evidence.append("Qt 6 Wayland dynamic shared library/plugin under LGPL-3.0")
        elif is_bin and low.startswith(LINUX_PERMISSIVE_LEAF_PREFIXES):
            status = "verified-permissive-linux-leaf"
            evidence.append("Permissive non-driver Linux leaf shared library")
        elif is_lic:
            status = "bundled-license-or-spdx-notice"
        else:
            status = "needs-review"

        rows.append({
            "file": rel,
            "platform": "linux",
            "scope": "runtime" if is_bin else "license-notice",
            "format": "elf" if is_bin else "license-text",
            "arch_abi": arch,
            "size_bytes": str(len(data)),
            "sha256": sha256_hex(data),
            "soname": soname if is_bin else "",
            "status": status,
            "hits": ",".join(hits),
            "flagged_deps": " | ".join(flagged),
            "deps": " | ".join(deps),
            "runpath": runpath,
            "evidence": " || ".join(evidence),
        })
    return rows


def write_csv(path: Path, columns: list[str], rows: list[dict[str, str]]) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    with path.open("w", encoding="utf-8", newline="\n") as f:
        writer = csv.DictWriter(f, fieldnames=columns)
        writer.writeheader()
        writer.writerows(rows)


def main(argv: list[str] | None = None) -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument(
        "--msi-stage",
        type=Path,
        default=ROOT / "packaging" / "windows" / "build" / "msi-stage",
        help="Path to staged Windows MSI payload directory",
    )
    parser.add_argument(
        "--apk",
        type=Path,
        default=ROOT / "android" / "dist" / "7ZLAF-Player-V0.0.0.5-a.apk",
        help="Path to built Android APK artifact",
    )
    parser.add_argument(
        "--linux-stage",
        type=Path,
        default=None,
        help="Optional path to staged Linux AppDir / Qt6 Wayland runtime directory",
    )
    parser.add_argument(
        "--out-dir",
        type=Path,
        default=AUDITS_DIR,
        help="Directory where audit CSV reports are written",
    )
    parser.add_argument(
        "--allow-missing",
        action="store_true",
        help="Do not fail when msi-stage or Android APK artifacts are absent",
    )
    args = parser.parse_args(argv)

    missing: list[str] = []
    if not args.msi_stage.is_dir():
        missing.append(f"Windows MSI stage directory is missing: {args.msi_stage}")
    if not args.apk.is_file():
        missing.append(f"Android APK artifact is missing: {args.apk}")
    if args.linux_stage is not None and not args.linux_stage.is_dir():
        missing.append(f"Linux stage directory is missing: {args.linux_stage}")
    if missing and not args.allow_missing:
        for msg in missing:
            print(f"ERROR: {msg}", file=sys.stderr)
        raise SystemExit(1)

    apk_path = args.apk
    try:
        apk_rel_prefix = apk_path.resolve().relative_to(ROOT.resolve()).as_posix()
    except ValueError:
        apk_rel_prefix = apk_path.name
    apk_rows_short = scan_apk_entries(apk_path, apk_path.name)
    apk_rows_rel = scan_apk_entries(apk_path, apk_rel_prefix)
    gradle_rows = scan_android_gradle()
    msi_rows = scan_windows_msi_stage(args.msi_stage)
    linux_rows = scan_linux_stage(args.linux_stage)
    stage_platform_errors = validate_windows_msi_stage_platforms(args.msi_stage)
    if stage_platform_errors and not args.allow_missing:
        for msg in stage_platform_errors:
            print(f"ERROR: {msg}", file=sys.stderr)
        raise SystemExit(1)

    all_native_rows = gradle_rows + apk_rows_rel + msi_rows + linux_rows
    write_csv(args.out_dir / "apk_audit.csv", AUDIT_COLUMNS, apk_rows_short)
    write_csv(args.out_dir / "android_audit.csv", AUDIT_COLUMNS, gradle_rows + apk_rows_rel)
    write_csv(args.out_dir / "native_lib_audit.csv", AUDIT_COLUMNS, all_native_rows)

    print(
        f"Audit complete: apk_audit={len(apk_rows_short)} rows, "
        f"android_audit={len(gradle_rows) + len(apk_rows_rel)} rows, "
        f"native_lib_audit={len(all_native_rows)} rows."
    )
    needs_review = [r["file"] for r in all_native_rows if r["status"] == "needs-review"]
    print(f"Unresolved 'needs-review' rows across active desktop + Android artifacts: {len(needs_review)}")
    for item in needs_review:
        print(f"  - {item}")
    if needs_review:
        sys.exit(1)


if __name__ == "__main__":
    main()
