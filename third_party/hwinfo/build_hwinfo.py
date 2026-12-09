"""Build the pinned MIT-licensed lfreist/hwinfo helper for the current OS."""

import argparse
import os
from pathlib import Path
import shutil
import subprocess
import sys


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--build-dir", type=Path, required=True)
    parser.add_argument("--output-dir", type=Path, required=True)
    args = parser.parse_args()
    cmake = shutil.which("cmake")
    if cmake is None and sys.platform == "win32":
        base = Path(os.environ.get("ProgramFiles(x86)", r"C:\Program Files (x86)"))
        vswhere = base / "Microsoft Visual Studio" / "Installer" / "vswhere.exe"
        if vswhere.is_file():
            install = subprocess.check_output([str(vswhere), "-latest", "-products", "*", "-property", "installationPath"], text=True).strip()
            candidate = Path(install) / "Common7" / "IDE" / "CommonExtensions" / "Microsoft" / "CMake" / "CMake" / "bin" / "cmake.exe"
            if candidate.is_file():
                cmake = str(candidate)
    if cmake is None:
        raise SystemExit("CMake >= 3.22 and a C++23 compiler are required to build the bundled hwinfo helper.")
    source = Path(__file__).resolve().parent
    build_dir = args.build_dir.resolve()
    env = os.environ.copy()
    if sys.platform.startswith("linux") and not env.get("CXX"):
        for ver in ("15", "14"):
            gxx = shutil.which(f"g++-{ver}", path=env.get("PATH"))
            gcc = shutil.which(f"gcc-{ver}", path=env.get("PATH"))
            if gxx and gcc:
                env["CC"] = gcc
                env["CXX"] = gxx
                break
    cache_file = build_dir / "CMakeCache.txt"
    if cache_file.is_file():
        for line in cache_file.read_text(encoding="utf-8", errors="ignore").splitlines():
            if line.startswith("CMAKE_HOME_DIRECTORY:INTERNAL=") and Path(line.split("=", 1)[1]).resolve() != source:
                shutil.rmtree(build_dir)
                break
    subprocess.run(
        [
            cmake,
            "-S",
            str(source),
            "-B",
            str(build_dir),
            "-DCMAKE_BUILD_TYPE=Release",
            "-DCMAKE_INSTALL_LIBDIR=lib",
        ],
        env=env,
        check=True,
    )
    subprocess.run([cmake, "--build", str(build_dir), "--config", "Release", "--parallel", "4"], env=env, check=True)
    subprocess.run([cmake, "--install", str(build_dir), "--config", "Release", "--prefix", str(args.output_dir.resolve())], env=env, check=True)
    name = "zlaf-hwinfo.exe" if sys.platform == "win32" else "zlaf-hwinfo"
    if not (args.output_dir / name).is_file():
        raise SystemExit("Hardware helper build did not produce its required executable.")


if __name__ == "__main__":
    main()
