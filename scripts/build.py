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


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    source_dir = Path(__file__).resolve().parent.parent
    parser.add_argument("--build-dir", type=Path, default=source_dir / "build")
    parser.add_argument("--test", action="store_true", help="Run CTest verification suite after building.")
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

    cfg_cmd = [cmake, "-S", str(source_dir), "-B", str(build_dir), "-DCMAKE_BUILD_TYPE=Release"]
    cached_xz = build_dir / "_deps" / "xz_liblzma-src"
    if (cached_xz / "CMakeLists.txt").is_file() and not (build_dir / "_deps" / "xz_liblzma-subbuild").is_dir():
        cfg_cmd.append(f"-DFETCHCONTENT_SOURCE_DIR_XZ_LIBLZMA={cached_xz.as_posix()}")
    if qt_prefix is not None:
        cfg_cmd.append(f"-DCMAKE_PREFIX_PATH={qt_prefix.as_posix()}")
    elif env.get("CMAKE_PREFIX_PATH"):
        cfg_cmd.append(f"-DCMAKE_PREFIX_PATH={env['CMAKE_PREFIX_PATH']}")
    if env.get("ZLAF_REQUIRE_QT_612", "").strip() in ("1", "ON", "on", "true", "TRUE"):
        cfg_cmd.append("-DZLAF_REQUIRE_QT_612=ON")
    if ninja:
        cfg_cmd.extend(["-G", "Ninja"])

    subprocess.run(cfg_cmd, env=env, check=True)
    subprocess.run([cmake, "--build", str(build_dir), "--config", "Release", "--parallel", "8"], env=env, check=True)

    if sys.platform == "win32" and qt_prefix is not None:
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

    # Stage third-party license notices alongside build outputs (and Qt SPDX SBOMs when Qt SDK is present)
    lic_dst = build_dir / "licenses"
    lic_dst.mkdir(parents=True, exist_ok=True)
    license_src = source_dir / "LICENSE"
    if license_src.is_file():
        shutil.copy2(license_src, lic_dst / "LICENSE.txt")
    notice_src = source_dir / "NOTICE"
    if notice_src.is_file():
        shutil.copy2(notice_src, lic_dst / "NOTICE.txt")
    tp_lic_dir = source_dir / "third_party" / "licenses"
    if tp_lic_dir.is_dir():
        for lf in tp_lic_dir.iterdir():
            if lf.is_file():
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
    if qt_prefix is not None and (qt_prefix / "sbom").is_dir():
        for prefix_mod in ("qtbase-", "qtimageformats-", "qtsvg-", "qttranslations-"):
            for spdx in (qt_prefix / "sbom").glob(f"{prefix_mod}*.spdx"):
                if spdx.is_file() and not spdx.name.endswith(".source.spdx"):
                    shutil.copy2(spdx, lic_dst / spdx.name)

    if args.test:
        ctest = _find_tool("ctest", env) or str(Path(cmake).with_name("ctest.exe" if sys.platform == "win32" else "ctest"))
        subprocess.run([ctest, "--test-dir", str(build_dir), "-C", "Release", "--output-on-failure"], env=env, check=True)


if __name__ == "__main__":
    main()
