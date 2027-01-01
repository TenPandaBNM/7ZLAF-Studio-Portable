# Baseline — verified 30 Dec 2026

## LZMA SDK (our base)
- Source given by Benjamin: https://github.com/ip7z/7zip/releases/download/26.07/lzma2607.7z
- File: `lzma2607.7z`, 1,791,089 bytes, Last-Modified 30 Dec 2026 09:41 GMT (GitHub release asset header)
- SHA-256: `bdea43c68b8b9aabe38b7c7f4ceac5a837ff3bfffa0fa69cdf71f17e3334b609`
- MD5: `2f07ba3c91c40dd90c602e11660f562b` (matches the asset's x-ms-blob-content-md5)
- Extracted: 715 files, 8,114,990 bytes. `C/7zVersion.h`: version 26.07, date 2026-12-29,
  `MY_COPYRIGHT_PD "Igor Pavlov : Public domain"`
- Licence: LZMA SDK has been public domain since 4.62 (Dec 2008) — usable for any
  purpose, commercial or not, in source or binary form. That is why this project
  bases on the SDK and not on XZ Utils code.

## XZ Utils (the competition)
- Latest upstream found in search 30 Dec 2026: **5.8.5 (2026-12-03)**, security-fix release.
  Fixes in that release worth designing against (from the release notes surfaced in search):
  - LZMA2 encoder data corruption with small dictionaries (<64 KiB) — stated to be
    liblzma-specific, NOT inherited from the LZMA SDK.
  - x86 BCJ filter data corruption / deadlock.
  - Threaded encoder `lzma_stream_encoder_mt()` reinitialisation bugs.
  These three become explicit regression tests for PandaCo (docs/DESIGN.md §5).
- Local benchmark machine (this VM) only has xz 5.4.5 — fine for a first harness,
  but published comparisons must be against a locally built 5.8.5.

## Format compatibility notes (from xz docs, surfaced in search)
- liblzma restricts LZMA1 to lc+lp <= 4 and dictionary sizes to 2^n or 2^n + 2^(n-1);
  some valid SDK-created .lzma streams therefore cannot be decoded by xz.
  PandaCo will accept the full SDK range and document any stream xz cannot read.
- xz preset -6 = 8 MiB dictionary by default.

## LZMA specification (added by Benjamin, 30 Dec 2026)
- Source: https://www.7-zip.org/a/lzma-specification.7z — 12,888 bytes
- SHA-256: `4529aca392d6b9598f72086e7d136b1e05d2863bf7a757836d3fd4f49e623b58`
- Contents: `lzma-specification.txt`, reference decoder `LzmaSpec.cpp`, and
  example streams in `examples/` — good vectors (a.lzma, a_eos.lzma,
  a_eos_and_size.lzma, a_lp1_lc2_pb1.lzma) and bad vectors (bad_corrupted,
  bad_eos_incorrect_size, bad_incorrect_size). These are our first decoder
  conformance tests: good ones must decode to a.txt, bad ones must be rejected.
- Verified with the baseline build: a.lzma decodes byte-exact to a.txt, and
  bad_corrupted.lzma is rejected.
