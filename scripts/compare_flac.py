#!/usr/bin/env python3
"""Compare .7ZLAF (via 7zlaf-cli) with FLAC (via ffmpeg) on the same WAV files.

Measures, per file:
  * size of FLAC level 5, FLAC level 8 and .7ZLAF (V6 backend of your choice)
  * bit-exact round trip for BOTH codecs (PCM hash of the decoded output vs the source)
  * end-to-end process wall-clock for encode and decode-to-WAV (both tools measured the same way)
  * in-process .7ZLAF encode/decode time reported by `7zlaf-cli verify` (no process start-up or file I/O)

Usage:
    python scripts/compare_flac.py build/stress_corpus --out docs/benchmarks
"""

from __future__ import annotations

import argparse
import hashlib
import json
import os
from pathlib import Path
import platform
import shutil
import statistics
import subprocess
import sys
import tempfile
import time
import wave


def find_tool(explicit: str | None, names: list[str], extra_dirs: list[str]) -> str:
    if explicit:
        return explicit
    for n in names:
        found = shutil.which(n)
        if found:
            return found
    for d in extra_dirs:
        for n in names:
            cand = Path(d) / n
            if cand.is_file():
                return str(cand)
    raise SystemExit(f"Could not find any of {names}; pass the path explicitly.")


def timed(cmd: list[str]) -> float:
    t0 = time.perf_counter()
    subprocess.run(cmd, check=True, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    return time.perf_counter() - t0


def median_time(cmd: list[str], runs: int) -> float:
    return statistics.median(timed(cmd) for _ in range(runs))


def wav_pcm_sha(path: Path) -> str:
    with wave.open(str(path), "rb") as wf:
        return hashlib.sha256(wf.readframes(wf.getnframes())).hexdigest()


def run_text(cmd: list[str]) -> str:
    return subprocess.run(cmd, check=True, capture_output=True, text=True).stdout


def tamper_text(z: dict) -> str:
    if not z["tamper_trials"]:
        return "n/a (stream too small)"
    return f"{z['tamper_detected']}/{z['tamper_trials']} detected"


def fmt_pct(x: float) -> str:
    return f"{x * 100:.1f}%"


def main() -> None:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("corpus", type=Path, help="Directory of .wav files")
    ap.add_argument("--out", type=Path, default=Path("docs/benchmarks"))
    ap.add_argument("--cli", help="Path to 7zlaf-cli")
    ap.add_argument("--ffmpeg", help="Path to ffmpeg")
    ap.add_argument("--backend", default="v6_standard")
    ap.add_argument("--runs", type=int, default=3, help="Timing repetitions (median is reported)")
    ap.add_argument("--title", default="Synthetic stress corpus")
    args = ap.parse_args()

    exe = ".exe" if os.name == "nt" else ""
    repo = Path(__file__).resolve().parent.parent
    cli = find_tool(args.cli, [f"7zlaf-cli{exe}"], [str(repo / "build")])
    ffmpeg = find_tool(args.ffmpeg, [f"ffmpeg{exe}"], [r"F:\ffmpeg\bin", r"C:\ffmpeg\bin"])

    wavs = sorted(args.corpus.glob("*.wav"))
    if not wavs:
        raise SystemExit(f"No .wav files in {args.corpus}")

    cli_ver = run_text([cli, "version"]).splitlines()[0]
    ff_ver = run_text([ffmpeg, "-version"]).splitlines()[0]
    rows = []
    with tempfile.TemporaryDirectory(prefix="zlaf_cmp_") as tmp_s:
        tmp = Path(tmp_s)
        for wav in wavs:
            print(f"== {wav.name}", flush=True)
            pcm_sha = wav_pcm_sha(wav)
            wav_bytes = wav.stat().st_size

            verify = json.loads(
                run_text([cli, "verify", str(wav), "--backend", args.backend, "--tamper", "--json"]).strip().splitlines()[-1]
            )

            z = tmp / "x.7zlaf"
            z_enc = median_time([cli, "encode", str(wav), str(z), "--backend", args.backend, "-f"], max(1, args.runs - 1))
            z_size = z.stat().st_size
            z_out = tmp / "z_out.wav"
            z_dec = median_time([cli, "decode", str(z), str(z_out)], args.runs)
            z_exact = wav_pcm_sha(z_out) == pcm_sha

            flac = {}
            for level in (5, 8):
                f = tmp / f"x_l{level}.flac"
                enc = median_time([ffmpeg, "-y", "-v", "error", "-i", str(wav), "-c:a", "flac", "-compression_level", str(level), str(f)], args.runs)
                f_out = tmp / f"f{level}_out.wav"
                dec = median_time([ffmpeg, "-y", "-v", "error", "-i", str(f), "-c:a", f"pcm_s{wav_bits(wav)}le", str(f_out)], args.runs)
                flac[level] = {
                    "size": f.stat().st_size,
                    "encode_sec": enc,
                    "decode_sec": dec,
                    "bit_exact": wav_pcm_sha(f_out) == pcm_sha,
                }

            duration = verify["duration_sec"]
            rows.append({
                "file": wav.name,
                "bits": wav_bits(wav),
                "duration_sec": duration,
                "wav_bytes": wav_bytes,
                "zlaf": {
                    "size": z_size,
                    "encode_sec": z_enc,
                    "decode_sec": z_dec,
                    "bit_exact": z_exact and verify["bit_exact"],
                    "lib_encode_sec": verify["encode_sec"],
                    "lib_decode_sec": verify["decode_sec"],
                    "tamper_detected": verify["tamper_detected"],
                    "tamper_trials": verify["tamper_trials"],
                },
                "flac5": flac[5],
                "flac8": flac[8],
            })

    args.out.mkdir(parents=True, exist_ok=True)
    (args.out / "flac_comparison.json").write_text(json.dumps({
        "generated": time.strftime("%Y-%m-%d"),
        "cli": cli_ver, "ffmpeg": ff_ver, "backend": args.backend,
        "machine": platform.platform(), "cpu": platform.processor(), "rows": rows,
    }, indent=2), encoding="utf-8")

    lines = []
    lines.append("# .7ZLAF vs FLAC comparison")
    lines.append("")
    lines.append(f"**Corpus:** {args.title}. **Generated:** {time.strftime('%Y-%m-%d')}. **Machine:** {platform.platform()} ({platform.processor()}).")
    lines.append(f"**Tools:** {cli_ver}; {ff_ver}. `.7ZLAF` backend `{args.backend}`.")
    lines.append("")
    lines.append("Reproduce: `python scripts/gen_stress_corpus.py --out build/stress_corpus` then "
                 "`python scripts/compare_flac.py build/stress_corpus --out docs/benchmarks`.")
    lines.append("")
    lines.append("## Size (percent of the uncompressed WAV; smaller is better)")
    lines.append("")
    lines.append("| File | Bits | FLAC -5 | FLAC -8 | .7ZLAF | .7ZLAF vs FLAC -8 |")
    lines.append("|---|---:|---:|---:|---:|---:|")
    tot = {"wav": 0, "f5": 0, "f8": 0, "z": 0}
    for r in rows:
        w = r["wav_bytes"]
        f5, f8, z = r["flac5"]["size"], r["flac8"]["size"], r["zlaf"]["size"]
        tot["wav"] += w; tot["f5"] += f5; tot["f8"] += f8; tot["z"] += z
        delta = (z - f8) / f8 * 100.0
        lines.append(f"| {r['file']} | {r['bits']} | {fmt_pct(f5 / w)} | {fmt_pct(f8 / w)} | {fmt_pct(z / w)} | {delta:+.1f}% |")
    delta_total = (tot["z"] - tot["f8"]) / tot["f8"] * 100.0
    lines.append(f"| **Total** | | **{fmt_pct(tot['f5'] / tot['wav'])}** | **{fmt_pct(tot['f8'] / tot['wav'])}** | **{fmt_pct(tot['z'] / tot['wav'])}** | **{delta_total:+.1f}%** |")
    lines.append("")
    lines.append("Negative `.7ZLAF vs FLAC -8` means `.7ZLAF` is smaller.")
    lines.append("")
    lines.append("## Speed (x real time; higher is faster)")
    lines.append("")
    lines.append("End-to-end = whole process including start-up and writing the output file, measured identically for `7zlaf-cli` and `ffmpeg`. "
                 "In-process = `7zlaf-cli verify` timing of the library call only.")
    lines.append("")
    lines.append("| File | Decode FLAC -8 | Decode .7ZLAF (end-to-end) | Decode .7ZLAF (in-process) | Encode FLAC -8 | Encode .7ZLAF (end-to-end) | Encode .7ZLAF (in-process) |")
    lines.append("|---|---:|---:|---:|---:|---:|---:|")
    for r in rows:
        d = r["duration_sec"]
        def x(sec: float) -> str:
            return f"{d / sec:.0f}x" if sec > 0 else "n/a"
        lines.append(
            f"| {r['file']} | {x(r['flac8']['decode_sec'])} | {x(r['zlaf']['decode_sec'])} | {x(r['zlaf']['lib_decode_sec'])} | "
            f"{x(r['flac8']['encode_sec'])} | {x(r['zlaf']['encode_sec'])} | {x(r['zlaf']['lib_encode_sec'])} |"
        )
    lines.append("")
    lines.append("## Bit-exact verification")
    lines.append("")
    lines.append("| File | FLAC -5 | FLAC -8 | .7ZLAF | Tamper control (.7ZLAF) |")
    lines.append("|---|:---:|:---:|:---:|:---:|")
    for r in rows:
        ok = lambda b: "PASS" if b else "FAIL"
        lines.append(f"| {r['file']} | {ok(r['flac5']['bit_exact'])} | {ok(r['flac8']['bit_exact'])} | {ok(r['zlaf']['bit_exact'])} | "
                     f"{tamper_text(r['zlaf'])} |")
    lines.append("")
    lines.append("## How to read this")
    lines.append("")
    lines.append("- Results come from the corpus named above only. Synthetic signals show the extremes; they are not a substitute for a library of real recordings, "
                 "so treat the totals as indicative, not as a general claim about all music.")
    lines.append("- Silence and the pure 440 Hz sine repeat exactly (the sine repeats every second), so LZMA2's long-range matching removes almost everything. "
                 "Those rows flatter `.7ZLAF` and are not representative of recorded music; look at the music-like rows (06-09, 11, 12) for realistic differences.")
    lines.append("- Full-scale uncorrelated noise cannot be compressed by any lossless codec; the size difference on that row is container overhead and fallback behaviour, not coding gain.")
    lines.append("- Timings are medians of repeated runs on one machine and will differ on yours. `.7ZLAF` encoding uses several threads (`V6 - Standard`); FLAC encoding in ffmpeg is single-threaded.")
    lines.append("- Both codecs are lossless: every decoded file is compared with the source PCM by SHA-256.")
    (args.out / "FLAC_COMPARISON.md").write_text("\n".join(lines) + "\n", encoding="utf-8")
    print(f"Wrote {args.out / 'FLAC_COMPARISON.md'}")


def wav_bits(path: Path) -> int:
    with wave.open(str(path), "rb") as wf:
        return wf.getsampwidth() * 8


if __name__ == "__main__":
    main()
