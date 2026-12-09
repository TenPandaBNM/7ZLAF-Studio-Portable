# Benchmarks and verification

| Document | What it answers |
|---|---|
| [../PCM_BEFORE_LZMA2.md](../PCM_BEFORE_LZMA2.md) | How raw PCM is prepared before LZMA2 compression. |
| [RAW_LZMA2_BASELINE.md](RAW_LZMA2_BASELINE.md) | Measured: plain LZMA2 on raw PCM versus the full `.7ZLAF` pipeline versus FLAC. |
| [ROUND_TRIP_VERIFICATION.md](ROUND_TRIP_VERIFICATION.md) | The bit-exact round-trip check (`7zlaf-cli verify`) and how to run it. |
| [FLAC_COMPARISON.md](FLAC_COMPARISON.md) | File size and encode/decode speed against FLAC -5 and -8 on the same recordings, with bit-exact results for both codecs. |
| [FLOW_MUSIC_STRESS_TEST_PROMPT.md](FLOW_MUSIC_STRESS_TEST_PROMPT.md) | A prompt to generate a listenable track that is also a hard test for lossless encoders. |

Raw data: [flac_comparison.json](flac_comparison.json).

## Scripts

| Script | Purpose |
|---|---|
| `scripts/gen_stress_corpus.py` | Deterministic synthetic corpus (silence, sine, sweep, white/pink noise, synthetic music, dual-mono, anti-phase, clipped, transients, two 24-bit files). No third-party audio, safe to share. |
| `scripts/compare_flac.py` | Runs `7zlaf-cli` and `ffmpeg` (FLAC) over a folder of WAVs and writes `FLAC_COMPARISON.md` plus JSON. |
| `scripts/raw_lzma_baseline.py` | Writes `RAW_LZMA2_BASELINE.md`. |
| `tests/parity/test_verify_cli.py` | Automated test for `7zlaf-cli verify`. |

## Current results in one paragraph

On the synthetic corpus (30 s files, one Windows machine, `V6 - Standard`), `.7ZLAF` is smaller than FLAC -8 on every music-like file (about 2% to 5% smaller), `.7ZLAF` is slightly larger than the PCM on full-scale white noise (as FLAC is, within about 2%), and both codecs round-trip bit-exactly on every file. FLAC is faster: it decodes at roughly 1000x real time against roughly 230x to 840x for `.7ZLAF` (end-to-end, including process start-up), and encodes several times faster. The very large gains on silence and the pure sine come from exact repetition in the synthetic signals and should not be read as typical. Real recordings are still needed for a general claim; see the Flow Music prompt.
