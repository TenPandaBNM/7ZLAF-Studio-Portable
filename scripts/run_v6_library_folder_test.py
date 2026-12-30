#!/usr/bin/env python3
"""Run 7ZLAF Studio's user-chosen folder library structure test in a temp sandbox.

Creates a unique sandbox directory under %TEMP%, invokes
``7ZLAF-Studio.exe --test-library-folder <temp_dir>``, writes the resulting
Markdown report (plus cleanup status footer) to stdout and optional --report-out,
always deletes the temp sandbox inside ``finally:``, and asserts it is gone.
"""

from __future__ import annotations

import argparse
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

REPO_ROOT = Path(__file__).resolve().parent.parent
DEFAULT_BIN = REPO_ROOT / "build-slint" / "7ZLAF-Studio.exe"
DEFAULT_TIMEOUT_SEC = 120.0


def parse_args(argv: list[str] | None = None) -> argparse.Namespace:
    parser = argparse.ArgumentParser(
        description="Run 7ZLAF Studio --test-library-folder in an auto-cleaned temp sandbox.",
    )
    parser.add_argument(
        "--bin",
        type=Path,
        default=DEFAULT_BIN,
        help=f"Path to 7ZLAF-Studio executable (default: {DEFAULT_BIN}).",
    )
    parser.add_argument(
        "--report-out",
        type=Path,
        default=None,
        help="Optional path to write the Markdown report.",
    )
    parser.add_argument(
        "--timeout",
        type=float,
        default=DEFAULT_TIMEOUT_SEC,
        help=f"Subprocess timeout in seconds (default: {DEFAULT_TIMEOUT_SEC:.0f}).",
    )
    return parser.parse_args(argv)


def main(argv: list[str] | None = None) -> int:
    args = parse_args(argv)
    if not args.bin.is_file():
        print(f"ERROR: Executable not found: {args.bin}", file=sys.stderr)
        return 1

    temp_root = Path(tempfile.gettempdir())
    temp_dir = temp_root / f"zlaf_v6_library_folder_test_{os.getpid()}"
    if temp_dir.exists():
        shutil.rmtree(temp_dir, ignore_errors=False)
    temp_dir.mkdir(parents=True, exist_ok=False)

    returncode = 1
    stdout_text = ""
    stderr_text = ""
    cleanup_ok = False
    cleanup_err = ""

    try:
        proc = subprocess.run(
            [str(args.bin), "--test-library-folder", str(temp_dir)],
            cwd=str(REPO_ROOT),
            capture_output=True,
            text=True,
            timeout=args.timeout,
        )
        returncode = proc.returncode
        stdout_text = proc.stdout or ""
        stderr_text = proc.stderr or ""
    except subprocess.TimeoutExpired as exc:
        returncode = 124
        stdout_text = (exc.stdout or "") if isinstance(exc.stdout, str) else ""
        stderr_text = f"Timed out after {args.timeout:.0f}s"
    finally:
        try:
            if temp_dir.exists():
                shutil.rmtree(temp_dir, ignore_errors=False)
            cleanup_ok = not temp_dir.exists()
        except OSError as exc:
            cleanup_ok = False
            cleanup_err = str(exc)

    parts: list[str] = []
    if stdout_text.strip():
        parts.append(stdout_text.rstrip())
    if stderr_text.strip():
        parts.append("\n### stderr\n\n```\n" + stderr_text.rstrip() + "\n```")
    parts.append(f"\nTEMP_FOLDER_CLEANED={cleanup_ok}")
    if cleanup_err:
        parts.append(f"TEMP_FOLDER_CLEANUP_ERROR={cleanup_err}")
    report_text = "\n".join(parts) + "\n"

    sys.stdout.write(report_text)
    if args.report_out is not None:
        args.report_out.parent.mkdir(parents=True, exist_ok=True)
        args.report_out.write_text(report_text, encoding="utf-8")

    assert not temp_dir.exists(), f"Temp sandbox was not cleaned up: {temp_dir}"
    return returncode


if __name__ == "__main__":
    raise SystemExit(main())
