# VENDORED — third_party/pandaco-lzma

Vendored snapshot of **libbamboozmr** (PandaCo) + its vendored LZMA SDK,
consumed by 7ZLAF Studio as the liblzma replacement (Phase 2, brief
`brief-pandaco-phase2.md`, 31 Dec 2026; **re-vendored 1 Jan 2027** for the
blocker-B1 fix — see "Re-vendor delta" below).

## Source tree state

- Source: `F:\PandaCo-LZMA` — the CURRENT tree at snapshot time: Phase 1
  (BZMR + XZ decode-only, rev.3 API, gates G1–G10) **plus the dst_cap fix**
  and doc pass **plus the B1 encode-cancel fix** (`src/bamboo.c` one-struct
  `BzmrProgress` wiring); test suite **214/214** (22 cases, incl. t22
  encode-cancel). Handovers:
  `docs/handoffs/2026-12-31-bzmr-phase1-strata.md` (copy kept in `docs/`),
  `docs/handoffs/2026-12-31-bzmr-dstcap-fix-strata.md`,
  `docs/handoffs/2027-01-01-bzmr-b1-fix-strata.md`.
- Snapshot date: **2027-01-01** (re-vendor of the 2026-12-31 snapshot).
- Hash verification: every file in the snapshot was SHA-256 compared against
  the corresponding file in `F:\PandaCo-LZMA` (same relative path):
  **85/85 MATCH** post-re-vendor (full table:
  `F:\Strata-Phase2\revendor-b1\hash-verify.csv`; VENDORED.md is the only
  local-only file). Original seed: **179/179 MATCH** pre-prune (lane-A
  evidence `hash-verify.csv`). Pruning/copying modified no file content
  beyond the source files themselves. The 2027-01-01 SDK patch re-verification
  (**85/85 MATCH** after the copy:
  `F:\Strata-Phase2\lzmaenc-ub-fix\hash-verify.csv`) is the current state.

## Re-vendor delta (2026-12-31 → 2027-01-01)

Refreshed from the current `F:\PandaCo-LZMA` with the same prune rules (the
86-file set is unchanged; `tests/` was excluded at seed time, so the
library-side test file `tests/bzmr_tests.c` + its new t22 case are NOT in
the snapshot). Hash-diff of all 85 source-carrying files against the old
snapshot showed **exactly one** changed file:

- `src/bamboo.c` — the B1 fix: `BzmrProgress` is now a single struct with
  the `ICompressProgress` vtable as its first member (plus the cancel
  pointer), so the SDK's cast-back of the progress pointer reads the real
  cancel flag instead of the callback's own function pointer. Non-NULL
  `eo.cancel` now works: never-set flag ⇒ OK, set flag ⇒ CANCELLED
  (library suite t22; 7ZLAF-side regression in
  `tests/cpp/test_lib7zlaf.cpp::test_shim_encode_cancel`).
  New SHA-256: `1DA3C26832AB89F9C11C41E45CA4F7FD45A7D0BD92D95238C4E80ADA00818A8F`.

No other library, header, doc or SDK file changed (evidence:
`hash-verify-pre.csv` in the same directory — 84 MATCH / 1 DIFFER before
the copy; 85/85 MATCH after).

## Local SDK patch (2027-01-01 — UBSan alignment, `vendor/lzma-sdk-26.07/C/LzmaEnc.c`)

The b3 Container CI failure (7ZLAF run 53139729489, ASan+UBSan job,
`halt_on_error=1`): every test binary aborted on a UBSan misaligned
`UInt32` store at `LzmaEnc.c:3090` (`LzmaEnc_WriteProperties`, reached
via `pandaco_encode`). `SetUi32(props + 1, v)` expands to a direct store
under `MY_CPU_LE_UNALIGN` and `props + 1` is unaligned by construction —
benign on x86-64, genuine UB, sanitizer-flagged.

**The patch (applied in `F:\PandaCo-LZMA` first, then re-vendored here —
the two files are byte-identical, hash-verified 85/85):** the single
`SetUi32(props + 1, v)` replaced by `memcpy(props + 1, &v, sizeof(v));`
with an explanatory comment (identical little-endian bytes, unaligned-safe;
`string.h` already included). This is the **only** SDK edit in the
snapshot — no other SDK file, no suppressions, no workflow changes.

- Pre-patch SHA-256: `DB9C2D44B7B4C773B6954D5DC7FE0C67C3E4E472E8381A4536FFD3FD486291DA`
- Post-patch SHA-256: `9BEB4E6D3BE9E339D0DDE6017F6CED9D17DAD449212C71D55E7E3FC998580B91`
- Byte-identity proof (PandaCo tree): pre- and post-patch `pandaco -z`
  encodes of the fixed 262,144 B input produce the **same output SHA-256**
  (`71e1e0fd…32ba7`, 262,206 B); suite 214/214; fuzz 40,420 decodes / 0
  fails / unchanged histogram; clean rebuild 64/64, 0 warnings.
  PandaCo handover: `docs/handoffs/2027-01-01-lzmaenc-ub-fix-strata.md`
  (that repo). 7ZLAF side:
  `docs/handoffs/2027-01-01-lzmaenc-ub-fix-7zlaf.md`.

## What was copied (pre-prune: 179 files)

From `F:\PandaCo-LZMA`:

| Tree | Files | Why |
|---|---|---|
| `include/pandaco/pandaco.h` | 1 | Public rev.3 API. |
| `src/` | 6 | `bamboo.c`, `bzmr_alloc.c`, `bzmr_internal.h` (library); `pandaco.c`, `cli_theme.h`, `logo_ascii.h` (PandaCo CLI, kept for tree honesty — **not compiled by 7ZLAF**). |
| `vendor/lzma-sdk-26.07/{C,Asm,DOC}` | 151 | Pre-seeded by the lead; pruned as below. |
| `docs/` | 18 | PandaCo design/spec/handover docs (provenance). |
| `LICENSE`, `README.md` | 2 | PandaCo MIT licence; project README. |

Excluded at seed time (never copied): `vendor/lzma-sdk-26.07/{bin,CPP,CS,Java}`,
top-level `assets/`, `bench/`, `build/`, `scripts/`, `tests/`, `tmp/`,
`CMakeLists.txt`, `Makefile`, `.gitignore`, `build_cfg.log`.

## Final content (post-prune: 86 files incl. this file)

| Path | Files | Content |
|---|---|---|
| `include/pandaco/pandaco.h` | 1 | unchanged |
| `src/` | 6 | unchanged |
| `docs/` | 18 | unchanged |
| `LICENSE`, `README.md`, `VENDORED.md` | 3 | |
| `vendor/lzma-sdk-26.07/C/` | 49 | **exactly** the 25 `.c` files PandaCo's `CMakeLists.txt` names, plus their transitive `#include "…"` closure (24 `.h`). Closure computed programmatically from the named sources + `bamboo.c`/`bzmr_alloc.c` includes (evidence: `sdk-include-closure.txt`). |
| `vendor/lzma-sdk-26.07/DOC/` | 8 | SDK documentation kept as provenance (no build impact); `DOC/lzma-sdk.txt` §LICENSE carries the public-domain notice. |

### SDK `.c` files named by PandaCo's CMake (all kept, 25)

`Alloc.c CpuArch.c Threads.c LzmaEnc.c LzmaDec.c LzFind.c LzFindMt.c
LzFindOpt.c Lzma2Enc.c Lzma2Dec.c Delta.c Xz.c XzDec.c Bra.c Bra86.c
MtDec.c MtCoder.c 7zBuf2.c 7zStream.c Sha256.c Sha256Opt.c 7zCrc.c
7zCrcOpt.c XzCrc64.c XzCrc64Opt.c`

### Pruned (94 files, all verified byte-identical to source pre-deletion)

- **`Asm/` (11 files)** — PandaCo's CMake names **no** assembly files on any
  platform; every optimised path goes through the portable `*Opt.c` shims
  (`LzFindOpt.c`, `Sha256Opt.c`, `7zCrcOpt.c`, `XzCrc64Opt.c`). This also
  removes `Asm/arm64/LzmaDecOpt.S`, the file carrying the
  `.section .note.GNU-stack,"",@progbits` note (line 1486) that would give
  an Android `.so` an executable-stack note (SELinux rejection). See
  REPORT.md §GNU-stack.
- **`C/Util/` (30 files)** — SDK example/util apps (7z, LzmaUtil, LzmaLib,
  SfxSetup) and their makefiles/resources.
- **`C/*.mak` (17), `C/7zVersion.rc` (1)** — SDK build scaffolding.
- **`C/` top-level non-closure `.c`/`.h` (35)** — e.g. `XzEnc.c`/`XzEnc.h`
  (XZ writing — decode-only by design, Phase 1 handover §4.1), `Bcj2*.c`,
  `Aes*.c`, `Lzma86*`, `LzmaLib*`, `Ppmd7*`, `7zArcIn.c`, `7zDec.c`,
  `7zFile.*`, `Sort.*`, `SwapBytes.*`, `DllSecur.*`, `Lzma2DecMt.*`,
  `BraIA64.c`. Nothing in the kept set includes them.

### Build integration

- Root: `cmake/BamboozmrVendored.cmake` → static `bamboozmr` target
  (`src/bamboo.c`, `src/bzmr_alloc.c` + the 25 SDK `.c`), replicating
  PandaCo's CMake defines/options (MSVC `_CRT_SECURE_NO_WARNINGS`; POSIX
  `_POSIX_C_SOURCE=200809L` + pthread/m), PIC on.
- Android: `android/app/src/main/cpp/CMakeLists.txt` compiles the same
  source set into a static `bamboozmr` (standalone project).

## Licence

- libbamboozmr + PandaCo code: **MIT** (Benjamin Nicholas Miller, PandaCo) —
  `LICENSE` here; copy at `third_party/licenses/libbamboozmr-MIT.txt`.
- LZMA SDK 26.07 (Igor Pavlov): **public domain** — notice at
  `third_party/licenses/lzma-sdk-26.07-PUBLIC-DOMAIN.txt`; authoritative
  text in `vendor/lzma-sdk-26.07/DOC/lzma-sdk.txt` §LICENSE.