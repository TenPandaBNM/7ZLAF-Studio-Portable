#!/usr/bin/env python3
# SPDX-License-Identifier: MPL-2.0
"""Build and verify libzlaf_symphonia_jni.so for all 4 Android ABIs (strictly API 26).

Resolves Android NDK 27.3.13750724 on Windows or Linux CI, compiles with API-26
Clang wrappers (`-D__ANDROID_API__=26`, `-Wl,-z,max-page-size=16384`), strips
and copies the resulting shared libraries to `--out-dir`, and optionally runs
`--verify-elf` checks via NDK `llvm-readobj` and `llvm-nm` to verify:
  (a) zero SHT_RELR / DT_RELR entries (Android 8.0 API 26 linker safety),
  (b) DT_NEEDED subset of {"libc.so", "libm.so", "libdl.so", "liblog.so"}, and
  (c) zero post-API-26 Bionic undefined symbols against sysroot API-26 libc.so.
"""

from __future__ import annotations

import argparse
import os
import platform
import re
import shutil
import subprocess
import sys
from dataclasses import dataclass
from pathlib import Path

REQUIRED_NDK_VERSION = "27.3.13750724"
LIB_NAME = "libzlaf_symphonia_jni.so"
ALLOWED_DT_NEEDED = {"libc.so", "libm.so", "libdl.so", "liblog.so"}
FORBIDDEN_POST_API26_SYMBOLS = {
    "getrandom",
    "aligned_alloc",
    "memfd_create",
    "statx",
    "copy_file_range",
}
FORBIDDEN_PREFIXES = ("android_fdsan_",)


@dataclass(frozen=True)
class AbiTarget:
    rust_triple: str
    android_abi: str
    clang_prefix: str
    sysroot_triple: str


TARGETS: tuple[AbiTarget, ...] = (
    AbiTarget(
        rust_triple="aarch64-linux-android",
        android_abi="arm64-v8a",
        clang_prefix="aarch64-linux-android26-clang",
        sysroot_triple="aarch64-linux-android",
    ),
    AbiTarget(
        rust_triple="armv7-linux-androideabi",
        android_abi="armeabi-v7a",
        clang_prefix="armv7a-linux-androideabi26-clang",
        sysroot_triple="arm-linux-androideabi",
    ),
    AbiTarget(
        rust_triple="x86_64-linux-android",
        android_abi="x86_64",
        clang_prefix="x86_64-linux-android26-clang",
        sysroot_triple="x86_64-linux-android",
    ),
    AbiTarget(
        rust_triple="i686-linux-android",
        android_abi="x86",
        clang_prefix="i686-linux-android26-clang",
        sysroot_triple="i686-linux-android",
    ),
)


def detect_host_tag() -> str:
    sys_name = platform.system().lower()
    if sys_name == "windows":
        return "windows-x86_64"
    if sys_name == "linux":
        return "linux-x86_64"
    if sys_name == "darwin":
        return "darwin-x86_64"
    raise RuntimeError(f"Unsupported host OS: {sys_name}")


def resolve_ndk_root(explicit: str | None) -> Path:
    candidates: list[Path] = []
    if explicit:
        candidates.append(Path(explicit))
    for env_key in ("ANDROID_NDK_ROOT", "ANDROID_NDK_HOME", "NDK_HOME"):
        val = os.environ.get(env_key)
        if val:
            candidates.append(Path(val))
    for sdk_env in ("ANDROID_HOME", "ANDROID_SDK_ROOT"):
        val = os.environ.get(sdk_env)
        if val:
            candidates.append(Path(val) / "ndk" / REQUIRED_NDK_VERSION)
    if platform.system().lower() == "windows":
        candidates.append(Path(r"F:\Android\Sdk\ndk") / REQUIRED_NDK_VERSION)
    else:
        candidates.append(Path.home() / "Android" / "Sdk" / "ndk" / REQUIRED_NDK_VERSION)

    for path in candidates:
        if path.is_dir():
            return path.resolve()
    searched = ", ".join(str(p) for p in candidates)
    raise FileNotFoundError(
        f"Android NDK {REQUIRED_NDK_VERSION} not found. Checked: {searched}"
    )


def resolve_llvm_bin(ndk_root: Path) -> Path:
    host_tag = detect_host_tag()
    llvm_bin = ndk_root / "toolchains" / "llvm" / "prebuilt" / host_tag / "bin"
    if not llvm_bin.is_dir():
        raise FileNotFoundError(f"NDK LLVM bin directory not found: {llvm_bin}")
    return llvm_bin


def tool_path(llvm_bin: Path, base_name: str, is_clang_wrapper: bool = False) -> Path:
    if platform.system().lower() == "windows":
        ext = ".cmd" if is_clang_wrapper else ".exe"
        candidate = llvm_bin / f"{base_name}{ext}"
        if candidate.is_file():
            return candidate
    candidate = llvm_bin / base_name
    if candidate.is_file():
        return candidate
    raise FileNotFoundError(f"Required NDK tool missing: {candidate}")


def run_cmd(cmd: list[str], env: dict[str, str] | None = None, cwd: Path | None = None) -> subprocess.CompletedProcess[str]:
    result = subprocess.run(
        cmd,
        env=env,
        cwd=str(cwd) if cwd else None,
        text=True,
        capture_output=True,
        check=False,
    )
    if result.returncode != 0:
        raise RuntimeError(
            f"Command failed ({result.returncode}): {' '.join(cmd)}\n"
            f"STDOUT:\n{result.stdout}\nSTDERR:\n{result.stderr}"
        )
    return result


def build_target(
    crate_dir: Path,
    llvm_bin: Path,
    out_dir: Path,
    target: AbiTarget,
    profile: str,
) -> Path:
    clang = tool_path(llvm_bin, target.clang_prefix, is_clang_wrapper=True)
    llvm_ar = tool_path(llvm_bin, "llvm-ar")
    llvm_strip = tool_path(llvm_bin, "llvm-strip")

    env = os.environ.copy()
    triple_upper = target.rust_triple.upper().replace("-", "_")
    triple_lower = target.rust_triple.replace("-", "_")

    env[f"CARGO_TARGET_{triple_upper}_LINKER"] = str(clang)
    env[f"CC_{triple_lower}"] = str(clang)
    env[f"AR_{triple_lower}"] = str(llvm_ar)
    env[f"CFLAGS_{triple_lower}"] = "-D__ANDROID_API__=26"

    # Append 16 KiB ELF page alignment + API-26 safety without clobbering existing flags.
    rustflags_key = f"CARGO_TARGET_{triple_upper}_RUSTFLAGS"
    extra_flags = "-C link-arg=-Wl,-z,max-page-size=16384"
    existing = env.get(rustflags_key, "").strip()
    env[rustflags_key] = f"{existing} {extra_flags}".strip()

    cargo_cmd = ["cargo", "build", "--target", target.rust_triple, "--locked"]
    if profile == "release":
        cargo_cmd.append("--release")

    print(f"[build] {target.android_abi} ({target.rust_triple}) via {clang.name} ...")
    run_cmd(cargo_cmd, env=env, cwd=crate_dir)

    target_root = Path(env["CARGO_TARGET_DIR"]) if env.get("CARGO_TARGET_DIR") else (crate_dir / "target")
    built_so = target_root / target.rust_triple / profile / LIB_NAME
    if not built_so.is_file():
        raise FileNotFoundError(f"Expected output library missing: {built_so}")

    dest_dir = out_dir / target.android_abi
    dest_dir.mkdir(parents=True, exist_ok=True)
    dest_so = dest_dir / LIB_NAME
    shutil.copy2(built_so, dest_so)
    run_cmd([str(llvm_strip), "--strip-unneeded", str(dest_so)])
    print(f"[build] -> {dest_so} ({dest_so.stat().st_size} bytes)")
    return dest_so


def parse_undefined_symbols(nm_output: str) -> tuple[set[str], set[str]]:
    """Returns `(strong_undef, weak_undef)` parsed from `llvm-nm -D -u` output."""
    strong: set[str] = set()
    weak: set[str] = set()
    for line in nm_output.splitlines():
        parts = line.split()
        if len(parts) < 2:
            continue
        sym_type = parts[-2]
        sym = parts[-1].split("@", 1)[0]
        if not sym:
            continue
        if sym_type == "w":
            weak.add(sym)
        else:
            strong.add(sym)
    return strong, weak


def parse_defined_symbols(nm_output: str) -> set[str]:
    syms: set[str] = set()
    for line in nm_output.splitlines():
        parts = line.split()
        if len(parts) < 2:
            continue
        sym_type = parts[-2]
        if sym_type.upper() == "U":
            continue
        sym = parts[-1].split("@", 1)[0]
        if sym:
            syms.add(sym)
    return syms


def verify_elf(llvm_bin: Path, target: AbiTarget, so_path: Path) -> None:
    readobj = tool_path(llvm_bin, "llvm-readobj")
    llvm_nm = tool_path(llvm_bin, "llvm-nm")
    sysroot_libc = (
        llvm_bin.parent
        / "sysroot"
        / "usr"
        / "lib"
        / target.sysroot_triple
        / "26"
        / "libc.so"
    )
    if not sysroot_libc.is_file():
        raise FileNotFoundError(f"API-26 sysroot libc.so missing: {sysroot_libc}")

    # (a) Zero SHT_RELR / DT_RELR
    sec_out = run_cmd([str(readobj), "--sections", "--dynamic-table", str(so_path)]).stdout
    if re.search(r"\bSHT_RELR\b|\bDT_RELR\b|\bRELR\b", sec_out):
        raise RuntimeError(f"[{target.android_abi}] Forbidden RELR section/dynamic tag in {so_path}")

    # (b) DT_NEEDED subset check
    needed = set(re.findall(r"NEEDED\s+Shared library:\s+\[([^\]]+)\]", sec_out))
    disallowed = needed - ALLOWED_DT_NEEDED
    if disallowed:
        raise RuntimeError(
            f"[{target.android_abi}] Disallowed DT_NEEDED entries {sorted(disallowed)}; "
            f"found {sorted(needed)}"
        )

    # (c) Zero forbidden strong post-API-26 Bionic undefined symbols + verify against API-26 sysroot.
    # Weak (`w`) references like Rust std's optional `getrandom` resolve to NULL on API 26 without
    # failing dlopen; they are reported explicitly. `android_fdsan_*` is rejected even if weak.
    so_undef_out = run_cmd([str(llvm_nm), "-D", "-u", str(so_path)]).stdout
    strong_undef, weak_undef = parse_undefined_symbols(so_undef_out)

    bad_exact = strong_undef & FORBIDDEN_POST_API26_SYMBOLS
    bad_prefix = {(s) for s in (strong_undef | weak_undef) if s.startswith(FORBIDDEN_PREFIXES)}
    if bad_exact or bad_prefix:
        raise RuntimeError(
            f"[{target.android_abi}] Post-API-26 forbidden undefined symbols: "
            f"{sorted(bad_exact | bad_prefix)}"
        )

    weak_post26 = sorted(weak_undef & FORBIDDEN_POST_API26_SYMBOLS)

    # Verify every strong undefined symbol is exported by API-26 libc.so, libm.so, libdl.so, or liblog.so.
    sysroot_dir_26 = sysroot_libc.parent
    exported: set[str] = set()
    for lib_name in sorted(ALLOWED_DT_NEEDED):
        lib_file = sysroot_dir_26 / lib_name
        if lib_file.is_file():
            out = run_cmd([str(llvm_nm), "-D", "--defined-only", str(lib_file)]).stdout
            exported |= parse_defined_symbols(out)

    missing_from_api26 = sorted(s for s in strong_undef if s not in exported)
    if missing_from_api26:
        raise RuntimeError(
            f"[{target.android_abi}] Strong undefined symbols missing from API-26 sysroot libs: "
            f"{missing_from_api26}"
        )

    # Verify exported JNI entry points exist.
    so_def_out = run_cmd([str(llvm_nm), "-D", "--defined-only", str(so_path)]).stdout
    def_syms = parse_defined_symbols(so_def_out)
    required_jni = {
        "Java_com_github_tenpandabnm_zlafplayer_decoder_SymphoniaJniBridge_nativeOpenFd",
        "Java_com_github_tenpandabnm_zlafplayer_decoder_SymphoniaJniBridge_nativeGetStreamInfo",
        "Java_com_github_tenpandabnm_zlafplayer_decoder_SymphoniaJniBridge_nativeGetCodecName",
        "Java_com_github_tenpandabnm_zlafplayer_decoder_SymphoniaJniBridge_nativeDecodeInto",
        "Java_com_github_tenpandabnm_zlafplayer_decoder_SymphoniaJniBridge_nativeSeekFrame",
        "Java_com_github_tenpandabnm_zlafplayer_decoder_SymphoniaJniBridge_nativeClose",
    }
    missing_jni = sorted(required_jni - def_syms)
    if missing_jni:
        raise RuntimeError(f"[{target.android_abi}] Missing JNI exports: {missing_jni}")

    weak_note = f", weak-optional={weak_post26}" if weak_post26 else ""
    print(
        f"[verify-elf] PASS {target.android_abi}: RELR=0, "
        f"DT_NEEDED={sorted(needed)}, strong-undef={len(strong_undef)} (all in API-26 sysroot)"
        f"{weak_note}, JNI exports=6/6"
    )


def main() -> int:
    parser = argparse.ArgumentParser(description="Build libzlaf_symphonia_jni.so for Android API 26 (4 ABIs)")
    parser.add_argument("--ndk-root", default=None, help="Explicit Android NDK 27.3.13750724 path")
    parser.add_argument(
        "--out-dir",
        default=None,
        help="Output jniLibs directory (default: android/app/build/generated/symphoniaJniLibs)",
    )
    parser.add_argument("--profile", choices=("release", "debug"), default="release")
    parser.add_argument("--verify-elf", action="store_true", help="Run API-26 ELF/symbol checks")
    parser.add_argument("--verify-only", action="store_true", help="Skip cargo build and verify existing .so files")
    parser.add_argument("--abi", action="append", default=None, help="Limit to specific ABI(s)")
    args = parser.parse_args()

    crate_dir = Path(__file__).resolve().parent
    repo_root = crate_dir.parent.parent.parent
    out_dir = (
        Path(args.out_dir).resolve()
        if args.out_dir
        else (repo_root / "android" / "app" / "build" / "generated" / "symphoniaJniLibs")
    )

    ndk_root = resolve_ndk_root(args.ndk_root)
    llvm_bin = resolve_llvm_bin(ndk_root)
    print(f"[ndk] {ndk_root}")
    print(f"[out] {out_dir}")

    selected = TARGETS
    if args.abi:
        wanted = set(args.abi)
        selected = tuple(t for t in TARGETS if t.android_abi in wanted or t.rust_triple in wanted)
        if not selected:
            raise ValueError(f"No matching ABIs for {sorted(wanted)}")

    for target in selected:
        if args.verify_only:
            so_path = out_dir / target.android_abi / LIB_NAME
            if not so_path.is_file():
                raise FileNotFoundError(f"Missing .so for verify-only: {so_path}")
        else:
            so_path = build_target(crate_dir, llvm_bin, out_dir, target, args.profile)
        if args.verify_elf or args.verify_only:
            verify_elf(llvm_bin, target, so_path)

    return 0


if __name__ == "__main__":
    sys.exit(main())
