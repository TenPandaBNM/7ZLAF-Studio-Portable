"""Resolve the native ``7zlaf-cli`` binary used by the playback harness."""

from __future__ import annotations

import os
from pathlib import Path
import shutil
import sys


ROOT = Path(__file__).resolve().parents[2]


def build_dir() -> Path:
    override = os.environ.get("ZLAF_BUILD_DIR", "").strip()
    if override:
        return Path(override)
    return ROOT / "build"


def find_7zlaf_cli() -> Path | None:
    env = os.environ.get("Z7_CLI", "").strip()
    if env:
        cand = Path(env)
        return cand if cand.is_file() else None

    name = "7zlaf-cli.exe" if sys.platform == "win32" else "7zlaf-cli"
    base = build_dir()
    candidates = [
        base / name,
        base / "Release" / name,
        base / "Debug" / name,
        base / "bin" / name,
    ]
    which = shutil.which("7zlaf-cli") or shutil.which(name)
    if which:
        candidates.insert(0, Path(which))
    for cand in candidates:
        if cand.is_file():
            return cand
    return None


def require_7zlaf_cli() -> Path:
    found = find_7zlaf_cli()
    if found is None:
        raise FileNotFoundError(
            "Native 7zlaf-cli not found. Build with `python scripts/build.py` "
            "or set Z7_CLI / ZLAF_BUILD_DIR."
        )
    return found
