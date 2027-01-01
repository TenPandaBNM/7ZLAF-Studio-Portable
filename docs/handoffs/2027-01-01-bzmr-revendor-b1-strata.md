# Handover — re-vendor the B1-fixed libbamboozmr + restore shim encode cancel

Date: 2027-01-01 · Author: **Strata** · Repo: `F:\7ZLAF-Studio-Portable`
(working tree only — no commits, pushes, version bump, releases or GitHub
posts; the build cut is a separate later brief) · Brief:
`F:\Models\strata\brief-7zlaf-revendor-b1.md` (PandaBot for Benjamin).
Read-only reference: `F:\PandaCo-LZMA` (B1-fixed tree, suite 214/214,
handover `docs\handoffs\2027-01-01-bzmr-b1-fix-strata.md` there).
Gate evidence: `F:\Strata-Phase2\revendor-b1\`.

## 1. Result in one paragraph

The B1-fixed library is re-vendored into `third_party\pandaco-lzma\`: the
85 source-carrying snapshot files were hash-diffed against the current
`F:\PandaCo-LZMA` tree and **exactly one** differed — `src\bamboo.c`, the
B1 one-struct `BzmrProgress` fix and nothing else (no stop-and-report
condition fired); the fixed file was copied in and all **85/85 files
re-verified MATCH**. The shim's Phase 2 workaround (`eo.cancel = NULL`) is
gone: `src\xz_codec.cpp` now passes the live cancel pointer to
`pandaco_encode` (entry-check semantics unchanged), the header comment
documents the wiring, and a new 7ZLAF-side regression
`test_shim_encode_cancel()` (never-set flag ⇒ OK + byte-identical output,
pre-set flag ⇒ CANCELLED, mid-encode background-thread flip ⇒ CANCELLED,
decode guard) runs inside `test_lib7zlaf`. Every gate re-run in the
integrated tree on the clean-configure `build-gate` build: **build 296/296
0 errors / zero warnings from 7ZLAF or bamboozmr/SDK sources, CTest 5/5,
self-test 3/3, UI pytest 12/12, parity 63/64 (1 numpy skip — exact b2
baseline), legacy kit 10/10 byte-identical, v8 roundtrip byte-identical
with the PandaCo-CLI payload cross-check, symbol audit zero `lzma_*`
API/linkage**, and the new shim cancel test passing inside the suite.

## 2. Job 1 — re-vendor

### 2.1 Delta (hash-diff before the copy)

Method: SHA-256 of every file under `third_party\pandaco-lzma\` (85 files;
`VENDORED.md` is the only local-only file) vs `F:\PandaCo-LZMA\<same
relative path>` — lane A's method. Pre-copy table:
`F:\Strata-Phase2\revendor-b1\hash-verify-pre.csv`.

**Result: 84 MATCH / 1 DIFFER / 0 missing-in-source.** The single differing
file is exactly the B1 fix:

| File | Old snapshot SHA-256 | New SHA-256 |
|---|---|---|
| `src\bamboo.c` | `32EF5540CC7F7E9C22DB0007B3D10C10248842286FC352A46B1D4FD486400877` | `1DA3C26832AB89F9C11C41E45CA4F7FD45A7D0BD92D95238C4E80ADA00818A8F` |

Content diff of the two `bamboo.c` versions = precisely the B1 fix: the
`BzmrProgress` typedef becomes `{ ICompressProgress vt; volatile int
*cancel; }` (vtable first), the second stack struct (`prog_vt`) is gone,
and the wiring passes `&prog.vt` with `prog.cancel = p.cancel`. No other
library file changed → **no stop-and-report condition**.

Snapshot note: the library-side test file `tests\bzmr_tests.c` (+ new t22)
is **not** carried by the snapshot — `tests/` was excluded at seed time
(VENDORED.md "Excluded at seed time"); the existing prune was followed
unchanged, so the 86-file set is the same 86 files.

### 2.2 Copy + re-verify

`F:\PandaCo-LZMA\src\bamboo.c` → `third_party\pandaco-lzma\src\bamboo.c`;
post-copy re-hash of all 85 files: **85/85 MATCH**
(`F:\Strata-Phase2\revendor-b1\hash-verify.csv`, full table).

### 2.3 VENDORED.md

`third_party\pandaco-lzma\VENDORED.md` updated: source-tree state now
"Phase 1 + dst_cap fix + **B1 encode-cancel fix**, suite **214/214**
(22 cases incl. t22)"; snapshot date **2027-01-01**; hash-verification
statement updated to the 85/85 post-re-vendor table (original 179/179
seed figure retained); new **"Re-vendor delta (2026-12-31 → 2027-01-01)"**
section recording the single-file delta, the fix summary, the new SHA-256
and the evidence pointers. The B1-fix handover is referenced but **not
copied** into the snapshot `docs\` (prune rule: don't change what the
snapshot includes).

## 3. Job 2 — shim encode cancel

### 3.1 `src\xz_codec.cpp` (3 edits)

1. **Header comment, lines 44–56** — the `cancel ->` mapping paragraph:
   the B1 workaround text is replaced; cancel is now documented as wired on
   **both** sides (decode `dop.cancel` inline; encode `eo.cancel =
   cancel_flag` with the entry check kept as the fast path), citing the
   library fix, the re-vendor date and both tests (library t22 +
   `test_shim_encode_cancel`).
2. **Lines 188–190** — entry-cancel-check comment: no longer "no pandaco
   equivalent until blocker B1 is fixed"; now "fast path preserving the old
   pre-encode cancel semantics; mid-encode cooperative cancel is the
   library's job via `eo.cancel`". Semantics unchanged.
3. **Lines 220–228** — the workaround block and `eo.cancel = nullptr;`
   replaced by the wiring comment + **`eo.cancel = cancel_flag;`**.

Decode side: untouched (`dop.cancel` was never broken).

### 3.2 New regression test — `tests\cpp\test_lib7zlaf.cpp`

`test_shim_encode_cancel()` at **lines 2699–2790**, registered in `main`
at **line 2794** (after `test_v8_cutover_and_legacy_xz`). Four groups,
12 CHECKs, all through the shim (`zlaf::xz_compress_bounded` /
`zlaf::xz_decompress`):

1. **Never-set flag** (256 KiB deterministic content): encode OK (the path
   B1 killed), output **byte-identical** to the `cancel=NULL` encode, flag
   still 0 after the call;
2. **Decode guard**: `xz_decompress` with `dop.cancel=&0` never-set →
   byte-identical PCM, flag untouched;
3. **Pre-set flag**: `ZLAF_ERR_CANCELLED` (entry check), dst cleared —
   the CANCELLED mapping, not success;
4. **Mid-encode flip** (t22 method, honestly at the shim level): 16 MiB of
   incompressible LCG data (preset 6, nice_len 64, dict 16 MiB), a
   background thread flips the flag 20 ms in → `ZLAF_ERR_CANCELLED`, never
   OK, flipper confirmed to have run, dst cleared.

**Result: PASS** inside the CTest `test_lib7zlaf` run (suite exit 0,
`gate-testlib.out`/`.err`) and in a standalone re-run of the built exe
(exit 0). Mid-encode coverage was practical at the shim level (t22's
incompressible-content method carried over directly) — the brief's
pre-set-only fallback was not needed.

## 4. Gates (integrated tree, real output)

All against the clean-configure `build-gate` tree (fresh `rm -rf build-gate`
+ configure, `-DCMAKE_BUILD_TYPE=Release -DZLAF_STUDIO_UI=slint
-DSLINT_FEATURE_SYSTEM_TESTING=ON`, deps via `-DFETCHCONTENT_SOURCE_DIR_*`;
lane D traps applied). Logs in `F:\Strata-Phase2\revendor-b1\`.

| # | Gate | Result |
|---|---|---|
| 1 | Clean-configure MSVC Release build | **exit 0, 296/296 steps, 0 errors**. 158,214 log lines; every warning source is Windows-SDK/Slint-generated (`slint_color.h`, `slint_internal*.h`, `slint_image_internal.h`, generated code, C4244/C4060/C4267/C4458); **zero warning lines from `src\`, `include\`, `tests\`, `apps\` or `third_party\pandaco-lzma\`** (filter-verified). The new `bamboo.c` compiled at step [2/296]. `gate-configure.log`, `gate-cleanbuild.log`. |
| 2a | CTest | **5/5** — "100% tests passed, 0 tests failed out of 5", 13.35 s. `gate-ctest.log`. |
| 2b | Self-test | **3/3** — `Start-Process -Wait` ×3, exit 0 each, "self-test passed" in stdout each run. `gate-selftest-{1,2,3}.{out,err}`. |
| 2c | UI pytest | **12/12** — "12 passed", 30.75 s (`ui-tests\.venv`). `gate-ui-pytest.log`. |
| 2d | Parity | **63/64** — "63 passed, 1 skipped", skip = numpy (`test_native_c_major.py`) — **exact b2 baseline** (`laneD\.venv-verify`). `gate-parity.log`. |
| 3 | Legacy decode kit (lane D 10 containers) | **10/10** — every container decode rc=0, `verify --json` bit_exact:true, and every decoded WAV sha256 == the baseline manifest hash (11 WAVs incl. the v7-mixed `--split` pair; hashes verified directly against `laneD\refs\legacy\SHA256MANIFEST.txt`). `gate-legacy\results.txt`, `gate-legacy\*.wav`. |
| 4 | v8 roundtrip + PandaCo CLI cross-check | Encode laneD tone → `7ZLAF\x08` "(Single, 1 track, 3 chunks)"; decode sha256 `23809e06…540b70` == baseline tone hash; `verify --json` bit_exact:true + `container_version:8`. BZMR payloads extracted by magic scan (offsets 80 / 40471 / 88896) → **`pandaco.exe -t` all three rc=0**: payload0 66,243 B `{"format":"bzmr","in":66243,"out":66243}` (the exact Phase 2 gate-7 cross-check), payload1 48,409 B in=48,409/out=66,981, payload2 2,183 B in=out=2,183. `gate-v8\`. |
| 5 | Symbol audit | **Zero `lzma_*` API/linkage.** Raw-byte regex (Phase 2 gate 9 method) + context classification: CLI 1 hit (licence prose "third_party/pandaco-lzma"); core.dll 2 (same prose + the retained `zlaf_lzma_version_string` export name); Studio 5 (2× licence filename `lzma-sdk-26.07-PUBLIC-DOMAIN.txt`, 2× historical changelog prose "liblzma 5.8.5 security pin" / "0BSD liblzma", 1× the API-name import); test_lib7zlaf 2 (B's gate-test string + prose) — **identical classification to Phase 2 gate 9**. dumpbin control on `build-gate\7zlaf_static.lib`: **0 `lzma_*`, 6 `pandaco_*`**. `symbol-audit.txt`. (NDK .so not rebuilt — no NDK gate in this brief; the existing `build-ndk-arm64` .so predates the re-vendor and is unchanged library-side except bamboo.c, which adds no symbols.) |
| 6 | New shim cancel test | **PASS** inside the suite runs above (CTest test_lib7zlaf + standalone exit 0) — called out per the brief. §3.2. |

## 5. Files touched (working tree)

| File | Change |
|---|---|
| `third_party\pandaco-lzma\src\bamboo.c` | re-vendored from `F:\PandaCo-LZMA` (B1 fix; new SHA-256 §2.1) |
| `third_party\pandaco-lzma\VENDORED.md` | snapshot state 214/214, date 2027-01-01, re-vendor delta section |
| `src\xz_codec.cpp` | encode cancel wired (`eo.cancel = cancel_flag`), header + entry-check comments (§3.1) |
| `tests\cpp\test_lib7zlaf.cpp` | `test_shim_encode_cancel()` + main registration (§3.2) |

Nothing else in the repo tree was modified. `F:\PandaCo-LZMA` read-only
(its `build\pandaco.exe` was only executed). No commits anywhere.

## 6. Found but not fixed

1. **v8 chunk-prefix length field vs chunk-table `comp`** (observed while
   doing the gate-4 payload extraction; container-format nuance, not a
   defect found in this job): each chunk payload is preceded by a 16-byte
   `ZCK\x06 …` prefix whose u32 (offset +12) is the **unpacked** size
   (66,243 / 66,981 / 2,183), while the chunk table's `compressed_bytes`
   (40,391 / 48,425 / 1,951) is a different bound — the actual BZMR stream
   for chunk 1 ends at 48,409 B (region size), between the two. `pandaco
   -t` confirms: 48,409/48,425 B parse clean, 48,405 B is FORMAT_ERROR.
   Phase 2's cross-check used the same magic-scan method and hit the same
   layout (offsets 80/40471/88896 recorded there); nothing in the readers
   misbehaves (decode is bit-exact). Recorded for whoever documents the
   wire format; no change made.
2. **`gate-legacy.ps1` first-draft comparison bug** (evidence tooling,
   not product): the script's inline hash-match leg reported False for
   the 9 plain cases while the hashes on disk were in fact identical to
   the manifest; re-verified all 11 decoded WAVs directly (all MATCH,
   §4 gate 3). The decoded files and manifests are the authority.
3. **cmd `&&`/`||` chain quirk** (evidence tooling): the combined
   configure+build one-liner ran configure only; the build was run as a
   second command. Both logs are complete.
4. Pre-existing items from Phase 2 §9 (plain-folder encode I/O failure,
   packaging liblzma references, `--v7` flag name, `zlaf_lzma_version_string`
   API name, no host clang, etc.): **all still open by design** — out of
   scope here.

## 7. Evidence index (`F:\Strata-Phase2\revendor-b1\`)

| File | Content |
|---|---|
| `hash-verify-pre.csv` | 85-row pre-copy diff (84 MATCH / 1 DIFFER = bamboo.c) |
| `hash-verify.csv` | 85-row post-copy verification (85/85 MATCH) |
| `gate-configure.log` / `gate-cleanbuild.log` | clean configure + 296/296 build |
| `gate-ctest.log` | CTest 5/5 |
| `gate-selftest-{1,2,3}.{out,err}` | self-test ×3 |
| `gate-testlib.out` / `.err` | standalone test_lib7zlaf run (incl. the new cancel test) |
| `gate-ui-pytest.log` / `gate-parity.log` | UI 12/12, parity 63/64 |
| `gate-legacy.ps1` / `gate-legacy\results.txt` / `gate-legacy\*.wav` | legacy kit re-run + decoded WAVs |
| `gate-v8\` | v8rt.7zlaf, v8rt.wav, tone.wav, payload0/1/2.bzmr |
| `symbol-audit.txt` | raw-byte regex + context classification, 4 binaries |

## 8. Reproduction

```
Remove-Item -Recurse -Force build-gate
cmd /c "F:\BuildTools\VC\Auxiliary\Build\vcvars64.bat && cd /d F:\7ZLAF-Studio-Portable
  && F:\cmake\bin\cmake.exe -G Ninja -B build-gate -DCMAKE_BUILD_TYPE=Release -DZLAF_STUDIO_UI=slint
     -DSLINT_FEATURE_SYSTEM_TESTING=ON
     -DFETCHCONTENT_SOURCE_DIR_SLINT=…/build-slint/_deps/slint-src
     -DFETCHCONTENT_SOURCE_DIR_CORROSION=…/build-slint/_deps/corrosion-src
     -DFETCHCONTENT_SOURCE_DIR_XIPH_OPUS=…/build-slint/_deps/xiph_opus-src
  && F:\cmake\bin\cmake.exe --build build-gate -j 8"
F:\cmake\bin\ctest.exe --test-dir build-gate                                  :: 5/5
Start-Process build-gate\7ZLAF-Studio.exe -ArgumentList '--self-test' -Wait   :: x3
ui-tests\.venv\Scripts\python.exe -m pytest ui-tests                          :: 12/12
F:\Strata-Phase2\laneD\.venv-verify\Scripts\python.exe -m pytest tests\parity :: 63/64 (1 skip)
F:\Strata-Phase2\revendor-b1\gate-legacy.ps1                                  :: 10/10
build-gate\7zlaf-cli.exe encode tone.wav v8rt.7zlaf --single-file -f          :: v8 roundtrip
F:\PandaCo-LZMA\build\pandaco.exe -t payload0.bzmr --json                     :: cross-check
```

*Working tree only — no commits were made anywhere.*