#!/usr/bin/env python3
"""Cross-platform CMake builder and CTest runner for native C11/C++23 lib7zlaf."""

from __future__ import annotations

import argparse
import os
from pathlib import Path
import shutil
import subprocess
import sys


def _configure_windows_msvc_env(env: dict[str, str], drive_root: Path) -> None:
    """Populate MSVC + Windows SDK environment if cl.exe is not already on PATH."""
    if shutil.which("cl", path=env.get("PATH")):
        return

    msvc_base = drive_root / "BuildTools" / "VC" / "Tools" / "MSVC"
    kits_root = drive_root / "WindowsKits" / "Windows Kits" / "10"
    if not msvc_base.is_dir() or not kits_root.is_dir():
        return

    msvc_versions = sorted((p for p in msvc_base.iterdir() if p.is_dir()), reverse=True)
    inc_root = kits_root / "Include"
    sdk_versions = sorted((p.name for p in inc_root.iterdir() if p.is_dir()), reverse=True) if inc_root.is_dir() else []
    if not msvc_versions or not sdk_versions:
        return

    msvc_dir = msvc_versions[0]
    sdk_ver = sdk_versions[0]
    vc_bin = msvc_dir / "bin" / "Hostx64" / "x64"
    sdk_bin_ver = kits_root / "bin" / sdk_ver / "x64"
    sdk_bin = kits_root / "bin" / "x64"

    includes = [
        str(msvc_dir / "include"),
        str(kits_root / "Include" / sdk_ver / "ucrt"),
        str(kits_root / "Include" / sdk_ver / "shared"),
        str(kits_root / "Include" / sdk_ver / "um"),
        str(kits_root / "Include" / sdk_ver / "winrt"),
        str(kits_root / "Include" / sdk_ver / "cppwinrt"),
    ]
    libs = [
        str(msvc_dir / "lib" / "x64"),
        str(kits_root / "Lib" / sdk_ver / "ucrt" / "x64"),
        str(kits_root / "Lib" / sdk_ver / "um" / "x64"),
    ]
    extra_paths = [str(vc_bin), str(sdk_bin_ver), str(sdk_bin)]
    cmake_dir = drive_root / "cmake" / "bin"
    if cmake_dir.is_dir():
        extra_paths.append(str(cmake_dir))

    env["INCLUDE"] = ";".join(includes)
    env["LIB"] = ";".join(libs)
    env["PATH"] = ";".join([*extra_paths, env.get("PATH", "")])


def _find_tool(name: str, env: dict[str, str]) -> str | None:
    found = shutil.which(name, path=env.get("PATH"))
    if found:
        return found
    if sys.platform == "win32" and name == "cmake":
        base = Path(os.environ.get("ProgramFiles(x86)", r"C:\Program Files (x86)"))
        vswhere = base / "Microsoft Visual Studio" / "Installer" / "vswhere.exe"
        if vswhere.is_file():
            install = subprocess.check_output(
                [str(vswhere), "-latest", "-products", "*", "-property", "installationPath"],
                text=True,
            ).strip()
            cand = Path(install) / "Common7" / "IDE" / "CommonExtensions" / "Microsoft" / "CMake" / "CMake" / "bin" / "cmake.exe"
            if cand.is_file():
                return str(cand)
    return None


def _windows_pe_file_version(path: Path) -> str | None:
    if sys.platform != "win32" or not path.is_file():
        return None
    try:
        import ctypes
        from ctypes import wintypes

        ver = ctypes.windll.version  # type: ignore[attr-defined]
        size = ver.GetFileVersionInfoSizeW(str(path), None)
        if not size:
            return None
        buf = ctypes.create_string_buffer(size)
        if not ver.GetFileVersionInfoW(str(path), 0, size, buf):
            return None
        value_ptr = ctypes.c_void_p()
        value_len = wintypes.UINT()
        if not ver.VerQueryValueW(buf, r"\\", ctypes.byref(value_ptr), ctypes.byref(value_len)):
            return None
        fixed = ctypes.cast(value_ptr, ctypes.POINTER(ctypes.c_uint32 * (value_len.value // 4))).contents
        ms = fixed[2]
        ls = fixed[3]
        return f"{ms >> 16}.{(ms >> 0) & 0xFFFF}.{(ls >> 16)}.{ls & 0xFFFF}"
    except OSError:
        return None


def _verify_windows_qt_deploy(build_dir: Path) -> None:
    core = build_dir / "Qt6Core.dll"
    qwindows = build_dir / "platforms" / "qwindows.dll"
    if not core.is_file():
        return
    if not qwindows.is_file():
        raise SystemExit(
            "[build.py] platforms/qwindows.dll missing after windeployqt. "
            "Delete build/platforms and re-run scripts/build.py so the Windows GUI plugin is deployed."
        )
    core_ver = _windows_pe_file_version(core)
    win_ver = _windows_pe_file_version(qwindows)
    if core_ver and win_ver and core_ver != win_ver:
        raise SystemExit(
            f"[build.py] Qt deploy mismatch: Qt6Core.dll is {core_ver} but platforms/qwindows.dll is {win_ver}. "
            "Re-run windeployqt against the same Qt prefix (or delete build/platforms and rebuild)."
        )


def _discover_windows_qt6_prefix(drive_root: Path) -> Path | None:
    """Auto-discover Qt 6 MSVC x64 SDK on the workspace drive or C:\\Qt."""
    for env_key in ("Qt6_DIR", "QT_ROOT_DIR", "CMAKE_PREFIX_PATH"):
        raw = os.environ.get(env_key, "").strip()
        if raw:
            cand = Path(raw.split(";")[0])
            if (cand / "lib" / "cmake" / "Qt6" / "Qt6Config.cmake").is_file():
                return cand
            if (cand / "Qt6Config.cmake").is_file():
                return cand.parent.parent.parent
    for root in (drive_root / "Qt", Path(r"C:\Qt")):
        if not root.is_dir():
            continue
        versions = sorted((p for p in root.iterdir() if p.is_dir() and p.name[:1].isdigit()), reverse=True)
        for ver_dir in versions:
            for arch_name in ("msvc2022_64", "msvc2019_64"):
                cand = ver_dir / arch_name
                if (cand / "lib" / "cmake" / "Qt6" / "Qt6Config.cmake").is_file():
                    return cand
    return None


def ensure_hwinfo(source_dir: Path, build_dir: Path, env: dict[str, str]) -> Path:
    """Ensure target-OS vendored lfreist/hwinfo static library is staged before CMake configure."""
    hw_prebuilt = source_dir / "third_party" / "hwinfo" / "prebuilt"
    expected_lib = (
        hw_prebuilt / "lib" / "hwinfo_cpu.lib"
        if os.name == "nt"
        else hw_prebuilt / "lib" / "libhwinfo_cpu.a"
    )
    foreign_lib = (
        hw_prebuilt / "lib" / "libhwinfo_cpu.a"
        if os.name == "nt"
        else hw_prebuilt / "lib" / "hwinfo_cpu.lib"
    )
    if foreign_lib.is_file():
        shutil.rmtree(hw_prebuilt, ignore_errors=True)
    hwinfo_builder = source_dir / "third_party" / "hwinfo" / "build_hwinfo.py"
    if hwinfo_builder.is_file() and not expected_lib.is_file():
        subprocess.run(
            [
                sys.executable,
                str(hwinfo_builder),
                "--build-dir",
                str(build_dir / "_hwinfo_stage"),
                "--output-dir",
                str(hw_prebuilt),
            ],
            env=env,
            check=True,
        )
    return hw_prebuilt


# Must match CMakeLists.txt FetchContent GIT_TAG for xz_liblzma.
ZLAF_REQUIRED_XZ_TAG = "v5.8.5"


def _xz_src_candidates(build_dir: Path) -> list[Path]:
    deps = build_dir / "_deps"
    return [
        deps / "xz_liblzma-src",
        deps / "xz-src",
    ]


def _read_lzma_version_h(src_dir: Path) -> tuple[int, int, int] | None:
    version_h = src_dir / "src" / "liblzma" / "api" / "lzma" / "version.h"
    if not version_h.is_file():
        return None
    majors: dict[str, int] = {}
    text = version_h.read_text(encoding="utf-8", errors="replace")
    for key in ("LZMA_VERSION_MAJOR", "LZMA_VERSION_MINOR", "LZMA_VERSION_PATCH"):
        for line in text.splitlines():
            line = line.strip()
            if line.startswith("#define") and key in line:
                parts = line.split()
                if len(parts) >= 3 and parts[1] == key:
                    try:
                        majors[key] = int(parts[2])
                    except ValueError:
                        return None
                    break
    if len(majors) != 3:
        return None
    return majors["LZMA_VERSION_MAJOR"], majors["LZMA_VERSION_MINOR"], majors["LZMA_VERSION_PATCH"]


def _xz_cache_matches_required(src_dir: Path) -> bool:
    if not (src_dir / "CMakeLists.txt").is_file():
        return False
    try:
        describe = subprocess.run(
            ["git", "-C", str(src_dir), "describe", "--tags", "--exact-match"],
            capture_output=True,
            text=True,
            check=False,
        )
        if describe.returncode == 0 and describe.stdout.strip() == ZLAF_REQUIRED_XZ_TAG:
            return True
    except OSError:
        pass
    ver = _read_lzma_version_h(src_dir)
    if ver is None:
        return False
    major, minor, patch = ver
    # Required tag v5.8.5 → (5, 8, 5)
    return (major, minor, patch) == (5, 8, 5)


def _purge_xz_fetchcontent(build_dir: Path) -> None:
    """Remove FetchContent xz trees and related CMakeCache FETCHCONTENT_*_XZ entries."""
    deps = build_dir / "_deps"
    for name in (
        "xz_liblzma-src",
        "xz_liblzma-build",
        "xz_liblzma-subbuild",
        "xz-src",
        "xz-build",
        "xz-subbuild",
    ):
        path = deps / name
        if path.exists():
            shutil.rmtree(path, ignore_errors=True)
    cache = build_dir / "CMakeCache.txt"
    if cache.is_file():
        # Drop only complete CACHE entries that mention xz FetchContent; never emit partial lines.
        import re

        text = cache.read_text(encoding="utf-8", errors="replace")
        cleaned = re.sub(
            r"(?im)^[^\n]*FETCHCONTENT[^\n]*XZ[^\n]*\n?",
            "",
            text,
        )
        if cleaned != text:
            cache.write_text(cleaned, encoding="utf-8")


def ensure_xz_fetchcontent(build_dir: Path, refresh: bool) -> None:
    """Purge stale xz FetchContent trees when tag/version != v5.8.5 or --refresh-deps."""
    if refresh:
        print(f"[build.py] --refresh-deps: purging xz FetchContent under {build_dir / '_deps'}")
        _purge_xz_fetchcontent(build_dir)
        return
    for src in _xz_src_candidates(build_dir):
        if not src.is_dir():
            continue
        if _xz_cache_matches_required(src):
            continue
        print(
            f"[build.py] stale xz cache at {src} (need {ZLAF_REQUIRED_XZ_TAG}); "
            "purging xz FetchContent trees"
        )
        _purge_xz_fetchcontent(build_dir)
        return


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    source_dir = Path(__file__).resolve().parent.parent
    parser.add_argument("--build-dir", type=Path, default=source_dir / "build")
    parser.add_argument(
        "--ui",
        choices=("auto", "slint", "upp", "qt", "win32"),
        default="auto",
        help="Select desktop Studio GUI toolkit (-DZLAF_STUDIO_UI). Default 'auto' prefers Slint when available, else Ultimate++ (vendored) / Qt 6.",
    )
    parser.add_argument("--test", action="store_true", help="Run CTest verification suite after building.")
    parser.add_argument(
        "--refresh-deps",
        action="store_true",
        help="Force purge FetchContent xz trees before configure (rebuild liblzma from GIT_TAG).",
    )
    args = parser.parse_args()

    env = os.environ.copy()
    qt_prefix: Path | None = None
    if sys.platform == "win32":
        drive_anchor = Path(source_dir.anchor)
        _configure_windows_msvc_env(env, drive_anchor)
        qt_prefix = _discover_windows_qt6_prefix(drive_anchor)
        if qt_prefix is not None:
            env["PATH"] = f"{qt_prefix / 'bin'};{env.get('PATH', '')}"
    elif sys.platform.startswith("linux") and not env.get("CXX"):
        for ver in ("15", "14"):
            gxx = shutil.which(f"g++-{ver}", path=env.get("PATH"))
            gcc = shutil.which(f"gcc-{ver}", path=env.get("PATH"))
            if gxx and gcc:
                env["CC"] = gcc
                env["CXX"] = gxx
                break

    cmake = _find_tool("cmake", env)
    if not cmake:
        raise SystemExit("CMake >= 3.22 and a C11/C++23 compiler are required to build native lib7zlaf.")

    ninja = _find_tool("ninja", env)
    build_dir = args.build_dir.resolve()
    hwinfo_prebuilt = ensure_hwinfo(source_dir, build_dir, env)
    ensure_xz_fetchcontent(build_dir, refresh=args.refresh_deps)

    cfg_cmd = [
        cmake,
        "-S",
        str(source_dir),
        "-B",
        str(build_dir),
        "-DCMAKE_BUILD_TYPE=Release",
        f"-DZLAF_STUDIO_UI={args.ui}",
    ]
    cached_xz = None
    for cand in _xz_src_candidates(build_dir):
        if (cand / "CMakeLists.txt").is_file() and _xz_cache_matches_required(cand):
            cached_xz = cand
            break
    subbuild = build_dir / "_deps" / "xz_liblzma-subbuild"
    if cached_xz is not None and not subbuild.is_dir():
        cfg_cmd.append(f"-DFETCHCONTENT_SOURCE_DIR_XZ_LIBLZMA={cached_xz.as_posix()}")
    if qt_prefix is not None:
        cfg_cmd.append(f"-DCMAKE_PREFIX_PATH={qt_prefix.as_posix()}")
    elif env.get("CMAKE_PREFIX_PATH"):
        cfg_cmd.append(f"-DCMAKE_PREFIX_PATH={env['CMAKE_PREFIX_PATH']}")
    extra_cmake = env.get("ZLAF_CMAKE_ARGS", "").strip()
    if extra_cmake:
        cfg_cmd.extend(extra_cmake.split())
    if ninja:
        cfg_cmd.extend(["-G", "Ninja"])

    subprocess.run(cfg_cmd, env=env, check=True)
    subprocess.run([cmake, "--build", str(build_dir), "--config", "Release", "--parallel", "8"], env=env, check=True)

    effective_ui = args.ui
    if effective_ui == "auto":
        slint_main = source_dir / "apps" / "studio" / "slint" / "zlaf_slint_main.cpp"
        # Mirror CMake auto: Slint when rustc+cargo or an installed package is likely available.
        has_rust = bool(shutil.which("rustc", path=env.get("PATH")) and shutil.which("cargo", path=env.get("PATH")))
        if slint_main.is_file() and has_rust:
            effective_ui = "slint"
        elif (source_dir / "apps" / "studio" / "upp" / "zlaf_upp_main.cpp").is_file():
            effective_ui = "upp"
        else:
            effective_ui = "qt"

    if sys.platform == "win32" and effective_ui == "qt" and qt_prefix is not None:
        studio_exe = build_dir / "7ZLAF-Studio.exe"
        windeployqt = qt_prefix / "bin" / "windeployqt.exe"
        if studio_exe.is_file() and windeployqt.is_file():
            subprocess.run(
                [
                    str(windeployqt),
                    "--release",
                    "--no-translations",
                    "--no-opengl-sw",
                    "--no-system-d3d-compiler",
                    "--no-system-dxc-compiler",
                    str(studio_exe),
                ],
                env=env,
                check=True,
            )
            for unwanted_dll in ("dxcompiler.dll", "dxil.dll"):
                unwanted_path = build_dir / unwanted_dll
                if unwanted_path.is_file():
                    unwanted_path.unlink()
            offscreen_dll = qt_prefix / "plugins" / "platforms" / "qoffscreen.dll"
            platforms_dst = build_dir / "platforms"
            if offscreen_dll.is_file() and platforms_dst.is_dir():
                shutil.copy2(offscreen_dll, platforms_dst / "qoffscreen.dll")
                core_ver = _windows_pe_file_version(build_dir / "Qt6Core.dll")
                off_ver = _windows_pe_file_version(platforms_dst / "qoffscreen.dll")
                if core_ver and off_ver and core_ver != off_ver:
                    (platforms_dst / "qoffscreen.dll").unlink(missing_ok=True)
                    print(
                        f"[build.py] removed mismatched platforms/qoffscreen.dll ({off_ver}) "
                        f"after deploy (Qt6Core.dll is {core_ver})"
                    )
            _verify_windows_qt_deploy(build_dir)
    elif sys.platform == "win32" and effective_ui != "qt":
        # Purge any stale Qt DLLs or plugin folders from previous Qt builds in the same build directory.
        for qt_dll in build_dir.glob("Qt6*.dll"):
            qt_dll.unlink(missing_ok=True)
        for stale_file in ("d3dcompiler_47.dll", "opengl32sw.dll", "vc_redist.x64.exe", "qt.conf"):
            (build_dir / stale_file).unlink(missing_ok=True)
        for qt_plug_dir in (
            "generic",
            "iconengines",
            "imageformats",
            "networkinformation",
            "platforms",
            "styles",
            "tls",
            "translations",
        ):
            plug_path = build_dir / qt_plug_dir
            if plug_path.is_dir():
                shutil.rmtree(plug_path, ignore_errors=True)

    # Stage third-party license notices alongside build outputs (and Qt SPDX SBOMs only for Qt UI builds)
    lic_dst = build_dir / "licenses"
    if lic_dst.is_dir() and effective_ui != "qt":
        for stale_qt_lic in ("LGPL-3.0.txt", "GPL-3.0.txt", "Qt6-LGPL-NOTICE.txt"):
            (lic_dst / stale_qt_lic).unlink(missing_ok=True)
        for stale_spdx in lic_dst.glob("qt*.spdx"):
            stale_spdx.unlink(missing_ok=True)
    lic_dst.mkdir(parents=True, exist_ok=True)
    license_src = source_dir / "LICENSE"
    if license_src.is_file():
        shutil.copy2(license_src, lic_dst / "LICENSE.txt")
    notice_src = source_dir / "NOTICE"
    if notice_src.is_file():
        shutil.copy2(notice_src, lic_dst / "NOTICE.txt")
    qt_only_lics = {"LGPL-3.0.txt", "GPL-3.0.txt", "Qt6-LGPL-NOTICE.txt"}
    tp_lic_dir = source_dir / "third_party" / "licenses"
    if tp_lic_dir.is_dir():
        for lf in tp_lic_dir.iterdir():
            if not lf.is_file():
                continue
            if effective_ui != "qt" and lf.name in qt_only_lics:
                continue
            if effective_ui == "qt" and lf.name == "UltimatePP-BSD-2-Clause.txt":
                continue
            if effective_ui == "slint" and lf.name == "UltimatePP-BSD-2-Clause.txt":
                continue
            if effective_ui != "slint" and lf.name == "Slint-Royalty-Free-2.0.txt":
                continue
            shutil.copy2(lf, lic_dst / lf.name)
    hw_lic_dir = hwinfo_prebuilt / "licenses"
    if hw_lic_dir.is_dir():
        for lf in hw_lic_dir.iterdir():
            if lf.is_file():
                shutil.copy2(lf, lic_dst / lf.name)
    for fallback_lic in (
        source_dir / "third_party" / "licenses" / "lfreist-hwinfo-MIT.txt",
        source_dir / "third_party" / "hwinfo" / "PCI-IDS-LICENSE.txt",
    ):
        if fallback_lic.is_file() and not (lic_dst / fallback_lic.name).is_file():
            shutil.copy2(fallback_lic, lic_dst / fallback_lic.name)
    if effective_ui == "qt" and qt_prefix is not None and (qt_prefix / "sbom").is_dir():
        for prefix_mod in ("qtbase-", "qtimageformats-", "qtsvg-", "qttranslations-"):
            for spdx in (qt_prefix / "sbom").glob(f"{prefix_mod}*.spdx"):
                if spdx.is_file() and not spdx.name.endswith(".source.spdx"):
                    shutil.copy2(spdx, lic_dst / spdx.name)

    if args.test:
        ctest = _find_tool("ctest", env) or str(Path(cmake).with_name("ctest.exe" if sys.platform == "win32" else "ctest"))
        subprocess.run([ctest, "--test-dir", str(build_dir), "-C", "Release", "--output-on-failure"], env=env, check=True)


if __name__ == "__main__":
    main()
