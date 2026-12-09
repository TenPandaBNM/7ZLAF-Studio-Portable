# .7ZLAF vs FLAC comparison

**Corpus:** Synthetic stress corpus (12 generated files, 30 s each, 16/24-bit, 44.1 kHz stereo). **Generated:** 2026-12-09. **Machine:** Windows-11-10.0.26300-SP0 (AMD64 Family 25 Model 97 Stepping 2, AuthenticAMD).
**Tools:** 7ZLAF Native CLI (0.0.6.1-beta1-cpp); ffmpeg version N-129650-g2b5f17425f-20261208 Copyright (c) 2000-2026 the FFmpeg developers. `.7ZLAF` backend `v6_standard`.

Reproduce: `python scripts/gen_stress_corpus.py --out build/stress_corpus` then `python scripts/compare_flac.py build/stress_corpus --out docs/benchmarks`.

## Size (percent of the uncompressed WAV; smaller is better)

| File | Bits | FLAC -5 | FLAC -8 | .7ZLAF | .7ZLAF vs FLAC -8 |
|---|---:|---:|---:|---:|---:|
| 01_digital_silence.wav | 16 | 0.2% | 0.2% | 0.0% | -95.6% |
| 02_pure_sine_440.wav | 16 | 9.1% | 8.0% | 2.0% | -75.5% |
| 03_log_sweep_20_20k.wav | 16 | 21.4% | 19.4% | 9.8% | -49.5% |
| 04_white_noise_full_scale.wav | 16 | 101.8% | 100.6% | 102.3% | +1.7% |
| 05_pink_noise.wav | 16 | 79.2% | 79.2% | 78.8% | -0.5% |
| 06_synthetic_music.wav | 16 | 52.8% | 52.5% | 50.1% | -4.6% |
| 07_dual_mono.wav | 16 | 27.3% | 27.1% | 25.8% | -4.7% |
| 08_anti_phase.wav | 16 | 30.4% | 30.2% | 29.0% | -4.2% |
| 09_hard_clipped_loud.wav | 16 | 58.6% | 58.3% | 56.0% | -3.8% |
| 10_dense_transients.wav | 16 | 19.9% | 20.0% | 16.2% | -19.0% |
| 11_music_24bit.wav | 24 | 67.4% | 67.2% | 65.5% | -2.4% |
| 12_quiet_detail_24bit.wav | 24 | 24.6% | 24.5% | 23.3% | -4.7% |
| **Total** | | **41.4%** | **41.0%** | **38.7%** | **-5.6%** |

Negative `.7ZLAF vs FLAC -8` means `.7ZLAF` is smaller.

## Speed (x real time; higher is faster)

End-to-end = whole process including start-up and writing the output file, measured identically for `7zlaf-cli` and `ffmpeg`. In-process = `7zlaf-cli verify` timing of the library call only.

| File | Decode FLAC -8 | Decode .7ZLAF (end-to-end) | Decode .7ZLAF (in-process) | Encode FLAC -8 | Encode .7ZLAF (end-to-end) | Encode .7ZLAF (in-process) |
|---|---:|---:|---:|---:|---:|---:|
| 01_digital_silence.wav | 1103x | 843x | 1327x | 581x | 233x | 273x |
| 02_pure_sine_440.wav | 999x | 591x | 811x | 394x | 82x | 87x |
| 03_log_sweep_20_20k.wav | 1128x | 398x | 474x | 302x | 23x | 23x |
| 04_white_noise_full_scale.wav | 1107x | 592x | 872x | 315x | 55x | 56x |
| 05_pink_noise.wav | 1080x | 380x | 486x | 303x | 25x | 25x |
| 06_synthetic_music.wav | 1098x | 257x | 281x | 292x | 40x | 40x |
| 07_dual_mono.wav | 1098x | 373x | 444x | 396x | 71x | 74x |
| 08_anti_phase.wav | 1133x | 371x | 456x | 395x | 68x | 71x |
| 09_hard_clipped_loud.wav | 1053x | 259x | 301x | 294x | 41x | 41x |
| 10_dense_transients.wav | 1091x | 523x | 713x | 350x | 51x | 54x |
| 11_music_24bit.wav | 1029x | 229x | 231x | 333x | 40x | 40x |
| 12_quiet_detail_24bit.wav | 1078x | 256x | 289x | 343x | 40x | 40x |

## Bit-exact verification

| File | FLAC -5 | FLAC -8 | .7ZLAF | Tamper control (.7ZLAF) |
|---|:---:|:---:|:---:|:---:|
| 01_digital_silence.wav | PASS | PASS | PASS | n/a (stream too small) |
| 02_pure_sine_440.wav | PASS | PASS | PASS | 16/16 detected |
| 03_log_sweep_20_20k.wav | PASS | PASS | PASS | 16/16 detected |
| 04_white_noise_full_scale.wav | PASS | PASS | PASS | 16/16 detected |
| 05_pink_noise.wav | PASS | PASS | PASS | 16/16 detected |
| 06_synthetic_music.wav | PASS | PASS | PASS | 16/16 detected |
| 07_dual_mono.wav | PASS | PASS | PASS | 16/16 detected |
| 08_anti_phase.wav | PASS | PASS | PASS | 16/16 detected |
| 09_hard_clipped_loud.wav | PASS | PASS | PASS | 16/16 detected |
| 10_dense_transients.wav | PASS | PASS | PASS | 16/16 detected |
| 11_music_24bit.wav | PASS | PASS | PASS | 16/16 detected |
| 12_quiet_detail_24bit.wav | PASS | PASS | PASS | 16/16 detected |

## How to read this

- Results come from the corpus named above only. Synthetic signals show the extremes; they are not a substitute for a library of real recordings, so treat the totals as indicative, not as a general claim about all music.
- Silence and the pure 440 Hz sine repeat exactly (the sine repeats every second), so LZMA2's long-range matching removes almost everything. Those rows flatter `.7ZLAF` and are not representative of recorded music; look at the music-like rows (06-09, 11, 12) for realistic differences.
- Full-scale uncorrelated noise cannot be compressed by any lossless codec; the size difference on that row is container overhead and fallback behaviour, not coding gain.
- Timings are medians of repeated runs on one machine and will differ on yours. `.7ZLAF` encoding uses several threads (`V6 - Standard`); FLAC encoding in ffmpeg is single-threaded.
- Both codecs are lossless: every decoded file is compared with the source PCM by SHA-256.
