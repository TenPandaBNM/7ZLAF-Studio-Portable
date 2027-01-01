# PandaCo LZMA — Design and "better than XZ" targets

No target counts as met until the bench harness reproduces it. Same machine,
same files, same dictionary, median of 5 runs.

## 1. Compression ratio
- Optimal-parsing encoder mode beyond SDK `LzmaEnc`: price-based parsing with
  full rep-match / short-rep cost modelling at high presets.
- Match finder: keep SDK bt4, add a radix / hash-chain hybrid for mid presets
  and a lazy-deep search for `-9e`-class presets.
- Larger effective dictionaries (up to 1.5 GiB like xz `--dict=1536MiB`, and
  test 4 GiB on 64-bit) with memory use reported honestly per preset.
- Per-block dictionary reset choice for LZMA2 chunks (solid vs independent)
  chosen by measured gain, not fixed policy.

## 2. Speed
- Encode: multithreaded LZMA2 — split into independent chunks across all cores
  (SDK MtCoder path audited, then replaced if scaling < 80% at 4 threads).
- Decode: multithreaded LZMA2 chunk decode (SDK has Lzma2DecMt — benchmark it first).
- Fast presets (-0..-2) must beat `xz -0` throughput by >= 20% at equal-or-better ratio.
- SIMD CRC32/CRC64 (SDK has opt asm/C paths — enable and verify, don't assume).

## 3. Compatibility
- Read/write: raw LZMA1, .lzma, LZMA2, and .xz containers (SDK XzEnc/XzDec base).
  *(Phase 1 state: read = BZMR + XZ decode-only; write = BZMR + classic
  .lzma/LZMA1 in the CLI. XZ writing is a legacy-envelope concern, Phase 2.)*
- Full SDK lc/lp/pb and dictionary range, including streams liblzma rejects.
- `pandaco --test` verifies .xz files made by xz, and xz must verify ours at
  matched settings — both directions in CI.

## 4. API and CLI
- **Library name: `libbamboozmr`** (30 Dec 2026 — bamboo + ooze +
  ZMR: the panda's food, Ace's slime, and the range coder, with a nod
  to "bamboozle". Picked by Ace from the full candidate list and
  agreed by Benjamin). Build target `bamboozmr`, producing
  `libbamboozmr.a` / `libbamboozmr.so` on POSIX and `bamboozmr.dll` /
  `bamboozmr.lib` on Windows; pkg-config file `libbamboozmr.pc`,
  CMake package `Bamboozmr`.
  The ZMR tail is deliberate and technically accurate: LZMA's entropy
  coder has always been a range encoder (range coding being the
  patent-free implementation of arithmetic coding) — there was never an
  official "LZMR" rename upstream, but our coder is a range coder and
  the name says so.
  The public header and C API prefix stay `pandaco` (`pandaco.h`,
  `pandaco_*`) — the library's file name and the API namespace are
  deliberately separate, as with liblzma's `lzma.h`.
- **Banner clause:** when the `pandaco` CLI starts interactively it
  prints the split-face logo as ASCII art (`src/logo_ascii.h`,
  generated from `assets/pandaco-logo.png`) before doing anything
  else. The art is high-detail ANSI colour: half-block cells (two
  pixels per character) with 256-colour escapes. Suppressed when
  stdout is not a TTY, when output is piped, or with `--no-banner`,
  so scripts and `--json` output stay clean.
- **CLI theme clause (Benjamin, 30 Dec 2026):** the CLI is themed
  the same way 7ZLAF's CLI is - the DOS shell look from
  `apps/cli/zlaf_cli.cpp`: white-on-blue full-screen shell,
  double-line box borders, yellow headings, cyan selection bar,
  grey status bar; help text with bold yellow headings and bold
  cyan group labels; colour only on a TTY, off with `NO_COLOR` or
  `TERM=dumb`, ASCII box fallbacks in non-UTF-8 locales. The
  palette lives in `src/cli_theme.h` so the v0.1 CLI is built on
  it from the first commit.
- Clean C11 streaming API in `include/pandaco/pandaco.h`: init once, no global
  state, explicit allocator, thread-safe per-stream, safe to re-initialise a
  stream (the exact thing liblzma's MT encoder got wrong in 5.8.5 notes).
- CLI parity with xz flags where sensible (`-z -d -t -k -c -T -l -v`),
  plus `--json` stats, proper `--help` per mode, errors to stderr, non-zero
  exit on bad input. (Lessons carried over from the 7ZLAF CLI #44 findings.)
- No silent ignoring of unknown flags or bad values.

## 5. Safety — regression tests named after the XZ 5.8.5 fixes
- T1: LZMA2 encode at every dictionary size from 4 KiB up, incl. <64 KiB,
  round-trip byte-exact (would catch GHSA-vhhh-g38j-pr8q class bugs).
- T2: BCJ x86 filter on crafted branch-dense inputs, single + multithreaded.
- T3: Re-initialise and reuse MT encoder/decoder streams 1,000x, fuzzed sizes.
- General: ASan/UBSan CI, fuzz harness on decoder from day one — decoders
  eat untrusted files, encoders mostly don't.

## 6. Presets (draft)
| Preset | Dict | Finder | Threads | Goal |
|---|---|---|---|---|
| -0 | 256 KiB | hc3 fast | 1 | beat xz -0 speed |
| -3 | 4 MiB | hc4 | auto | default sweet spot |
| -6 | 8 MiB | bt4 | auto | xz -6 parity setting, beat its ratio |
| -9e | 64-256 MiB | optimal parse | auto | max ratio, time is secondary |

## Non-goals for v0.1
- No new container format. Win on the existing formats first.
  *(Superseded for the 7ZLAF role: BZMR is the new container —
  Benjamin's decision, see the reconciliation section below.)*
- No GUI. CLI + library only.

## Direction change, 30 Dec 2026 (Benjamin)
- The repo goes **public** on GitHub (supersedes "keep it local until
  v0.1 benchmarks").
- liblzma's updates since the SDK fork are to be reverse-engineered into
  PandaCo — see docs/REVERSE-ENGINEERING.md. Legal basis checked the same
  day: liblzma in XZ 5.8.5 is 0BSD (condition-free); GPL/LGPL parts of
  XZ Utils stay excluded. Provenance is tracked in docs/PROVENANCE.md.

## Scope note, 30 Dec 2026 (Benjamin)
- **No .xz container support.** The .xz format is XZ Utils' format,
  not ours; PandaCo works on raw LZMA1/LZMA2 streams and .lzma.
  Catalogue item C1 in docs/REVERSE-ENGINEERING.md is dropped.
  *(Amended 31 Dec 2026: XZ is not written by any new code path, but it
  is not gone either — the Phase 1 decoder carries XZ **decode-only**
  compat so legacy 7ZLAF v5/v6 files stay readable with liblzma removed
  entirely. C1 returns in that reduced form; see the reconciliation
  section below.)*
- **Native support for the 7ZLAF custom formats is a goal** (later
  milestone, after the core engine): PandaCo is the compression
  engine in the same stable as 7ZLAF Studio, and its own formats
  come before anyone else's container.

## Phase 1 reconciliation, 31 Dec 2026 (Strata)

What the 30 Dec 2026 scope notes and drafts became after Phase 1
(gates G1–G10 in docs/FULL-USABILITY-CHECKLIST.md §12, all met):

- **Stream names settled** (docs/stream-names-table.md): **#2 BZMR** —
  the four-byte magic in the BZMR header; **#67 BamboozmrStream** —
  the display name, matching the library name exactly.
- **Container:** the native **BZMR** stream (magic `BZMR`, spec
  docs/BZMR-STREAM.md incl. the §17 worked example) is the encode
  format; **XZ is decode-only** (SDK XzDec-based) for legacy v5/v6.
  Encoding XZ in any new code path is a defect.
- **API:** pandaco.h **rev.3, one-shot** — `pandaco_encode` /
  `pandaco_decode` with struct_size forward-compat, budgeted
  allocator (per-call memlimit), output caps, cancel flag, and the
  9-code status table. The rev.2 streaming API (§4 below) is deferred:
  the 7ZLAF role compresses/decompresses whole blobs, one call each.
- **Presets:** the §6 draft table is implemented for 0–9
  (`kBzmrPresets`: dict 64 KiB–64 MiB, hc4/bt4 finders, fb 8–273,
  preset 6 default) with the auto-dict rule (next pow2 ≥ src_len,
  cap 1 GiB — the 7ZLAF rule). The `-9e`-class optimal parse and MT
  goals remain future work, as does §2's multithreaded LZMA2.
- **Safety (§5):** `bzmr_tests` (191 checks / 20 cases) and the
  `bzmr_fuzz` mutation target (40,420-decode sweep, 0 fails;
  libFuzzer-shaped entry included). ASan/UBSan CI and the MT
  re-init torture remain.
- **Evidence:** bench 4/4 pass bars — size within ±0.42% of liblzma,
  decode ×0.87–0.97 (faster, not just within 25%):
  bench/results/2026-12-31-phase1.{md,json}. Handover:
  docs/handoffs/2026-12-31-bzmr-phase1-strata.md.
