# How is raw PCM audio prepared before LZMA2 compression?

**Short answer:** LZMA2 never sees raw samples. The encoder first predicts each sample from the ones before it (and from the other channel), stores only the *prediction error* (the residual), and writes those small residual numbers in a compact form. LZMA2 then compresses those prepared streams, which are far more compressible than the audio itself.

This page explains each step. The same stages run in every `.7ZLAF` v5 / V6 file; the V6 modes only change how many threads the encoder uses. Source: `src/zlaf_encoder.cpp` (encoder) and `src/zlaf_decoder.cpp` (decoder). Container layout: [HOW_IT_WORKS.md](HOW_IT_WORKS.md).

## Why raw PCM compresses poorly

PCM samples are strongly correlated with their neighbours (a smooth waveform), but that correlation is arithmetic ("this sample is close to the last few"), not repetition of identical byte strings. LZMA2 finds repeated byte sequences, so it barely sees it. The measured baseline on the benchmark corpus ([RAW_LZMA2_BASELINE.md](benchmarks/RAW_LZMA2_BASELINE.md)):

| What is compressed | Result (percent of PCM size, whole corpus) |
|---|---:|
| Raw PCM + LZMA2 (xz preset 9e) | 56.6% |
| FLAC -8 | 41.0% |
| `.7ZLAF` (prediction first, then LZMA2) | 38.7% |

On music-like material the gap is larger than in the total, because the corpus also contains silence and exact-repeat signals that LZMA2 handles well on its own (for example 73.8% raw versus 50.1% for the synthetic music track).

## The pipeline

```mermaid
flowchart LR
    A["PCM samples"] --> B["Split into blocks\n(variable length, 2048 to 8192 frames)"]
    B --> C["Stereo decorrelation\nL/R, mid/side, cross-channel"]
    C --> D["Linear prediction\n(per block, up to order 36)"]
    D --> E["Adaptive sign-LMS filter\n(16 to 64 taps, optional)"]
    E --> F["Residuals\n(small numbers)"]
    F --> G["Rice or byte-plane coding\nsplit into separate streams"]
    G --> H["LZMA2 (liblzma)\non each stream"]
    H --> I[".7ZLAF container"]
    I --> J["Decode, hash and compare\nto source PCM"]
```

1. **Blocks.** The audio is cut into blocks. Block length varies (down to 2048 frames) so a sudden transient does not force one poor prediction onto a long quiet stretch.
2. **Stereo decorrelation.** For stereo, the encoder tries several representations per block: left and right independently, mid/side (`S = L - R`, `M = R + floor(S/2)`, an exactly reversible integer transform), and a channel predicted using up to 13 taps of the other channel. It keeps whichever costs fewest bits.
3. **Linear prediction.** For each channel and block it fits a linear predictor (up to order 36 in the V6 modes and classic Fast) by regularised covariance estimation, quantises the coefficients to 16-bit integers, and stores them. Each sample is replaced by `sample - prediction`. All arithmetic is integer, so the decoder reproduces the prediction exactly.
4. **Adaptive sign-LMS stage.** An optional integer-only adaptive filter (16, 32 or 64 taps, or a 64 then 16 cascade) removes structure the fixed predictor left behind. The encoder keeps it only where it helps.
5. **Residual coding.** Residuals are folded to non-negative numbers (zigzag) and split into a quotient and remainder (Rice coding) with a per-partition parameter `k` chosen from local statistics; large values go to an escape stream. Alternatively the residual bytes are split into byte planes. The result is several separate streams (metadata, `k` values, warm-up samples, quotients, escapes, remainders) instead of one mixed byte stream.
6. **LZMA2.** `liblzma` compresses the streams. Splitting them is what lets LZMA2 work well: quotients are small and highly repetitive, coefficients and parameters form their own tidy streams. The encoder races several entropy layouts and keeps the smallest.
7. **Verification gate.** Before a file is published, the encoder decodes its own output and checks the PCM hash against the input. See [benchmarks/ROUND_TRIP_VERIFICATION.md](benchmarks/ROUND_TRIP_VERIFICATION.md).

## Where this is similar to and different from FLAC

Steps 1 to 5 are the same family of ideas FLAC uses (blocks, stereo decorrelation, linear prediction, Rice-style residual coding). The differences are the adaptive LMS stage, cross-channel prediction, and using LZMA2 over the separated residual streams in place of FLAC's plain Rice partitions. On music-like test material the net effect is a few percent smaller files; decoding is slower than FLAC. Numbers: [benchmarks/FLAC_COMPARISON.md](benchmarks/FLAC_COMPARISON.md).

## Limits to be aware of

- Noise-like audio has almost no structure to predict; the result is about the size of the PCM or slightly larger (about 2% larger on full-scale white noise in the benchmark), in line with every lossless codec.
- 24-bit files with real low-level detail compress less than the same music at 16-bit, because the extra bits carry information.
- Lossy-sourced material (MP3/AAC decoded to PCM) stays lossless relative to the decoded PCM; it cannot restore what the lossy encoder discarded.
