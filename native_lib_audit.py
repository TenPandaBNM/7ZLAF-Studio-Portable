#!/usr/bin/env python3
"""Static cross-platform native & Android license-signal and linkage auditor.

Audits:
  - Desktop native binaries: ELF (.so, .so.*, extensionless, .bin), PE (.dll, .exe, .pyd), Mach-O (.dylib)
  - Android archives (in-memory ZIP inspection): .apk, .aab, .aar (including nested classes.jar), .jar
    * Embedded JNI shared objects (lib/<abi>/*.so, jni/<abi>/*.so) with ELF arch/ABI & DT_NEEDED
    * Embedded META-INF/assets LICENSE/NOTICE/COPYING files and classes*.dex copyleft strings
  - Android Gradle declarations: libs.versions.toml (including settings.gradle.kts catalog paths)
    and build.gradle(.kts) coordinates with scope classification + optional Gradle cache AAR/JAR scan.

Caveat: Triage heuristic only, NOT legal clearance. Stripped binaries frequently omit
license strings in .rodata; 'unverified-no-string-hit' still requires provenance review.
"""

from __future__ import annotations

import argparse
import csv
import hashlib
import io
import os
import re
import struct
import tomllib
import zipfile
from collections import deque
from pathlib import Path

NATIVE_EXTS = {".so", ".dll", ".dylib", ".pyd", ".exe", ".bin"}
ANDROID_ARCHIVE_EXTS = {".apk", ".aab", ".aar", ".jar"}
MAX_ARCHIVE_ENTRY_BYTES = 256 * 1024 * 1024  # 256 MiB per-entry zip-bomb guard

ELF_MAGIC = b"\x7fELF"
PE_MAGIC = b"MZ"
DEX_MAGIC_PREFIX = b"dex\n"
MACHO_SINGLE_MAGICS = {
    b"\xfe\xed\xfa\xce",
    b"\xce\xfa\xed\xfe",
    b"\xfe\xed\xfa\xcf",
    b"\xcf\xfa\xed\xfe",
}
MACHO_FAT_MAGICS = {b"\xca\xfe\xba\xbe", b"\xca\xfe\xba\xbf"}
MACHO_VALID_CPUTYPES = {7, 12, 18, 0x01000007, 0x0100000C, 0x0200000C, 0x01000012}

ELF_MACHINES = {
    0x03: "x86",
    0x28: "arm",
    0x3E: "x86_64",
    0xB7: "aarch64",
    0xF3: "riscv",
}

ANDROID_ABI_RE = re.compile(r"(?:^|/)(?:lib|jni|jniLibs)/([^/]+)/[^/]+\.so(?:\.\d+)*$")
ARCHIVE_LICENSE_FILE_RE = re.compile(
    r"(?:^|/)(?:META-INF/|assets/)?[^/]*(?:LICENSE|LICENCE|COPYING|NOTICE|COPYRIGHT)[^/]*$",
    re.IGNORECASE,
)

# No trailing \b immediately after GPL/LGPL so tokens like GPLv2, GPLv3, LGPLv2.1 match.
PATTERNS: list[tuple[str, re.Pattern[bytes]]] = [
    (
        "agpl_mention",
        re.compile(
            rb"(?:\bAGPL(?:\s*v?[23](?:\.\d+)?\+?)?\b|Affero\s+General\s+Public\s+License)"
        ),
    ),
    (
        "lgpl_mention",
        re.compile(
            rb"(?:\bLGPL(?:\s*v?[23](?:\.\d+)?\+?)?\b|(?:Lesser|Library)\s+General\s+Public\s+License)"
        ),
    ),
    (
        "gpl_mention",
        re.compile(
            rb"(?:(?<![A-Za-z0-9_+])GPL(?:\s*v?[23](?:\.\d+)?\+?|-[23]\.0(?:-or-later|-only)?)(?![A-Za-z0-9_])"
            rb"|(?:\(L\)GPL|GNU\s+GPL|Licen[cs]e:\s*GPL|[A-Za-z]{3,}\s+GPL\s+[A-Za-z]{3,})(?![A-Za-z0-9_])"
            rb"|GNU\s+General\s+Public\s+License)"
        ),
    ),
    (
        "build_copyleft_flag",
        re.compile(rb"--enable-(?:gpl|nonfree|version3)\b"),
    ),
    (
        "gcc_runtime_exception",
        re.compile(rb"GCC\s+Runtime\s+Library\s+Exception", re.IGNORECASE),
    ),
    (
        "fsf_mention",
        re.compile(rb"Free\s+Software\s+Foundation", re.IGNORECASE),
    ),
    (
        "mpl_mention",
        re.compile(rb"\b(?:Mozilla\s+Public\s+License|MPL[-\s]?[12]\.\d)\b", re.IGNORECASE),
    ),
    (
        "epl_cddl_mention",
        re.compile(
            rb"\b(?:Eclipse\s+Public\s+License|Common\s+Development\s+and\s+Distribution\s+License|EPL-[12]\.0|CDDL-1\.[01])\b",
            re.IGNORECASE,
        ),
    ),
    (
        "spdx_id",
        re.compile(
            rb"SPDX-License-Identifier:\s*[A-Za-z0-9.+-]+(?:\s+(?:OR|AND|WITH)\s+[A-Za-z0-9.+-]+)*"
        ),
    ),
]

KNOWN_COPYLEFT_NAME_RE = re.compile(
    r"(?:^|[-_./:])("
    r"libfdk-aac|libcdio|cd-?paranoia|libx264|libx265|libxvidcore|libvidstab|"
    r"librubberband|libzvbi|libdvdread|libdvdnav|libfftw3|"
    r"libsamba|private-samba|qt6?virtualkeyboard|qt6?charts|qt6?datavis3d|"
    r"ffmpeg-?kit|libavcodec|libavformat|libavfilter|libavdevice|libswresample|libswscale|libpostproc|"
    r"libvlc|ijkplayer"
    r")(?:[-_.\d:]|$)",
    re.IGNORECASE,
)

KNOWN_STRICT_GPL_COORD_RE = re.compile(
    r"(?:ffmpeg-kit-(?:full-gpl|https-gpl|audio-gpl|video-gpl)|libx264|libx265|-gpl\b)",
    re.IGNORECASE,
)

ASCII_STRINGS_RE = re.compile(rb"[\x20-\x7e\t]{5,}")
UTF16LE_STRINGS_RE = re.compile(rb"(?:[\x20-\x7e\t]\x00){5,}")


def detect_magic_format(head: bytes) -> str | None:
    if head[:4] == ELF_MAGIC:
        return "elf"
    if head[:2] == PE_MAGIC:
        return "pe"
    if head[:4] in MACHO_SINGLE_MAGICS:
        return "macho"
    if head[:4] in MACHO_FAT_MAGICS and len(head) >= 12:
        nfat_arch, cputype = struct.unpack_from(">II", head, 4)
        if 1 <= nfat_arch <= 20 and cputype in MACHO_VALID_CPUTYPES:
            return "macho"
    if head[:4] == DEX_MAGIC_PREFIX:
        return "dex"
    return None


def detect_file_format(path: Path) -> str | None:
    try:
        with path.open("rb") as f:
            return detect_magic_format(f.read(12))
    except OSError:
        return None


def safe_relpath(target: Path, base: Path) -> str:
    try:
        return str(target.resolve().relative_to(base.resolve()))
    except ValueError:
        return os.path.relpath(target.resolve(), base.resolve())


def extract_printable_corpus(data: bytes, include_utf16le: bool = True) -> bytes:
    chunks = [m.group(0) for m in ASCII_STRINGS_RE.finditer(data)]
    if include_utf16le:
        chunks.extend(m.group(0)[::2] for m in UTF16LE_STRINGS_RE.finditer(data))
    return b"\n".join(chunks)


def scan_patterns(corpus: bytes, max_snippets_per_hit: int = 2) -> tuple[list[str], list[str]]:
    hits: list[str] = []
    snippets: list[str] = []
    for name, rx in PATTERNS:
        matches = list(rx.finditer(corpus))
        if not matches:
            continue
        hits.append(name)
        for m in matches[:max_snippets_per_hit]:
            line_start = corpus.rfind(b"\n", 0, m.start()) + 1
            line_end = corpus.find(b"\n", m.end())
            if line_end == -1:
                line_end = len(corpus)
            start = max(line_start, m.start() - 35)
            end = min(line_end, m.end() + 55)
            text = " ".join(corpus[start:end].decode("ascii", errors="replace").split())
            snippets.append(f"[{name}] {text}")
    return hits, snippets


def parse_elf_dynamic(data: bytes) -> tuple[str, str, list[str], str]:
    """Return (arch, soname, needed_list, runpath) statically without ldd."""
    if len(data) < 52 or data[:4] != ELF_MAGIC:
        return "", "", [], ""
    ei_class, ei_data = data[4], data[5]
    endian = "<" if ei_data == 1 else (">" if ei_data == 2 else "")
    if not endian or ei_class not in (1, 2):
        return "", "", [], ""

    hdr_fmt = f"{endian}HHIIIIIHHHHHH" if ei_class == 1 else f"{endian}HHIQQQIHHHHHH"
    if 16 + struct.calcsize(hdr_fmt) > len(data):
        return "", "", [], ""
    _, e_machine, _, _, e_phoff, e_shoff, _, _, e_phentsize, e_phnum, e_shentsize, e_shnum, _ = (
        struct.unpack_from(hdr_fmt, data, 16)
    )
    arch = ELF_MACHINES.get(e_machine, f"machine-0x{e_machine:x}")

    load_segments: list[tuple[int, int, int]] = []
    dyn_offset = dyn_size = 0
    for i in range(e_phnum):
        off = e_phoff + i * e_phentsize
        if off + e_phentsize > len(data):
            break
        if ei_class == 1:
            p_type, p_offset, p_vaddr, _, p_filesz, _, _, _ = struct.unpack_from(
                f"{endian}IIIIIIII", data, off
            )
        else:
            p_type, _, p_offset, p_vaddr, _, p_filesz, _, _ = struct.unpack_from(
                f"{endian}IIQQQQQQ", data, off
            )
        if p_type == 1:
            load_segments.append((p_vaddr, p_filesz, p_offset))
        elif p_type == 2:
            dyn_offset, dyn_size = p_offset, p_filesz

    def vaddr_to_offset(vaddr: int) -> int | None:
        for seg_vaddr, seg_filesz, seg_off in load_segments:
            if seg_vaddr <= vaddr < seg_vaddr + seg_filesz:
                off = seg_off + (vaddr - seg_vaddr)
                return off if off < len(data) else None
        return None

    strtab_off: int | None = None
    strtab_size = 0
    if not dyn_offset and e_shoff and e_shentsize:
        sh_entries: list[tuple[int, int, int, int]] = []
        sh_fmt = f"{endian}IIIIIIIIII" if ei_class == 1 else f"{endian}IIQQQQIIQQ"
        for i in range(e_shnum):
            off = e_shoff + i * e_shentsize
            if off + struct.calcsize(sh_fmt) > len(data):
                break
            _, sh_type, _, _, sh_offset, sh_size, sh_link, _, _, _ = struct.unpack_from(
                sh_fmt, data, off
            )
            sh_entries.append((sh_type, sh_offset, sh_size, sh_link))
        for sh_type, sh_offset, sh_size, sh_link in sh_entries:
            if sh_type == 6:
                dyn_offset, dyn_size = sh_offset, sh_size
                if 0 <= sh_link < len(sh_entries):
                    _, strtab_off, strtab_size, _ = sh_entries[sh_link]
                break

    if not dyn_offset or dyn_offset >= len(data):
        return arch, "", [], ""

    entry_fmt = f"{endian}iI" if ei_class == 1 else f"{endian}qQ"
    entry_sz = struct.calcsize(entry_fmt)
    needed_offsets: list[int] = []
    soname_off: int | None = None
    runpath_off: int | None = None
    strtab_vaddr: int | None = None

    pos = dyn_offset
    end = min(len(data), dyn_offset + dyn_size) if dyn_size else len(data)
    while pos + entry_sz <= end:
        d_tag, d_val = struct.unpack_from(entry_fmt, data, pos)
        pos += entry_sz
        if d_tag == 0:
            break
        elif d_tag == 1:
            needed_offsets.append(d_val)
        elif d_tag == 5:
            strtab_vaddr = d_val
        elif d_tag == 10:
            strtab_size = d_val
        elif d_tag == 14:
            soname_off = d_val
        elif d_tag in (15, 29):
            runpath_off = d_val

    if strtab_off is None and strtab_vaddr is not None:
        strtab_off = vaddr_to_offset(strtab_vaddr)
    if strtab_off is None or strtab_off >= len(data):
        return arch, "", [], ""

    max_end = min(len(data), strtab_off + strtab_size) if strtab_size else len(data)

    def read_cstr(rel: int) -> str:
        start = strtab_off + rel
        if start >= max_end:
            return ""
        nul = data.find(b"\x00", start, max_end)
        return data[start : (nul if nul != -1 else max_end)].decode("utf-8", errors="replace")

    soname = read_cstr(soname_off) if soname_off is not None else ""
    runpath = read_cstr(runpath_off) if runpath_off is not None else ""
    needed = [s for s in (read_cstr(o) for o in needed_offsets) if s]
    return arch, soname, needed, runpath


def parse_pe_imports(data: bytes) -> tuple[str, list[str]]:
    if len(data) < 0x40 or data[:2] != PE_MAGIC:
        return "", []
    (pe_off,) = struct.unpack_from("<I", data, 0x3C)
    if pe_off + 24 > len(data) or data[pe_off : pe_off + 4] != b"PE\x00\x00":
        return "", []
    machine, num_sections, _, _, _, opt_hdr_size, _ = struct.unpack_from("<HHIIIHH", data, pe_off + 4)
    arch = {0x14C: "x86", 0x8664: "x86_64", 0xAA64: "aarch64"}.get(machine, f"pe-0x{machine:x}")
    opt_off = pe_off + 24
    if opt_off + 2 > len(data):
        return arch, []
    (magic,) = struct.unpack_from("<H", data, opt_off)
    if magic == 0x10B:
        dd_count_off, dd_off = opt_off + 92, opt_off + 96
    elif magic == 0x20B:
        dd_count_off, dd_off = opt_off + 108, opt_off + 112
    else:
        return arch, []
    if dd_count_off + 4 > len(data):
        return arch, []
    (num_rva,) = struct.unpack_from("<I", data, dd_count_off)
    if num_rva < 2 or dd_off + 16 > len(data):
        return arch, []
    import_rva, _ = struct.unpack_from("<II", data, dd_off + 8)
    if not import_rva:
        return arch, []

    sec_table_off = opt_off + opt_hdr_size
    sections: list[tuple[int, int, int]] = []
    for i in range(num_sections):
        soff = sec_table_off + i * 40
        if soff + 40 > len(data):
            break
        vsize, vaddr, raw_size, raw_ptr = struct.unpack_from("<IIII", data, soff + 8)
        sections.append((vaddr, max(vsize, raw_size), raw_ptr))

    def rva_to_off(rva: int) -> int | None:
        for vaddr, span, raw_ptr in sections:
            if vaddr <= rva < vaddr + span:
                off = raw_ptr + (rva - vaddr)
                return off if off < len(data) else None
        return None

    imp_off = rva_to_off(import_rva)
    if imp_off is None:
        return arch, []

    dlls: list[str] = []
    while imp_off + 20 <= len(data):
        orig_thunk, _, _, name_rva, first_thunk = struct.unpack_from("<IIIII", data, imp_off)
        imp_off += 20
        if not (orig_thunk or name_rva or first_thunk):
            break
        noff = rva_to_off(name_rva)
        if noff is None:
            continue
        nul = data.find(b"\x00", noff, min(len(data), noff + 260))
        if nul != -1:
            dlls.append(data[noff:nul].decode("ascii", errors="replace"))
    return arch, dlls


def classify_direct_status(hits: list[str], *, scope: str = "runtime") -> str:
    hit_set = set(hits)
    if not hit_set:
        return "unverified-no-string-hit"
    if scope in ("test", "build-tool"):
        return f"non-shipped-{scope}-needs-check"
    if hit_set <= {"gpl_mention", "fsf_mention", "gcc_runtime_exception"} and (
        "gcc_runtime_exception" in hit_set
    ):
        return "needs-review-gcc-exception"
    return "needs-review"


def inspect_binary_blob(
    *,
    display_path: str,
    entry_name: str,
    data: bytes,
    fmt: str,
    platform_tag: str,
    abi: str = "",
    scope: str = "runtime",
    graph_ns: str = "desktop",
) -> dict:
    sha256 = hashlib.sha256(data).hexdigest()
    arch, soname, deps, runpath = "", "", [], ""
    if fmt == "elf":
        arch, soname, deps, runpath = parse_elf_dynamic(data)
    elif fmt == "pe":
        arch, deps = parse_pe_imports(data)

    corpus = extract_printable_corpus(data, include_utf16le=(fmt == "pe"))
    hits, snippets = scan_patterns(corpus)

    for candidate in (entry_name, soname):
        if candidate and KNOWN_COPYLEFT_NAME_RE.search(candidate):
            if "known_copyleft_name" not in hits:
                hits.append("known_copyleft_name")
                snippets.append(f"[known_copyleft_name] matched '{candidate}'")

    return {
        "file": display_path,
        "platform": platform_tag,
        "scope": scope,
        "format": fmt,
        "arch_abi": f"{abi} ({arch})" if (abi and arch) else (abi or arch),
        "size_bytes": len(data),
        "sha256": sha256,
        "soname": soname,
        "status": classify_direct_status(hits, scope=scope),
        "hits": hits,
        "deps": deps,
        "flagged_deps": [],
        "runpath": runpath,
        "evidence": snippets,
        "_graph_ns": graph_ns,
        "_lookup_names": {entry_name, entry_name.lower(), soname, soname.lower()} - {""},
    }


def audit_zip_container(
    zf: zipfile.ZipFile,
    container_label: str,
    platform_tag: str,
    scope: str = "runtime",
    depth: int = 0,
) -> list[dict]:
    """Inspect .apk, .aab, .aar, or .jar in-memory for JNI .so, DEX, nested JARs, and META-INF notices."""
    out: list[dict] = []
    for info in sorted(zf.infolist(), key=lambda i: i.filename):
        if info.is_dir() or info.file_size > MAX_ARCHIVE_ENTRY_BYTES:
            continue
        inner = info.filename
        inner_name = Path(inner).name
        display = f"{container_label}!/{inner}"

        # Recurse into nested JARs inside AARs (e.g. classes.jar, libs/*.jar)
        if depth < 2 and inner.lower().endswith(".jar"):
            raw_jar = zf.read(info)
            try:
                with zipfile.ZipFile(io.BytesIO(raw_jar)) as nested_zf:
                    out.extend(
                        audit_zip_container(
                            nested_zf,
                            display,
                            platform_tag=platform_tag,
                            scope=scope,
                            depth=depth + 1,
                        )
                    )
            except zipfile.BadZipFile:
                pass
            continue

        abi_match = ANDROID_ABI_RE.search(inner)
        is_license_doc = bool(ARCHIVE_LICENSE_FILE_RE.search(inner))
        has_native_ext = Path(inner_name).suffix.lower() in NATIVE_EXTS or ".so." in inner_name
        is_dex = inner_name.lower().endswith(".dex") and inner_name.lower().startswith("classes")

        if not (abi_match or is_license_doc or has_native_ext or is_dex):
            continue

        data = zf.read(info)
        fmt = detect_magic_format(data[:12])

        if fmt in ("elf", "pe", "macho"):
            abi = abi_match.group(1) if abi_match else ""
            graph_ns = f"{container_label}:{abi or 'default'}"
            out.append(
                inspect_binary_blob(
                    display_path=display,
                    entry_name=inner_name,
                    data=data,
                    fmt=fmt,
                    platform_tag=platform_tag,
                    abi=abi,
                    scope=scope,
                    graph_ns=graph_ns,
                )
            )
        elif fmt == "dex" or is_license_doc:
            hits, snippets = scan_patterns(
                data if is_license_doc else extract_printable_corpus(data, include_utf16le=False)
            )
            if hits:
                out.append(
                    {
                        "file": display,
                        "platform": platform_tag,
                        "scope": scope,
                        "format": "archive-license" if is_license_doc else "dex",
                        "arch_abi": "dalvik-dex" if fmt == "dex" else "",
                        "size_bytes": len(data),
                        "sha256": hashlib.sha256(data).hexdigest(),
                        "soname": "",
                        "status": classify_direct_status(hits, scope=scope),
                        "hits": hits,
                        "deps": [],
                        "flagged_deps": [],
                        "runpath": "",
                        "evidence": snippets,
                        "_graph_ns": "",
                        "_lookup_names": set(),
                    }
                )
    return out


def parse_android_gradle_declarations(
    root_dir: Path, gradle_cache_dir: Path | None = None
) -> list[dict]:
    """Audit Android libs.versions.toml & build.gradle(.kts) coordinates (+ optional cached AARs/JARs)."""
    records: list[dict] = []
    excluded = {".gradle", "build", ".git"}

    toml_set: set[Path] = {
        p.resolve()
        for p in root_dir.rglob("libs.versions.toml")
        if p.is_file() and not (excluded & set(p.parts))
    }
    # Follow settings.gradle(.kts) `from(files("../dependencies/android/libs.versions.toml"))`
    catalog_ref_re = re.compile(r'from\s*\(\s*files\s*\(\s*["\']([^"\']+libs\.versions\.toml)["\']\s*\)\s*\)')
    for sf in root_dir.rglob("settings.gradle*"):
        if sf.is_file() and not (excluded & set(sf.parts)):
            for m in catalog_ref_re.finditer(sf.read_text(encoding="utf-8", errors="ignore")):
                candidate = (sf.parent / m.group(1)).resolve()
                if candidate.is_file():
                    toml_set.add(candidate)

    build_files = sorted(
        p
        for p in root_dir.rglob("build.gradle*")
        if p.is_file() and not (excluded & set(p.parts))
    )
    if not toml_set and not build_files:
        return records

    catalog_libs: dict[str, tuple[str, str, str, str]] = {}
    for tp in sorted(toml_set):
        try:
            doc = tomllib.loads(tp.read_text(encoding="utf-8"))
        except Exception:
            continue
        versions = {k: str(v) for k, v in (doc.get("versions") or {}).items()}
        rel_tp = safe_relpath(tp, root_dir)
        for alias, spec in (doc.get("libraries") or {}).items():
            norm_alias = alias.replace("-", ".").replace("_", ".")
            group = artifact = ver = ""
            if isinstance(spec, str):
                parts = spec.split(":")
                if len(parts) >= 2:
                    group, artifact = parts[0], parts[1]
                    ver = parts[2] if len(parts) >= 3 else ""
            elif isinstance(spec, dict):
                if "module" in spec:
                    parts = str(spec["module"]).split(":")
                    if len(parts) >= 2:
                        group, artifact = parts[0], parts[1]
                else:
                    group = str(spec.get("group") or "")
                    artifact = str(spec.get("name") or "")
                v_spec = spec.get("version")
                if isinstance(v_spec, str):
                    ver = v_spec
                elif isinstance(v_spec, dict) and "ref" in v_spec:
                    ver = versions.get(str(v_spec["ref"]), "")
            if group and artifact:
                catalog_libs[norm_alias] = (group, artifact, ver, rel_tp)

    alias_scopes: dict[str, tuple[str, str]] = {}
    literal_deps: list[tuple[str, str, str, str, str]] = []
    cfg_pat = (
        r"(implementation|api|compileOnly|runtimeOnly|"
        r"debugImplementation|testImplementation|androidTestImplementation)"
    )
    alias_call_re = re.compile(rf"\b{cfg_pat}\s*\(\s*(?:platform\(\s*)?libs\.([A-Za-z0-9_.]+)")
    literal_call_re = re.compile(
        rf'\b{cfg_pat}\s*\(\s*["\']([^"\':]+):([^"\':]+):([^"\']+)["\']\s*\)'
    )

    def map_scope(cfg: str) -> str:
        low = cfg.lower()
        if "test" in low:
            return "test"
        if low.startswith("debug"):
            return "debug"
        return "runtime"

    for bf in build_files:
        text = bf.read_text(encoding="utf-8", errors="ignore")
        rel_bf = safe_relpath(bf, root_dir)
        for m in alias_call_re.finditer(text):
            cfg, dotted_alias = m.group(1), m.group(2)
            alias_scopes[dotted_alias] = (map_scope(cfg), f"{rel_bf} ({cfg})")
        for m in literal_call_re.finditer(text):
            cfg, g, a, v = m.group(1), m.group(2), m.group(3), m.group(4)
            literal_deps.append((g, a, v, map_scope(cfg), f"{rel_bf} ({cfg})"))

    resolved_coords: list[tuple[str, str, str, str, str]] = []
    for norm_alias, (g, a, v, rel_tp) in sorted(catalog_libs.items()):
        scope, usage_loc = alias_scopes.get(norm_alias, ("catalog-only" if build_files else "catalog", rel_tp))
        resolved_coords.append((g, a, v, scope, usage_loc))
    resolved_coords.extend(literal_deps)

    for g, a, v, scope, usage_loc in resolved_coords:
        coord = f"{g}:{a}:{v}" if v else f"{g}:{a}"
        hits: list[str] = []
        snippets: list[str] = [f"declared in {usage_loc}"]
        if KNOWN_STRICT_GPL_COORD_RE.search(coord):
            hits.append("gpl_mention")
            snippets.append(f"[gpl_mention] coordinate '{coord}' indicates GPL build")
        if KNOWN_COPYLEFT_NAME_RE.search(coord):
            hits.append("known_copyleft_name")
            snippets.append(
                f"[known_copyleft_name] Android native/media package '{coord}' requires AAR .so & LGPL/GPL review"
            )
        if g == "junit" and a == "junit":
            hits.append("epl_cddl_mention")
            snippets.append("[epl_cddl_mention] JUnit 4 is EPL-1.0 (confirm test-only scope)")

        cached_archives: list[Path] = []
        if gradle_cache_dir and v and gradle_cache_dir.is_dir():
            coord_dir = gradle_cache_dir / g / a / v
            if coord_dir.is_dir():
                cached_archives = sorted(
                    p
                    for p in coord_dir.rglob("*")
                    if p.suffix.lower() in {".aar", ".jar"}
                    and not p.name.endswith(("-sources.jar", "-javadoc.jar"))
                )

        records.append(
            {
                "file": f"gradle://{coord}",
                "platform": "android",
                "scope": scope,
                "format": "gradle-dependency",
                "arch_abi": "aar/jar-cached" if cached_archives else "declaration-only",
                "size_bytes": 0,
                "sha256": "",
                "soname": f"{g}:{a}",
                "status": classify_direct_status(hits, scope="test" if scope == "test" else "runtime"),
                "hits": hits,
                "deps": [],
                "flagged_deps": [],
                "runpath": "",
                "evidence": snippets,
                "_graph_ns": "",
                "_lookup_names": set(),
            }
        )

        for arch_path in cached_archives:
            try:
                with zipfile.ZipFile(arch_path) as zf:
                    records.extend(
                        audit_zip_container(
                            zf,
                            f"gradle-cache://{arch_path.name}",
                            platform_tag="android",
                            scope=scope,
                        )
                    )
            except zipfile.BadZipFile:
                pass

    return records


def infer_platform(rel_posix: str, ext: str, root_name: str = "") -> str:
    parts_low = {p.lower() for p in Path(rel_posix).parts}
    if root_name:
        parts_low.add(root_name.lower())
    if ext in {".apk", ".aab", ".aar"} or "android" in parts_low or "jnilibs" in parts_low:
        return "android"
    if ext in {".dll", ".pyd", ".exe"} or "windows" in parts_low:
        return "windows"
    if ext == ".dylib":
        return "macos"
    return "linux"


def audit_paths(
    targets: list[Path],
    out_csv: Path,
    *,
    include_gradle_cache: bool = False,
    gradle_user_home: Path | None = None,
) -> list[dict[str, str]]:
    records: list[dict] = []
    providers: dict[tuple[str, str], list[int]] = {}
    env_gradle_home = os.environ.get("GRADLE_USER_HOME")
    gradle_root = (
        gradle_user_home
        if gradle_user_home is not None
        else (Path(env_gradle_home) if env_gradle_home else (Path.home() / ".gradle"))
    )
    default_cache = gradle_root / "caches" / "modules-2" / "files-2.1"
    skip_dirs = {
        ".git",
        ".gradle",
        ".kotlin",
        "__pycache__",
        ".windows-build-venv",
        ".winbuild-venv",
        ".venv",
        ".wix",
        ".flatpak-builder",
        "pyinstaller",
        "work",
        "msi-intermediate",
        "native-hwinfo",
    }

    for target in targets:
        if target.is_file():
            root_dir = target.parent
            root_name = root_dir.resolve().name
            candidates = [target]
        elif target.is_dir():
            root_dir = target
            root_name = root_dir.resolve().name
            records.extend(
                parse_android_gradle_declarations(
                    root_dir, gradle_cache_dir=default_cache if include_gradle_cache else None
                )
            )
            candidates = sorted(root_dir.rglob("*"))
        else:
            print(f"WARNING: Target path does not exist and was skipped: {target}")
            continue

        has_win_dist = (root_dir / "windows" / "dist").is_dir() or (
            root_name.lower() == "windows" and (root_dir / "dist").is_dir()
        )

        for path in candidates:
            rel_parts = path.relative_to(root_dir).parts if path != root_dir else ()
            if any(part in skip_dirs for part in rel_parts):
                continue
            rel_parts_low = tuple(p.lower() for p in rel_parts)
            is_under_android = root_name.lower() == "android" or "android" in rel_parts_low
            if is_under_android and "build" in rel_parts_low:
                continue
            if has_win_dist:
                win_rel = (
                    rel_parts_low[1:]
                    if (rel_parts_low and rel_parts_low[0] == "windows")
                    else (rel_parts_low if root_name.lower() == "windows" else ())
                )
                if win_rel[:2] in {("build", "ffmpeg"), ("build", "native-codec")} or (
                    win_rel[:3] == ("build", "qt-preview", "hardware")
                ):
                    continue
            rel = str(path.relative_to(root_dir)) if len(targets) == 1 else str(path)
            rel_posix = rel.replace("\\", "/")
            ext = path.suffix.lower()
            platform_tag = infer_platform(rel_posix, ext, root_name=root_name)
            scope = (
                "build-tool"
                if rel_posix.endswith("gradle/wrapper/gradle-wrapper.jar")
                else "runtime"
            )

            if path.is_symlink():
                link_target = str(os.readlink(path))
                if ext in NATIVE_EXTS or ".so." in path.name:
                    records.append(
                        {
                            "file": rel,
                            "platform": platform_tag,
                            "scope": scope,
                            "format": "symlink",
                            "arch_abi": "",
                            "size_bytes": 0,
                            "sha256": "",
                            "soname": path.name,
                            "status": "symlink",
                            "hits": [],
                            "deps": [link_target],
                            "flagged_deps": [],
                            "runpath": "",
                            "evidence": [f"symlink -> {link_target}"],
                            "_graph_ns": f"fs:{platform_tag}:default",
                            "_lookup_names": {path.name, path.name.lower()},
                        }
                    )
                continue

            if not path.is_file():
                continue

            if ext in ANDROID_ARCHIVE_EXTS:
                if scope == "build-tool":
                    continue
                try:
                    with zipfile.ZipFile(path) as zf:
                        records.extend(
                            audit_zip_container(zf, rel_posix, platform_tag=platform_tag, scope=scope)
                        )
                except zipfile.BadZipFile:
                    pass
                continue

            fmt = detect_file_format(path)
            has_native_name = ext in NATIVE_EXTS or ".so." in path.name
            if fmt not in ("elf", "pe", "macho") and not has_native_name:
                continue

            abi_match = ANDROID_ABI_RE.search(rel_posix)
            abi = abi_match.group(1) if abi_match else ""
            graph_ns = f"fs:{platform_tag}:{abi or 'default'}"
            data = path.read_bytes()
            records.append(
                inspect_binary_blob(
                    display_path=rel,
                    entry_name=path.name,
                    data=data,
                    fmt=fmt or "unknown",
                    platform_tag=platform_tag,
                    abi=abi,
                    scope=scope,
                    graph_ns=graph_ns,
                )
            )

    for idx, rec in enumerate(records):
        ns = rec.get("_graph_ns") or ""
        if not ns:
            continue
        for name in rec.get("_lookup_names") or ():
            providers.setdefault((ns, name), []).append(idx)

    # Propagate copyleft flags across DT_NEEDED / PE DLL edges within the same (container, ABI) scope
    directly_flagged = {i for i, r in enumerate(records) if r["status"] == "needs-review"}
    for i, rec in enumerate(records):
        ns = rec.get("_graph_ns") or ""
        if not ns or rec["format"] == "symlink":
            continue
        visited: set[int] = {i}
        queue: deque[tuple[int, str]] = deque()
        for dep in rec["deps"]:
            targets_idx = providers.get((ns, dep)) or providers.get((ns, dep.lower()), [])
            for tidx in targets_idx:
                if tidx not in visited:
                    visited.add(tidx)
                    queue.append((tidx, dep))

        flagged_via: list[str] = []
        while queue:
            curr_idx, chain = queue.popleft()
            if curr_idx in directly_flagged:
                flagged_via.append(chain)
            for next_dep in records[curr_idx]["deps"]:
                targets_idx = (
                    providers.get((ns, next_dep)) or providers.get((ns, next_dep.lower()), [])
                )
                for nidx in targets_idx:
                    if nidx not in visited:
                        visited.add(nidx)
                        queue.append((nidx, f"{chain}->{next_dep}"))

        if flagged_via:
            rec["flagged_deps"] = list(dict.fromkeys(flagged_via))
            if rec["status"] != "needs-review":
                rec["status"] = "needs-review-linked-to-flagged"

    fieldnames = [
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
    rows: list[dict[str, str]] = [
        {
            "file": r["file"],
            "platform": r["platform"],
            "scope": r["scope"],
            "format": r["format"],
            "arch_abi": r["arch_abi"],
            "size_bytes": str(r["size_bytes"]),
            "sha256": r["sha256"],
            "soname": r["soname"],
            "status": r["status"],
            "hits": ",".join(r["hits"]),
            "flagged_deps": " | ".join(r["flagged_deps"]),
            "deps": " | ".join(r["deps"]),
            "runpath": r["runpath"],
            "evidence": " || ".join(r["evidence"]),
        }
        for r in records
    ]

    out_csv.parent.mkdir(parents=True, exist_ok=True)
    with out_csv.open("w", newline="", encoding="utf-8") as f:
        writer = csv.DictWriter(f, fieldnames=fieldnames)
        writer.writeheader()
        writer.writerows(rows)

    return rows


def main() -> None:
    parser = argparse.ArgumentParser(
        description="Static cross-platform desktop + Android native binary & package license triage."
    )
    parser.add_argument(
        "targets",
        nargs="*",
        default=[Path(".")],
        type=Path,
        help="Directories or .apk/.aab/.aar/.so/.dll files to scan (defaults to current repo root).",
    )
    parser.add_argument(
        "-o",
        "--output",
        default=Path("native_lib_audit.csv"),
        type=Path,
        help="Output CSV path.",
    )
    parser.add_argument(
        "--include-gradle-cache",
        action="store_true",
        help="Also inspect cached .aar/.jar binaries in ~/.gradle/caches for declared Android dependencies.",
    )
    parser.add_argument(
        "--gradle-user-home",
        default=None,
        type=Path,
        help="Optional Gradle user home directory (defaults to GRADLE_USER_HOME or ~/.gradle).",
    )
    args = parser.parse_args()
    rows = audit_paths(
        args.targets,
        args.output,
        include_gradle_cache=args.include_gradle_cache,
        gradle_user_home=args.gradle_user_home,
    )
    counts: dict[tuple[str, str], int] = {}
    for row in rows:
        key = (row["platform"], row["status"])
        counts[key] = counts.get(key, 0) + 1
    print(f"Audited {len(rows)} entries -> {args.output}")
    for (plat, status), count in sorted(counts.items()):
        print(f"  [{plat}] {status}: {count}")


if __name__ == "__main__":
    main()