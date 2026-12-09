"""Decode and render user-supplied .7ZLAF files without writing to them.

Example: python tests/playback_real_files.py --source windows --rip-log PATH_TO_LOG PATH_TO_ALBUM
NumPy and sounddevice are required. No physical audio output or GUI is opened.
"""

import argparse
import importlib.util
import os
import re
import sys
import time
import zlib
from pathlib import Path


ROOT = Path(sys._MEIPASS) if getattr(sys, "frozen", False) else Path(__file__).resolve().parents[1]
SOURCES = {
    "windows": ROOT / "windows" / "src" / "7zlaf_player.py",
    "linux": ROOT / "linux" / "7ZLAF_Studio_Portable" / "7zlaf_player.py",
}


def load_player(source):
    source_path = SOURCES[source]
    if str(source_path.parent) not in sys.path:
        sys.path.insert(0, str(source_path.parent))
    if not getattr(sys, "frozen", False) and sys.platform.startswith("linux"):
        source_dir = os.path.dirname(os.path.abspath(source_path))
        vendor = os.path.join(source_dir, "vendor")
        if not os.path.isdir(vendor) and os.path.basename(source_dir) == "7ZLAF_Studio_Portable":
            relocated = os.path.normpath(os.path.join(source_dir, os.pardir, os.pardir, "dependencies", "linux-portable", "vendor"))
            if os.path.isdir(relocated):
                vendor = relocated
        numpy_core = Path(vendor) / "numpy" / "_core"
        cache_tag = getattr(sys.implementation, "cache_tag", "")
        if numpy_core.is_dir() and cache_tag and not any(numpy_core.glob(f"*{cache_tag}*.so")):
            if vendor not in sys.path:
                sys.path.append(vendor)
    spec = importlib.util.spec_from_file_location("7zlaf_player", source_path)
    if spec is None or spec.loader is None:
        raise RuntimeError(f"Cannot load player: {source_path}")
    player = importlib.util.module_from_spec(spec)
    sys.modules[spec.name] = player
    try:
        spec.loader.exec_module(player)
    except Exception:
        sys.modules.pop(spec.name, None)
        raise
    return player


def read_rip_crcs(path):
    result = {}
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


def test_file(player, path, crcs):
    started = time.monotonic()
    meta, pcm = player.decode_any_audio(str(path))
    ch, sw, frames = (int(meta[key]) for key in ("channels", "sample_width", "num_frames"))
    if ch <= 0 or sw not in (1, 2, 3, 4) or frames <= 0 or int(meta["sample_rate"]) <= 0:
        raise ValueError("Invalid decoded audio parameters")
    if len(pcm) != frames * ch * sw:
        raise ValueError(f"PCM length mismatch: {len(pcm)} bytes for {frames} frames")
    crc = f"{zlib.crc32(pcm) & 0xFFFFFFFF:08X}"
    if crcs is not None:
        match = re.match(r"^(\d+)(?:\s|[-_.])", path.name)
        if not match or int(match.group(1)) not in crcs:
            raise ValueError(f"No matching rip-log CRC for {path.name}")
        expected = crcs[int(match.group(1))]
        if crc != expected:
            raise ValueError(f"PCM CRC32 mismatch: got {crc}, expected {expected}")

    class ManualEngine(player.AudioEngine):
        def _writer_loop(self):
            pass

    engine = ManualEngine()
    try:
        engine.load(meta, pcm)
        engine.stream_ch = ch
        engine.stream_dtype = {1: "int16", 2: "int16", 3: "int24", 4: "int32"}[sw]
        block = min(2048, frames)
        for start in sorted({0, max(0, frames // 2 - block // 2), frames - block}):
            engine.seek(start / int(meta["sample_rate"]))
            if engine.position != start:
                raise AssertionError(f"Seek landed at {engine.position}, expected {start}")
            engine.playing = True
            rendered = engine._render_raw_bitperfect_block(block)
            expected_pcm = pcm[start * ch * sw:(start + block) * ch * sw]
            if sw == 1:
                expected_pcm = b"".join(((sample - 128) << 8).to_bytes(2, "little", signed=True)
                                        for sample in expected_pcm)
            if rendered != expected_pcm:
                raise AssertionError(f"Raw rendering differs from decoded PCM at frame {start}")
        engine.stop()
        if engine.position != 0 or engine.playing:
            raise AssertionError("Stop did not reset playback")
    finally:
        engine.close_stream()
    return meta, crc, time.monotonic() - started


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("path", type=Path, help="A .7ZLAF file or a directory of .7ZLAF files")
    parser.add_argument("--source", choices=SOURCES, default="windows" if sys.platform == "win32" else "linux")
    parser.add_argument("--rip-log", type=Path, help="Optional rip log containing expected per-track PCM CRC32 values")
    args = parser.parse_args()
    if args.path.is_file():
        files = [args.path] if args.path.suffix.lower() == ".7zlaf" else []
    elif args.path.is_dir():
        files = sorted(path for path in args.path.iterdir() if path.is_file() and path.suffix.lower() == ".7zlaf")
    else:
        parser.error(f"Input does not exist: {args.path}")
    if not files:
        parser.error(f"No .7ZLAF files found: {args.path}")
    try:
        crcs = read_rip_crcs(args.rip_log) if args.rip_log else None
        player = load_player(args.source)
    except (OSError, ImportError, ValueError, RuntimeError) as exc:
        print(f"Setup failed: {exc}", file=sys.stderr)
        return 2
    failures = 0
    for path in files:
        try:
            meta, crc, elapsed = test_file(player, path, crcs)
            verification = "matches rip log" if crcs is not None else "unverified"
            print(f"PASS {path.name}: v{meta['version']}, {meta['num_frames']} frames, "
                  f"PCM CRC32={crc} ({verification}), {elapsed:.1f}s", flush=True)
        except Exception as exc:
            failures += 1
            print(f"FAIL {path.name}: {type(exc).__name__}: {exc}", file=sys.stderr, flush=True)
    print(f"{len(files) - failures}/{len(files)} passed ({args.source} source)")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
