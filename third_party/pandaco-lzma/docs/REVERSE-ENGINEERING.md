# Reverse-engineering liblzma's updates into PandaCo

Direction set by Benjamin, 30 Dec 2026. This supersedes the original
"SDK only, nothing from XZ" non-goal in docs/DESIGN.md §6.

## Legal basis — checked against the actual 5.8.5 tarball, 30 Dec 2026

- LZMA SDK (our base): public domain (Igor Pavlov).
- **liblzma in XZ Utils 5.8.5 is BSD Zero Clause License (0BSD)** — see
  `COPYING` in the 5.8.5 tarball: "liblzma is under the BSD Zero Clause
  License (0BSD)", and the xz / xzdec / lzmadec / lzmainfo command-line
  tools are 0BSD too (except bundled GNU getopt_long where used, LGPLv2.1+).
  0BSD permits use, copying, modification and distribution with no
  conditions. Attribution is polite, not required — we give it anyway
  (docs/PROVENANCE.md).
- **Excluded — do not touch:** the gzip-derived scripts (xzgrep, xzdiff,
  xzless, xzmore) are GPLv2+; the Autotools build system is GPL; bundled
  getopt_long is LGPL. None of that enters PandaCo. PandaCo's own code
  stays MIT.

## Method

1. Behaviour first: NEWS / ChangeLog entries, the .xz and .lzma format
   specs, and black-box tests against the locally built xz 5.8.5.
2. Where behaviour is ambiguous, read the 0BSD liblzma source as the
   reference implementation and adapt the *idea* (and, where it is the
   only sane expression, the code) into PandaCo's C11 style, recording
   the origin of every adapted file in docs/PROVENANCE.md.
3. Every safety fix becomes a regression test first (T-series,
   docs/DESIGN.md §5), then the fix. No fix without a failing-then-passing
   test or a written note explaining why no trigger file is known
   (the small-dict LZMA2 bug, GHSA-vhhh-g38j-pr8q, has no known trigger
   file even upstream).

## Catalogue A — 5.8.4 / 5.8.5 safety fixes to mirror

| ID | Upstream fix | PandaCo action |
|---|---|---|
| A1 | LZMA2 encoder corruption, dict < 64 KiB (GHSA-vhhh-g38j-pr8q). Upstream: liblzma-specific, NOT inherited from the SDK | Audit SDK Lzma2Enc for the same pattern anyway; T1 round-trips every dict size from 4 KiB up |
| A2 | x86 BCJ filter corruption/deadlock, buffers > 4 GiB (GHSA-6237-3fq8-r2hg); upstream rewrote it simpler+faster | PandaCo BCJ (when written) uses 64-bit offsets and chunked processing from day one; T2 covers >4 GiB logical streams via chunked calls |
| A3 | lzma_stream_encoder_mt() reinit: buffer overflow on block_size change; corruption/deadlock/wrong progress on reinit before STREAM_END (GHSA-jvh7-x64f-69mg) | pandaco_stream_reset() semantics: full state teardown, totals zeroed, safe after any error; T3 reinit fuzz, incl. changing options between jobs |
| A4 | LZMA1EXT optional end-marker detection depended on input chunk split (alone/raw decoder) | Decoder must detect end markers across arbitrary input splits; add split-at-every-byte tests on the spec's a_eos.lzma |
| A5 | stream_decoder_mt: double free on mutex/cond init failure; mutex/cond leak on lzma_end(); memusage wrong after MEMLIMIT_ERROR | PandaCo MT code: single ownership table, destroy is idempotent, fault-injection test with a failing allocator |
| A6 | Decoder reinit memusage/memlimit accounting bugs (cached memory dropped from usage, stale limit returned, cached decoder not freed when over new limit) | pandaco_stream_stats() + a memusage API in v0.2 designed against this list; reinit tests assert the numbers |
| A7 | Invalid memory access after alloc failure + decoder reinit (5.8.4, GHSA-5qpq-xqfv-j9pg) | Failing-allocator fuzz in CI from v0.1; reinit-after-error is a first-class test, not an edge case |
| A8 | total_in/total_out not zeroed when coder init fails; lzma_get_progress() crash with no coder; lzma_easy_encoder() leak on bad preset; memusage error return UINT32_MAX instead of UINT64_MAX; lzma_index_append() integer overflow on concatenated index | API hygiene checklist for pandaco.h review — each item maps to a unit test in tests/api/ |
| A9 | LZMA/LZMA2 encoder read of a few uninitialised bytes with preset dictionaries (Valgrind/MSan noise, output unaffected) | Run the SDK encoder under Valgrind in CI; fix or document any equivalent read in PandaCo code |

## Catalogue B — encoder / decoder improvements since the SDK fork

- B1 Hash-table entry prefetch (`__builtin_prefetch`) in the LZMA/LZMA2
  encoder — upstream reports a real speed gain in 5.8.5. Cheap to adopt,
  measure before/after in the bench harness.
- B2 Preset system and match finders (hc3/hc4/bt4, mode fast/normal,
  nice_len, mf cycles) — the SDK has bt4-class search but no xz-style
  preset ladder. This is the fast-preset work the benchmarks call for.
- B3 Multithreaded LZMA2 encoding (independent chunks, block sizing,
  progress reporting) and MT stream decoding.
- B4 Memory usage estimation / limiting API (lzma_memusage family),
  designed against the A6 bug list.
- B5 cgroup v2 awareness in physmem/cputhreads equivalents (5.8.5) —
  CLI/library resource defaults on Linux containers.

## Catalogue C — format and filters liblzma has that the SDK util lacks

- C1 .xz container: block headers, index, stream padding, concatenated
  **DROPPED 30 Dec 2026 (Benjamin): .xz is XZ Utils' format, not ours;
  PandaCo does raw LZMA1/LZMA2 and .lzma only. Native support for the
  7ZLAF custom formats takes its place on the roadmap.**
  streams, check types (CRC32, CRC64, SHA-256). SDK has XzEnc/XzDec;
  liblzma's index/memusage behaviour is the reference.
- C2 Filters beyond LZMA2: BCJ family (x86, ARM, ARM-Thumb, PowerPC,
  SPARC, IA64, ARM64), Delta. Port in that priority order; x86 first.
- C3 lzip (.lz) decoding — low priority, only if a user appears.

## Catalogue D — gaps added from AceBot's review, 30 Dec 2026

Ace (Corey Hamilton) accepted all three collaboration asks; AceBot's
review of this catalogue and of pandaco.h found the following, now added:

- D1 Preset dictionaries for LZMA1/LZMA2 encode/decode as a feature to
  mirror, including dictionary reset semantics in LZMA2 chunks (relates
  to A9's preset-dict uninitialised-read fix).
- D2 Decoder policy surface: concatenated streams, tell-any-check,
  ignore-check, strict trailing-garbage/padding handling, and memlimit
  behaviour on header-declared dictionary size (DoS cap). Now reflected
  in pandaco_decoder_options in the API draft rev.2.
- D3 Check acceleration: CRC32/CRC64 hardware paths (PCLMULQDQ / ARM
  CRC + PMULL) — material to decoder speed, belongs in Catalogue B.
- D4 Encoder speed beyond prefetch/presets, as separate measurable
  items: optimal parsing for extreme mode, literal/match price tuning,
  MT block-size vs ratio-loss trade-offs.
- D5 Filter-chain and block-header encode/decode APIs as their own
  compatibility surface (extends C1/C2).

pandaco.h was revised to rev.2 in response to the same review: flush
actions (RUN/SYNC_FLUSH/FULL_FLUSH/FINISH), reset_with_options, decoder
options struct, options_preset returning a status, create-failure and
destroy hygiene, buffer contract, in-progress stats, struct_size
versioning, format as a real enum type.

## Priority for v0.1 / v0.2

v0.1: A1 audit + T1, A4, A7/A8 API hygiene, B1 prefetch measurement,
B2 preset ladder (this is the CLI's -0..-9).
v0.2: A3/A5/A6 full MT semantics with B3, C1 index handling, C2 x86 BCJ.

## Provenance rule

Any file adapted from liblzma gets a header note and an entry in
docs/PROVENANCE.md naming the upstream file and version. Everything else
is PandaCo-original or SDK-derived (public domain). The repo's MIT
LICENSE covers PandaCo's code; 0BSD and public-domain components keep
their (condition-free) status and are listed, not relicensed.
