"""Decode and null-sink playback-check user-supplied .7ZLAF files via native 7zlaf-cli.

Example:
  python tests/playback_harness/playback_real_files.py --sink null PATH_TO_ALBUM
"""

from __future__ import annotations

import argparse
import json
from pathlib import Path
import re
import subprocess
import sys
import tempfile
import zlib

HARNESS_DIR = Path(__file__).resolve().parent
if str(HARNESS_DIR) not in sys.path:
    sys.path.insert(0, str(HARNESS_DIR))

import native_paths


def read_rip_crcs(path: Path) -> dict[int, str]:
    result: dict[int, str] = {}
    for line in path.read_text(encoding="utf-8-sig").splitlines():
        match = re.match(r"^Track\s+(\d+)\b.*?\bCRC32=([0-9A-Fa-f]{8})\b", line)
        if match:
            number, crc = int(match.group(1)), match.group(2).upper()
            if number in result:
                raise ValueError(f"Duplicate track {number} in rip log")
            result[number] = crc
    if not result:
        raise ValueError("No track CRC32 values found in rip log")
    return result


def test_file(cli: Path, path: Path, crcs: dict[int, str] | None, sink: str) -> dict:
    with tempfile.TemporaryDirectory() as tmp:
        out = Path(tmp) / "metrics.json"
        proc = subprocess.run(
            [str(cli), "--headless-playback-test", str(path), "--sink", sink, "--json-out", str(out)],
            capture_output=True,
            text=True,
            encoding="utf-8",
            errors="replace",
        )
        if proc.returncode != 0 or not out.is_file():
            raise RuntimeError(f"headless-playback-test failed (rc={proc.returncode}): {proc.stderr.strip()}")
        metrics = json.loads(out.read_text(encoding="utf-8"))

    if metrics.get("status") != "ok":
        raise RuntimeError(f"Playback status={metrics.get('status')!r}")
    if metrics.get("underruns", 0) != 0:
        raise RuntimeError(f"Underruns reported: {metrics['underruns']}")
    if not metrics.get("seek_ok", False):
        raise RuntimeError("Seek smoke check failed")

    # Optional rip-log CRC: re-decode via CLI decode → temp wav is heavy; use pcm_sha256 presence only
    # and compare CRC when the caller also supplies a sibling .pcm (not required for CI).
    if crcs is not None:
        match = re.match(r"^(\d+)(?:\s|[-_.])", path.name)
        if not match or int(match.group(1)) not in crcs:
            raise ValueError(f"No matching rip-log CRC for {path.name}")
        # Decode to PCM for CRC via temporary WAV
        with tempfile.TemporaryDirectory() as tmp:
            wav = Path(tmp) / "out.wav"
            dec = subprocess.run(
                [str(cli), "decode", str(path), str(wav)],
                capture_output=True,
                text=True,
                encoding="utf-8",
                errors="replace",
            )
            if dec.returncode != 0:
                raise RuntimeError(f"decode failed: {dec.stderr.strip()}")
            import wave

            with wave.open(str(wav), "rb") as wf:
                pcm = wf.readframes(wf.getnframes())
            crc = f"{zlib.crc32(pcm) & 0xFFFFFFFF:08X}"
            expected = crcs[int(match.group(1))]
            if crc != expected:
                raise ValueError(f"PCM CRC32 mismatch: got {crc}, expected {expected}")
            metrics["pcm_crc32"] = crc
    return metrics


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("path", type=Path, help="A .7ZLAF file or a directory of .7ZLAF files")
    parser.add_argument("--sink", choices=("null", "default"), default="null")
    parser.add_argument("--rip-log", type=Path, help="Optional rip log containing expected per-track PCM CRC32 values")
    parser.add_argument(
        "--source",
        choices=("native", "windows", "linux"),
        default="native",
        help="Retained for CLI compatibility; only 'native' is supported (legacy players removed from harness).",
    )
    args = parser.parse_args()
    if args.source != "native":
        print("WARNING: --source legacy values are ignored; using native 7zlaf-cli.", file=sys.stderr)

    if args.path.is_file():
        files = [args.path] if args.path.suffix.lower() == ".7zlaf" else []
    elif args.path.is_dir():
        files = sorted(p for p in args.path.iterdir() if p.is_file() and p.suffix.lower() == ".7zlaf")
    else:
        parser.error(f"Input does not exist: {args.path}")
    if not files:
        parser.error(f"No .7ZLAF files found: {args.path}")

    try:
        crcs = read_rip_crcs(args.rip_log) if args.rip_log else None
        cli = native_paths.require_7zlaf_cli()
    except (OSError, ValueError, FileNotFoundError) as exc:
        print(f"Setup failed: {exc}", file=sys.stderr)
        return 2

    failures = 0
    for path in files:
        try:
            metrics = test_file(cli, path, crcs, args.sink)
            verification = "matches rip log" if crcs is not None else "unverified"
            print(
                f"PASS {path.name}: {metrics['decoded_frames']} frames, "
                f"peak={metrics['peak']:.4f}, underruns={metrics['underruns']} ({verification})",
                flush=True,
            )
        except Exception as exc:
            failures += 1
            print(f"FAIL {path.name}: {type(exc).__name__}: {exc}", file=sys.stderr, flush=True)
    print(f"{len(files) - failures}/{len(files)} passed (native sink={args.sink})")
    return 1 if failures else 0


if __name__ == "__main__":
    raise SystemExit(main())
