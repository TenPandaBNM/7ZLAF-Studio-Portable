# Bit-exact round-trip verification

A lossless codec makes one promise: decoding gives back exactly the samples that went in. This page describes the two independent checks `.7ZLAF` provides and how anyone can reproduce them.

## 1. Built in: the encoder's own gate

Every `.7ZLAF` v5/V6 encode (GUI, CLI, CD ripping) decodes its finished output and compares an exact SHA-256 of the PCM with the source before the file is published. A failed check aborts the encode. (See `src/zlaf_encoder.cpp`.)

## 2. Independent check: `7zlaf-cli verify`

```
7zlaf-cli verify <file | folder> [--backend v6_standard|v6_potato|v6_high|v6_experimental|classic]
                                 [--profile Fast|Aggressive|Insane] [--json] [--tamper]
```

For each audio file (WAV directly; FLAC, MP3, M4A, OGG, Opus and AIFF are decoded first):

1. read the source PCM and hash it with SHA-256;
2. encode it to `.7ZLAF` in memory;
3. decode that result with the normal decoder;
4. compare the decoded PCM with the source **byte for byte**, then compare an independent SHA-256, and check channel count, sample width and sample rate;
5. with `--tamper`, flip one bit at 16 evenly spaced places inside the encoded stream and confirm each corrupted copy is rejected or decodes to different PCM (a sanity check that the verifier can actually fail).

Exit code `0` means every file round-tripped bit-exactly; `3` means a mismatch; `2` means a file could not be read, decoded or encoded.

Example output:

```
[PASS] bit-exact round trip  build\stress_corpus\06_synthetic_music.wav
  2 ch, 16-bit, 44100 Hz, 30.00 s | PCM 5292000 B -> .7ZLAF 2650460 B (50.08% of PCM)
  encode 0.729 s | decode 0.099 s (302.0x real time)
  source SHA-256  41e86971306404613ca046ac426c858e2f1c6255146df40a050ddca5c7d339c7
  decoded SHA-256 41e86971306404613ca046ac426c858e2f1c6255146df40a050ddca5c7d339c7
  tamper control: 16/16 single-bit corruptions of the encoded stream were detected
```

Use `--json` for one JSON object per file (sizes, timings, both hashes, `bit_exact`, tamper counts) to script it.

Notes:

- A tamper flip can land in a part of the file that does not affect the audio (for example padding), so a result such as 15/16 is possible and not a failure. The tamper control is a check on the verifier, not a guarantee about every byte of the file.
- Very small streams (a few KB, for example digital silence) skip the tamper test.

## 3. Reproduce on your own audio

```
python scripts/gen_stress_corpus.py --out build/stress_corpus          # deterministic synthetic corpus
7zlaf-cli verify build/stress_corpus --tamper                          # whole folder
python scripts/compare_flac.py build/stress_corpus --out docs/benchmarks   # same files through FLAC too
python -m unittest tests/parity/test_verify_cli.py                      # automated regression test
```

[FLAC_COMPARISON.md](FLAC_COMPARISON.md) lists the bit-exact result for FLAC and `.7ZLAF` on the same files. To test with a realistic, demanding recording, generate one with [FLOW_MUSIC_STRESS_TEST_PROMPT.md](FLOW_MUSIC_STRESS_TEST_PROMPT.md).
