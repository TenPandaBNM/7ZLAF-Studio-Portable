# How is raw PCM audio prepared before LZMA2 compression?

**Short answer:** LZMA2 never sees raw samples. The encoder first predicts each sample from the ones before it (and from the other channel), stores only the *prediction error* (the residual), and writes those small residual numbers in a compact form. LZMA2 then compresses those prepared streams, which are far more compressible than the audio itself.

This page explains each step. The same integer prediction, Sign-LMS, Rice/Byte-Plane splitting, and LZMA2 compression concepts run in both single-track `.7ZLAF` v5 / V6 files (`src/zlaf_encoder.cpp`, `src/zlaf_decoder.cpp`) and random-access multi-track `.7ZLAF` v6 (`7ZLAF\x06` / `ZCK\x06`) album container chunks (`src/zlaf_v6_chunk.cpp`, `src/zlaf_album_container.cpp`). Container layouts: [HOW_IT_WORKS.md](HOW_IT_WORKS.md).

## Why raw PCM compresses poorly

PCM samples are strongly correlated with their neighbours (a smooth waveform), but that correlation is arithmetic ("this sample is close to the last few"), not repetition of identical byte strings. LZMA2 finds repeated byte sequences, so it barely sees it. Measured baselines on both the 3-minute musical stress-test track ([benchmarks/flow/RAW_LZMA2_BASELINE.md](benchmarks/flow/RAW_LZMA2_BASELINE.md)) and the 12-file synthetic stress corpus ([benchmarks/RAW_LZMA2_BASELINE.md](benchmarks/RAW_LZMA2_BASELINE.md)):

| What is compressed | Musical stress-test track (*A Minor Odyssey*, `16-bit` / `48 kHz`, `2:59.6`) | 12-file synthetic corpus (whole corpus) |
|---|---:|---:|
| Raw PCM + LZMA2 (`xz` preset `9e`) | 83.5% | 56.6% |
| FLAC `-8` (Subset max, LPC-12) | 51.8% | 41.0% |
| FLAC `-12` (`ffmpeg` non-Subset max, LPC-32) | 50.9% | 40.9% |
| `.7ZLAF` (prediction first, then LZMA2) | 50.0% | 38.7% |

On real music (*A Minor Odyssey*), plain `xz -9e` shrinks raw 16-bit stereo PCM by only 16.5% (`83.5%` of original size), whereas linear prediction + adaptive filtering + residual stream splitting before LZMA2 brings `.7ZLAF` down to `50.0%` (`3.6%` smaller than `FLAC -8`, and still `1.8%` smaller than `FLAC -12` even when FLAC is allowed 32-tap Cholesky LPC outside the FLAC Subset). The synthetic-corpus total (`56.6%` raw) is lower only because that corpus intentionally includes digital silence and exact-repeat test tones that LZMA2 can match on its own (on the synthetic music row alone, raw LZMA2 is `73.8%` versus `50.1%` for `.7ZLAF`).

## The pipeline

```mermaid
flowchart LR
    A["PCM samples"] --> B["Split into blocks\n(variable length, 2048 to 8192/16384 frames)"]
    B --> C["Stereo decorrelation\nL/R, mid/side, cross-channel"]
    C --> D["Linear prediction\n(per block, up to order 36-64)"]
    D --> E["Adaptive sign-LMS filter\n(16 or 64 taps, or 16->64 cascade)"]
    E --> F["Residuals\n(small numbers)"]
    F --> G["Rice or byte-plane coding\nsplit into separate streams"]
    G --> H["LZMA2 (liblzma)\non each stream"]
    H --> I[".7ZLAF container"]
    I --> J["Decode, hash and compare\nto source PCM"]
```

1. **Blocks.** The audio is cut into blocks. Block length varies (`8192 -> 4096 -> 2048` frames in V6/Fast; `16384` down to `2048` frames in Aggressive/Insane) so a sudden transient does not force one poor prediction onto a long quiet stretch.
2. **Stereo decorrelation.** For stereo, the encoder tries several representations per block: left and right independently, mid/side (`S = L - R`, `M = R + floor(S/2)`, an exactly reversible integer transform), and a channel predicted using up to 13 taps of the other channel in V6/Fast (up to 17 in Aggressive, up to 21 in Insane). It keeps whichever costs fewest bits.
3. **Linear prediction.** For each channel and block it fits a linear predictor (up to order 36 in the V6 modes and classic Fast; up to 48 in Aggressive and 64 in Insane) by regularised covariance estimation, quantises the coefficients to 16-bit integers, and stores them. Each sample is replaced by `sample - prediction`. All arithmetic is integer, so the decoder reproduces the prediction exactly.
4. **Adaptive sign-LMS stage.** An optional integer-only adaptive filter (16 or 64 taps, or a 16-then-64 cascade) removes structure the fixed predictor left behind. The encoder keeps it only where it helps.
5. **Residual coding.** Residuals are folded to non-negative numbers (zigzag) and split into a quotient and remainder (Rice coding) with a per-partition parameter `k` chosen from local statistics; large values go to an escape stream. Alternatively the residual bytes are split into byte planes. The result is several separate streams (metadata, `k` values, warm-up samples, quotients, escapes, remainders) instead of one mixed byte stream.
6. **LZMA2.** `liblzma` compresses the streams. Splitting them is what lets LZMA2 work well: quotients are small and highly repetitive, coefficients and parameters form their own tidy streams. The encoder races several entropy layouts and keeps the smallest.
7. **Verification gate.** Before a file is published, the encoder decodes its own output and checks the PCM hash against the input. See [benchmarks/ROUND_TRIP_VERIFICATION.md](benchmarks/ROUND_TRIP_VERIFICATION.md).

## Where this is similar to and different from FLAC

Steps 1 to 5 are the same family of ideas FLAC uses (blocks, stereo decorrelation, linear prediction, Rice-style residual coding). The differences are the adaptive LMS stage, cross-channel prediction, and using LZMA2 over the separated residual streams in place of FLAC's plain Rice partitions. On music-like test material the net effect is a few percent smaller files; decoding is slower than FLAC. Numbers: [benchmarks/FLAC_COMPARISON.md](benchmarks/FLAC_COMPARISON.md).

## Limits to be aware of

- Noise-like audio has almost no structure to predict; the result is about the size of the PCM or slightly larger (about 2% larger on full-scale white noise in the benchmark), in line with every lossless codec.
- 24-bit files with real low-level detail compress less than the same music at 16-bit, because the extra bits carry information.
- Lossy-sourced material (MP3/AAC decoded to PCM) stays lossless relative to the decoded PCM; it cannot restore what the lossy encoder discarded.
