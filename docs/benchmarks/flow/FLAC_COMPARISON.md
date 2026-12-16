# .7ZLAF vs FLAC comparison

**Corpus:** Flow Music stress-test track — A Minor Odyssey (16-bit, 48 kHz stereo, 2:59.6). **Generated:** 2026-12-09. **Machine:** Windows-11-10.0.26300-SP0 (AMD64 Family 25 Model 97 Stepping 2, AuthenticAMD).
**Tools:** 7ZLAF Native CLI (captured 2026-12-09 with `0.0.6.1-beta1-cpp`; identical V6 bitstream format through `0.0.6.1-beta5`); ffmpeg version N-129650-g2b5f17425f-20261208 Copyright (c) 2000-2026 the FFmpeg developers. `.7ZLAF` backends `v6_standard` (`V6 - Standard`) and `v6_experimental` (`V6 - Experimental (ALL THE THREADS)`).

Reproduce: `python scripts/compare_flac.py build/flow_corpus --out docs/benchmarks/flow`.

## Size (percent of uncompressed PCM; smaller is better)

Non-audio WAV chunks (for example embedded ID3 cover art or C2PA manifests) are excluded from both codecs and from the PCM baseline so only audio compression is compared.

| File | Bits | FLAC -5 | FLAC -8 | FLAC -12 | .7ZLAF (V6 Std) | .7ZLAF (V6 All) | .7ZLAF vs FLAC -8 | .7ZLAF vs FLAC -12 |
|---|---:|---:|---:|---:|---:|---:|---:|---:|
| A_Minor_Odyssey.wav | 16 | 53.1% | 51.8% | 50.9% | 50.0% | 50.0% | -3.6% | -1.8% |

Negative `.7ZLAF vs FLAC` means `.7ZLAF` is smaller. `FLAC -8` is the maximum standard FLAC Subset preset (LPC order <= 12 at <= 48 kHz); `FLAC -12` is `ffmpeg`'s non-Subset maximum preset (`--lax`-equivalent LPC order up to 32 with Cholesky + full order search and exact Rice parameters). `V6 Std` (`V6 - Standard (8 Threads mode)`) and `V6 All` (`V6 - Experimental (ALL THE THREADS)`) emit identical container streams and differ only in worker thread budget.

## Speed (x real time; higher is faster)

End-to-end = whole process including start-up and writing the output file, measured identically for `7zlaf-cli` and `ffmpeg`. In-process = `7zlaf-cli verify` timing of the library call only.

| File | Decode FLAC -8 | Decode FLAC -12 | Decode .7ZLAF (e2e) | Decode .7ZLAF (lib) | Encode FLAC -8 | Encode FLAC -12 | Encode .7ZLAF V6 Std (e2e / lib) | Encode .7ZLAF V6 All Threads (e2e / lib) |
|---|---:|---:|---:|---:|---:|---:|---:|---:|
| A_Minor_Odyssey.wav | 3292x | 3250x | 237x | 264x | 405x | 62x | 18x / 16x | 18x / 18x |

## Bit-exact verification

| File | FLAC -5 | FLAC -8 | FLAC -12 | .7ZLAF (V6 Std) | .7ZLAF (V6 All) | Tamper control (.7ZLAF) |
|---|:---:|:---:|:---:|:---:|:---:|:---:|
| A_Minor_Odyssey.wav | PASS | PASS | PASS | PASS | PASS | 16/16 detected |

## How to read this

- Results come from the corpus named above only; one track or small set is a realistic data point, not a universal average across every genre and recording style.
- Non-audio container metadata (such as embedded cover art or provenance manifests in the source WAV) is excluded from both `.7ZLAF` and FLAC encodes (`ffmpeg -vn -map_metadata -1`) so only pure audio stream compression is measured.
- Timings are medians of repeated runs on one machine and will differ on yours. `.7ZLAF` encoding uses 8 worker threads in `V6 - Standard` and all 16 logical threads in `V6 - Experimental (ALL THE THREADS)`; FLAC encoding in ffmpeg is single-threaded.
- Both codecs are lossless: every decoded file is compared with the source PCM by SHA-256.
