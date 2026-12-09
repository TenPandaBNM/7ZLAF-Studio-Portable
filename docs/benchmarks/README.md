# Benchmarks and verification

| Document | What it answers |
|---|---|
| [../PCM_BEFORE_LZMA2.md](../PCM_BEFORE_LZMA2.md) | How raw PCM is prepared before LZMA2 compression. |
| [RAW_LZMA2_BASELINE.md](RAW_LZMA2_BASELINE.md) | Measured (synthetic corpus): plain LZMA2 on raw PCM versus `FLAC -8`, `FLAC -12`, and `.7ZLAF`. |
| [flow/RAW_LZMA2_BASELINE.md](flow/RAW_LZMA2_BASELINE.md) | Measured (3-minute musical stress-test track): plain LZMA2 (`83.5%`) vs `FLAC -8` (`51.8%`) vs `FLAC -12` (`50.9%`) vs `.7ZLAF` (`50.0%`). |
| [ROUND_TRIP_VERIFICATION.md](ROUND_TRIP_VERIFICATION.md) | The bit-exact round-trip check (`7zlaf-cli verify`) and how to run it. |
| [FLAC_COMPARISON.md](FLAC_COMPARISON.md) | File size and encode/decode speed against FLAC `-5`, `-8`, and `-12` (`ffmpeg` non-Subset LPC-32 max) across `V6 - Standard` and `V6 - Experimental (ALL THE THREADS)` on the 12-file synthetic stress corpus. |
| [flow/FLAC_COMPARISON.md](flow/FLAC_COMPARISON.md) | File size, encode/decode speed, and bit-exact round-trip against FLAC `-5`, `-8`, and `-12` across `V6 - Standard` and `V6 - Experimental (ALL THE THREADS)` on *A Minor Odyssey* (`16-bit`, `48 kHz` stereo, `2:59.6`). |
| [FLOW_MUSIC_STRESS_TEST_PROMPT.md](FLOW_MUSIC_STRESS_TEST_PROMPT.md) | The prompt used to generate the musical stress-test track, its signal properties, and how to reproduce the run. |

Raw data: [flac_comparison.json](flac_comparison.json) (synthetic corpus), [flow/flac_comparison.json](flow/flac_comparison.json) (Flow Music track).

## Scripts

| Script | Purpose |
|---|---|
| `scripts/gen_stress_corpus.py` | Deterministic synthetic corpus (silence, sine, sweep, white/pink noise, synthetic music, dual-mono, anti-phase, clipped, transients, two 24-bit files). No third-party audio, safe to share. |
| `scripts/compare_flac.py` | Runs `7zlaf-cli` (`V6 - Standard` and `V6 - Experimental (ALL THE THREADS)`) and `ffmpeg` (FLAC `-5`, `-8`, `-12`, audio-only `-vn -map_metadata -1`) over a folder of WAVs and writes `FLAC_COMPARISON.md` plus JSON. |
| `scripts/raw_lzma_baseline.py` | Writes `RAW_LZMA2_BASELINE.md`. |
| `tests/parity/test_verify_cli.py` | Automated test for `7zlaf-cli verify`. |

## Current results in one paragraph

On the 3-minute multi-section musical stress-test track (*A Minor Odyssey*, `16-bit`, `48 kHz` stereo, `34.49 MB` PCM, Ryzen 7 7800X3D 8C/16T), `.7ZLAF` compresses to **50.0%** of PCM (`17.23 MB`) versus **50.9%** (`17.54 MB`) for `FLAC -12` (`ffmpeg`'s non-Subset maximum with LPC order up to 32), **51.8%** (`17.88 MB`) for `FLAC -8` (Subset max), **53.1%** (`18.30 MB`) for `FLAC -5`, and **83.5%** for plain `xz -9e` on raw PCM — making `.7ZLAF` **1.8% smaller than `FLAC -12`**, **3.6% smaller than `FLAC -8`**, and **5.8% smaller than `FLAC -5`**, with SHA-256 bit-exact round-trip (`PASS`, `16/16` tamper detections) across every configuration. On the 12-file synthetic stress corpus (30 s files, `16/24-bit`), `.7ZLAF` is **2.3% to 4.5% smaller than `FLAC -12`** (`2.4%` to `4.7%` vs `FLAC -8`) on all music-like signals and within **+0.5%** of `FLAC -12` on incompressible full-scale white noise. FLAC remains much faster to decode (`~3250x–3292x` real time / `0.055 s` on the 3-minute track vs `237x` e2e / `264x` in-process for `.7ZLAF`) and faster to encode (`405x` / `0.44 s` at `FLAC -8`, dropping to `62x` / `2.91 s` at `FLAC -12`, versus `18.3x` / `9.80 s` for `.7ZLAF` `V6 - Experimental (ALL THE THREADS)` and `17.7x` / `10.14 s` for `V6 - Standard`). The large synthetic gains on silence and pure sine come from exact repetition and are not typical of music, and a broader multi-album library of studio recordings is still recommended before making universal average claims.
