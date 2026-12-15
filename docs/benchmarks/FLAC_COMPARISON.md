# .7ZLAF vs FLAC comparison

**Corpus:** Synthetic stress corpus (12 generated files, 30 s each, 16/24-bit, 44.1 kHz stereo). **Generated:** 2026-12-09. **Machine:** Windows-11-10.0.26300-SP0 (AMD64 Family 25 Model 97 Stepping 2, AuthenticAMD).
**Tools:** 7ZLAF Native CLI (captured 2026-12-09 with `0.0.6.1-beta1-cpp`; identical V6 bitstream format through `0.0.6.1-beta5`); ffmpeg version N-129650-g2b5f17425f-20261208 Copyright (c) 2000-2026 the FFmpeg developers. `.7ZLAF` backends `v6_standard` (`V6 - Standard`) and `v6_experimental` (`V6 - Experimental (ALL THE THREADS)`).

Reproduce: `python scripts/gen_stress_corpus.py --out build/stress_corpus` then `python scripts/compare_flac.py build/stress_corpus --out docs/benchmarks`.

## Size (percent of uncompressed PCM; smaller is better)

Non-audio WAV chunks (for example embedded ID3 cover art or C2PA manifests) are excluded from both codecs and from the PCM baseline so only audio compression is compared.

| File | Bits | FLAC -5 | FLAC -8 | FLAC -12 | .7ZLAF (V6 Std) | .7ZLAF (V6 All) | .7ZLAF vs FLAC -8 | .7ZLAF vs FLAC -12 |
|---|---:|---:|---:|---:|---:|---:|---:|---:|
| 01_digital_silence.wav | 16 | 0.2% | 0.2% | 0.2% | 0.0% | 0.0% | -95.6% | -95.6% |
| 02_pure_sine_440.wav | 16 | 9.1% | 8.0% | 7.6% | 2.0% | 2.0% | -75.5% | -74.3% |
| 03_log_sweep_20_20k.wav | 16 | 21.4% | 19.4% | 17.6% | 9.8% | 9.8% | -49.5% | -44.3% |
| 04_white_noise_full_scale.wav | 16 | 101.8% | 100.6% | 101.8% | 102.3% | 102.3% | +1.7% | +0.5% |
| 05_pink_noise.wav | 16 | 79.2% | 79.2% | 79.2% | 78.8% | 78.8% | -0.5% | -0.5% |
| 06_synthetic_music.wav | 16 | 52.8% | 52.5% | 52.3% | 50.1% | 50.1% | -4.6% | -4.3% |
| 07_dual_mono.wav | 16 | 27.3% | 27.1% | 27.1% | 25.8% | 25.8% | -4.7% | -4.5% |
| 08_anti_phase.wav | 16 | 30.4% | 30.2% | 30.2% | 29.0% | 29.0% | -4.2% | -4.0% |
| 09_hard_clipped_loud.wav | 16 | 58.6% | 58.3% | 58.1% | 56.0% | 56.0% | -3.8% | -3.6% |
| 10_dense_transients.wav | 16 | 19.9% | 20.0% | 19.9% | 16.2% | 16.2% | -19.0% | -18.5% |
| 11_music_24bit.wav | 24 | 67.4% | 67.2% | 67.0% | 65.5% | 65.5% | -2.4% | -2.3% |
| 12_quiet_detail_24bit.wav | 24 | 24.6% | 24.5% | 24.4% | 23.3% | 23.3% | -4.7% | -4.5% |
| **Total** | | **41.4%** | **41.0%** | **40.9%** | **38.7%** | **38.7%** | **-5.6%** | **-5.3%** |

Negative `.7ZLAF vs FLAC` means `.7ZLAF` is smaller. `FLAC -8` is the maximum standard FLAC Subset preset (LPC order <= 12 at <= 48 kHz); `FLAC -12` is `ffmpeg`'s non-Subset maximum preset (`--lax`-equivalent LPC order up to 32 with Cholesky + full order search and exact Rice parameters). `V6 Std` (`V6 - Standard (8 Threads mode)`) and `V6 All` (`V6 - Experimental (ALL THE THREADS)`) emit identical container streams and differ only in worker thread budget.

## Speed (x real time; higher is faster)

End-to-end = whole process including start-up and writing the output file, measured identically for `7zlaf-cli` and `ffmpeg`. In-process = `7zlaf-cli verify` timing of the library call only.

| File | Decode FLAC -8 | Decode FLAC -12 | Decode .7ZLAF (e2e) | Decode .7ZLAF (lib) | Encode FLAC -8 | Encode FLAC -12 | Encode .7ZLAF V6 Std (e2e / lib) | Encode .7ZLAF V6 All Threads (e2e / lib) |
|---|---:|---:|---:|---:|---:|---:|---:|---:|
| 01_digital_silence.wav | 949x | 935x | 749x | 1288x | 527x | 528x | 240x / 285x | 230x / 294x |
| 02_pure_sine_440.wav | 961x | 949x | 545x | 826x | 376x | 114x | 81x / 86x | 84x / 90x |
| 03_log_sweep_20_20k.wav | 915x | 915x | 378x | 492x | 288x | 63x | 23x / 24x | 23x / 24x |
| 04_white_noise_full_scale.wav | 916x | 907x | 560x | 877x | 300x | 64x | 55x / 57x | 58x / 60x |
| 05_pink_noise.wav | 924x | 922x | 370x | 478x | 286x | 63x | 25x / 25x | 26x / 26x |
| 06_synthetic_music.wav | 910x | 920x | 245x | 301x | 277x | 62x | 40x / 41x | 43x / 45x |
| 07_dual_mono.wav | 964x | 941x | 363x | 444x | 367x | 111x | 72x / 75x | 76x / 80x |
| 08_anti_phase.wav | 947x | 939x | 363x | 455x | 354x | 111x | 67x / 70x | 72x / 76x |
| 09_hard_clipped_loud.wav | 917x | 906x | 250x | 297x | 283x | 62x | 40x / 41x | 44x / 45x |
| 10_dense_transients.wav | 923x | 939x | 501x | 677x | 329x | 79x | 52x / 55x | 59x / 61x |
| 11_music_24bit.wav | 838x | 822x | 229x | 271x | 314x | 63x | 39x / 41x | 43x / 43x |
| 12_quiet_detail_24bit.wav | 885x | 873x | 246x | 274x | 325x | 64x | 40x / 40x | 44x / 45x |

## Bit-exact verification

| File | FLAC -5 | FLAC -8 | FLAC -12 | .7ZLAF (V6 Std) | .7ZLAF (V6 All) | Tamper control (.7ZLAF) |
|---|:---:|:---:|:---:|:---:|:---:|:---:|
| 01_digital_silence.wav | PASS | PASS | PASS | PASS | PASS | n/a (stream too small) |
| 02_pure_sine_440.wav | PASS | PASS | PASS | PASS | PASS | 16/16 detected |
| 03_log_sweep_20_20k.wav | PASS | PASS | PASS | PASS | PASS | 16/16 detected |
| 04_white_noise_full_scale.wav | PASS | PASS | PASS | PASS | PASS | 16/16 detected |
| 05_pink_noise.wav | PASS | PASS | PASS | PASS | PASS | 16/16 detected |
| 06_synthetic_music.wav | PASS | PASS | PASS | PASS | PASS | 16/16 detected |
| 07_dual_mono.wav | PASS | PASS | PASS | PASS | PASS | 16/16 detected |
| 08_anti_phase.wav | PASS | PASS | PASS | PASS | PASS | 16/16 detected |
| 09_hard_clipped_loud.wav | PASS | PASS | PASS | PASS | PASS | 16/16 detected |
| 10_dense_transients.wav | PASS | PASS | PASS | PASS | PASS | 16/16 detected |
| 11_music_24bit.wav | PASS | PASS | PASS | PASS | PASS | 16/16 detected |
| 12_quiet_detail_24bit.wav | PASS | PASS | PASS | PASS | PASS | 16/16 detected |

## How to read this

- Results come from the corpus named above only. Synthetic signals show the extremes; they are not a substitute for a library of real recordings, so treat the totals as indicative, not as a general claim about all music.
- Silence and the pure 440 Hz sine repeat exactly (the sine repeats every second), so LZMA2's long-range matching removes almost everything. Those rows flatter `.7ZLAF` and are not representative of recorded music; look at the music-like rows (06-09, 11, 12) for realistic differences.
- Full-scale uncorrelated noise cannot be compressed by any lossless codec; the size difference on that row is container overhead and fallback behaviour, not coding gain.
- Timings are medians of repeated runs on one machine and will differ on yours. `.7ZLAF` encoding uses 8 worker threads in `V6 - Standard` and all 16 logical threads in `V6 - Experimental (ALL THE THREADS)`; FLAC encoding in ffmpeg is single-threaded.
- Both codecs are lossless: every decoded file is compared with the source PCM by SHA-256.
