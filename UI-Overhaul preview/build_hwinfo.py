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
    source = Path(__file__).with_name("native-hwinfo")
    subprocess.run([cmake, "-S", str(source), "-B", str(args.build_dir.resolve()), "-DCMAKE_BUILD_TYPE=Release"], check=True)
    subprocess.run([cmake, "--build", str(args.build_dir.resolve()), "--config", "Release", "--parallel", "4"], check=True)
    subprocess.run([cmake, "--install", str(args.build_dir.resolve()), "--config", "Release", "--prefix", str(args.output_dir.resolve())], check=True)
    name = "zlaf-hwinfo.exe" if sys.platform == "win32" else "zlaf-hwinfo"
    if not (args.output_dir / name).is_file():
        raise SystemExit("Hardware helper build did not produce its required executable.")


if __name__ == "__main__":
    main()
