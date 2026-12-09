#!/usr/bin/env python3
"""Compare .7ZLAF (via 7zlaf-cli) with FLAC (via ffmpeg) on the same WAV files.

Measures, per file:
  * size of FLAC level 5, FLAC level 8 (Subset max), FLAC level 12 (ffmpeg non-Subset max, LPC-32),
    and .7ZLAF across both V6 - Standard (8 threads) and V6 - Experimental (ALL THE THREADS)
  * bit-exact round trip for ALL configurations (PCM hash of the decoded output vs the source)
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
    ap.add_argument("--backend", default="v6_standard", help="Primary .7ZLAF backend (default: v6_standard)")
    ap.add_argument("--all-threads-backend", default="v6_experimental", help="All-threads .7ZLAF backend (default: v6_experimental)")
    ap.add_argument("--runs", type=int, default=3, help="Timing repetitions (median is reported)")
    ap.add_argument("--title", default="Synthetic stress corpus")
    ap.add_argument("--reproduce", default="", help="Optional reproduction command line shown in the header")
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

            def bench_zlaf(tag: str, backend_id: str) -> dict:
                ver = json.loads(
                    run_text([cli, "verify", str(wav), "--backend", backend_id, "--tamper", "--json"]).strip().splitlines()[-1]
                )
                z_path = tmp / f"{tag}.7zlaf"
                z_enc_t = median_time([cli, "encode", str(wav), str(z_path), "--backend", backend_id, "-f"], args.runs)
                z_sz = z_path.stat().st_size
                z_out_p = tmp / f"{tag}_out.wav"
                z_dec_t = median_time([cli, "decode", str(z_path), str(z_out_p)], args.runs)
                z_ok = wav_pcm_sha(z_out_p) == pcm_sha
                return {
                    "backend": backend_id,
                    "backend_label": ver.get("backend", backend_id),
                    "size": z_sz,
                    "encode_sec": z_enc_t,
                    "decode_sec": z_dec_t,
                    "bit_exact": z_ok and ver["bit_exact"],
                    "lib_encode_sec": ver["encode_sec"],
                    "lib_decode_sec": ver["decode_sec"],
                    "tamper_detected": ver["tamper_detected"],
                    "tamper_trials": ver["tamper_trials"],
                    "duration_sec": ver["duration_sec"],
                    "pcm_bytes": ver["pcm_bytes"],
                    "sample_rate": ver["sample_rate"],
                    "channels": ver["channels"],
                }

            zlaf_std = bench_zlaf("std", args.backend)
            zlaf_all = bench_zlaf("all", args.all_threads_backend)

            flac = {}
            for level in (5, 8, 12):
                f = tmp / f"x_l{level}.flac"
                enc = median_time(
                    [ffmpeg, "-y", "-v", "error", "-i", str(wav), "-vn", "-map_metadata", "-1",
                     "-c:a", "flac", "-compression_level", str(level), str(f)],
                    args.runs,
                )
                f_out = tmp / f"f{level}_out.wav"
                dec = median_time([ffmpeg, "-y", "-v", "error", "-i", str(f), "-c:a", f"pcm_s{wav_bits(wav)}le", str(f_out)], args.runs)
                flac[level] = {
                    "size": f.stat().st_size,
                    "encode_sec": enc,
                    "decode_sec": dec,
                    "bit_exact": wav_pcm_sha(f_out) == pcm_sha,
                }

            duration = zlaf_std["duration_sec"]
            pcm_bytes = zlaf_std["pcm_bytes"]
            rows.append({
                "file": wav.name,
                "bits": wav_bits(wav),
                "sample_rate": zlaf_std["sample_rate"],
                "channels": zlaf_std["channels"],
                "duration_sec": duration,
                "wav_bytes": wav_bytes,
                "pcm_bytes": pcm_bytes,
                "zlaf": zlaf_std,
                "zlaf_all": zlaf_all,
                "flac5": flac[5],
                "flac8": flac[8],
                "flac12": flac[12],
            })

    args.out.mkdir(parents=True, exist_ok=True)
    (args.out / "flac_comparison.json").write_text(json.dumps({
        "generated": time.strftime("%Y-%m-%d"),
        "cli": cli_ver, "ffmpeg": ff_ver, "backend": args.backend,
        "all_threads_backend": args.all_threads_backend,
        "machine": platform.platform(), "cpu": platform.processor(), "rows": rows,
    }, indent=2), encoding="utf-8")

    lines = []
    lines.append("# .7ZLAF vs FLAC comparison")
    lines.append("")
    lines.append(f"**Corpus:** {args.title}. **Generated:** {time.strftime('%Y-%m-%d')}. **Machine:** {platform.platform()} ({platform.processor()}).")
    lines.append(f"**Tools:** {cli_ver}; {ff_ver}. `.7ZLAF` backends `{args.backend}` (`V6 - Standard`) and `{args.all_threads_backend}` (`V6 - Experimental (ALL THE THREADS)`).")
    lines.append("")
    repro = args.reproduce or (
        "`python scripts/gen_stress_corpus.py --out build/stress_corpus` then "
        "`python scripts/compare_flac.py build/stress_corpus --out docs/benchmarks`."
        if "synthetic" in args.title.lower()
        else f"`python scripts/compare_flac.py {args.corpus.as_posix()} --out {args.out.as_posix()}`."
    )
    lines.append(f"Reproduce: {repro}")
    lines.append("")
    lines.append("## Size (percent of uncompressed PCM; smaller is better)")
    lines.append("")
    lines.append("Non-audio WAV chunks (for example embedded ID3 cover art or C2PA manifests) are excluded from both codecs and from the PCM baseline so only audio compression is compared.")
    lines.append("")
    lines.append("| File | Bits | FLAC -5 | FLAC -8 | FLAC -12 | .7ZLAF (V6 Std) | .7ZLAF (V6 All) | .7ZLAF vs FLAC -8 | .7ZLAF vs FLAC -12 |")
    lines.append("|---|---:|---:|---:|---:|---:|---:|---:|---:|")
    tot = {"pcm": 0, "f5": 0, "f8": 0, "f12": 0, "z": 0, "za": 0}
    for r in rows:
        w = r.get("pcm_bytes", r["wav_bytes"])
        f5, f8, f12 = r["flac5"]["size"], r["flac8"]["size"], r["flac12"]["size"]
        z, za = r["zlaf"]["size"], r["zlaf_all"]["size"]
        tot["pcm"] += w; tot["f5"] += f5; tot["f8"] += f8; tot["f12"] += f12; tot["z"] += z; tot["za"] += za
        delta8 = (za - f8) / f8 * 100.0
        delta12 = (za - f12) / f12 * 100.0
        lines.append(
            f"| {r['file']} | {r['bits']} | {fmt_pct(f5 / w)} | {fmt_pct(f8 / w)} | {fmt_pct(f12 / w)} | "
            f"{fmt_pct(z / w)} | {fmt_pct(za / w)} | {delta8:+.1f}% | {delta12:+.1f}% |"
        )
    if len(rows) > 1:
        delta8_tot = (tot["za"] - tot["f8"]) / tot["f8"] * 100.0
        delta12_tot = (tot["za"] - tot["f12"]) / tot["f12"] * 100.0
        lines.append(
            f"| **Total** | | **{fmt_pct(tot['f5'] / tot['pcm'])}** | **{fmt_pct(tot['f8'] / tot['pcm'])}** | "
            f"**{fmt_pct(tot['f12'] / tot['pcm'])}** | **{fmt_pct(tot['z'] / tot['pcm'])}** | "
            f"**{fmt_pct(tot['za'] / tot['pcm'])}** | **{delta8_tot:+.1f}%** | **{delta12_tot:+.1f}%** |"
        )
    lines.append("")
    lines.append("Negative `.7ZLAF vs FLAC` means `.7ZLAF` is smaller. `FLAC -8` is the maximum standard FLAC Subset preset (LPC order <= 12 at <= 48 kHz); `FLAC -12` is `ffmpeg`'s non-Subset maximum preset (`--lax`-equivalent LPC order up to 32 with Cholesky + full order search and exact Rice parameters). `V6 Std` (`V6 - Standard (8 Threads mode)`) and `V6 All` (`V6 - Experimental (ALL THE THREADS)`) emit identical compressed audio streams (differing only by 9 bytes in provenance metadata) and differ only in worker thread budget.")
    lines.append("")
    lines.append("## Speed (x real time; higher is faster)")
    lines.append("")
    lines.append("End-to-end = whole process including start-up and writing the output file, measured identically for `7zlaf-cli` and `ffmpeg` "
                 "(note: `7zlaf-cli encode` includes mandatory post-encode in-memory decode + SHA-256 round-trip verification before publishing). "
                 "In-process = `7zlaf-cli verify` timing of the library call only.")
    lines.append("")
    lines.append("| File | Decode FLAC -8 | Decode FLAC -12 | Decode .7ZLAF (V6 All, e2e) | Decode .7ZLAF (V6 All, lib) | Encode FLAC -8 | Encode FLAC -12 | Encode .7ZLAF V6 Std (e2e / lib) | Encode .7ZLAF V6 All Threads (e2e / lib) |")
    lines.append("|---|---:|---:|---:|---:|---:|---:|---:|---:|")
    for r in rows:
        d = r["duration_sec"]
        def x(sec: float) -> str:
            return f"{d / sec:.0f}x" if sec > 0 else "n/a"
        lines.append(
            f"| {r['file']} | {x(r['flac8']['decode_sec'])} | {x(r['flac12']['decode_sec'])} | "
            f"{x(r['zlaf_all']['decode_sec'])} | {x(r['zlaf_all']['lib_decode_sec'])} | "
            f"{x(r['flac8']['encode_sec'])} | {x(r['flac12']['encode_sec'])} | "
            f"{x(r['zlaf']['encode_sec'])} / {x(r['zlaf']['lib_encode_sec'])} | "
            f"{x(r['zlaf_all']['encode_sec'])} / {x(r['zlaf_all']['lib_encode_sec'])} |"
        )
    lines.append("")
    lines.append("## Bit-exact verification")
    lines.append("")
    lines.append("| File | FLAC -5 | FLAC -8 | FLAC -12 | .7ZLAF (V6 Std) | .7ZLAF (V6 All) | Tamper control (.7ZLAF) |")
    lines.append("|---|:---:|:---:|:---:|:---:|:---:|:---:|")
    for r in rows:
        ok = lambda b: "PASS" if b else "FAIL"
        lines.append(
            f"| {r['file']} | {ok(r['flac5']['bit_exact'])} | {ok(r['flac8']['bit_exact'])} | "
            f"{ok(r['flac12']['bit_exact'])} | {ok(r['zlaf']['bit_exact'])} | "
            f"{ok(r['zlaf_all']['bit_exact'])} | {tamper_text(r['zlaf_all'])} |"
        )
    lines.append("")
    lines.append("## How to read this")
    lines.append("")
    if "synthetic" in args.title.lower():
        lines.append("- Results come from the corpus named above only. Synthetic signals show the extremes; they are not a substitute for a library of real recordings, "
                     "so treat the totals as indicative, not as a general claim about all music.")
        lines.append("- Silence and the pure 440 Hz sine repeat exactly (the sine repeats every second), so LZMA2's long-range matching removes almost everything. "
                     "Those rows flatter `.7ZLAF` and are not representative of recorded music; look at the music-like rows (06-09, 11, 12) for realistic differences.")
        lines.append("- Full-scale uncorrelated noise cannot be compressed by any lossless codec; the size difference on that row is container overhead and fallback behaviour, not coding gain.")
    else:
        lines.append("- Results come from the corpus named above only; one track or small set is a realistic data point, not a universal average across every genre and recording style.")
        lines.append("- Non-audio container metadata (such as embedded cover art or provenance manifests in the source WAV) is excluded from both `.7ZLAF` and FLAC encodes (`ffmpeg -vn -map_metadata -1`) so only pure audio stream compression is measured.")
    logical_cpus = os.cpu_count() or 1
    lines.append(f"- Timings are medians of repeated runs on one machine and will differ on yours. `.7ZLAF` encoding uses up to 8 worker threads in `V6 - Standard` and all {logical_cpus} logical threads in `V6 - Experimental (ALL THE THREADS)`; FLAC encoding in ffmpeg is single-threaded.")
    lines.append("- Both codecs are lossless: every decoded file is compared with the source PCM by SHA-256.")
    (args.out / "FLAC_COMPARISON.md").write_text("\n".join(lines) + "\n", encoding="utf-8")
    print(f"Wrote {args.out / 'FLAC_COMPARISON.md'}")


def wav_bits(path: Path) -> int:
    with wave.open(str(path), "rb") as wf:
        return wf.getsampwidth() * 8


if __name__ == "__main__":
    main()
