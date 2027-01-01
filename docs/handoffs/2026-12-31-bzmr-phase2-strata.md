# Handover — Phase 2: libbamboozmr (BZMR) wired into 7ZLAF Studio Portable

Date: 2026-12-31 → 2027-01-01 (job ran 18:58Z 31 Dec → ~06:00Z 1 Jan) ·
Author: **Strata** (lead; lanes A–D as sub-agents) · Brief:
`F:\Models\strata\brief-pandaco-phase2.md` (PandaBot, for Benjamin — Phase 2
approved) · Base tree: `F:\7ZLAF-Studio-Portable` @ `cb9efe3` (v0.0.7.0-b2) +
the pre-existing 74-file baseline dirt (recorded in
`F:\Strata-Phase2\baseline-status.txt`) · Library snapshot source:
`F:\PandaCo-LZMA` (CURRENT tree — Phase 1 + dst_cap fix, suite 202/202).
**Working tree only — no commits, no pushes, no releases, no GitHub posts.**

---

## 1. Result in one paragraph

Phase 2 is complete: **libbamboozmr replaces liblzma everywhere on the C/C++
side** of 7ZLAF Studio Portable. The library is vendored as a hash-verified
86-file snapshot at `third_party/pandaco-lzma/` (with VENDORED.md); a static
`bamboozmr` CMake target (root + Android) replaces the xz FetchContent/linkage
on every platform; `src/xz_codec.cpp` is now a thin pandaco rev.3 shim (same
`xz_*` signatures, every call site keeps compiling); **v8 is the only written
encode format** (wire magic `7ZLAF\x08`, BZMR payloads, CRC-64 trailer, optional
`pcm_sha256` manifest key) across the single-track encoder, the album container
writer, the v7 manifest path and every CLI/Studio surface; **v5/v6/v7 stay
readable** through the single `pandaco_decode` entry point (BZMR vs XZ dispatch
internally; legacy XZ via the SDK decode-only path); C liblzma is gone — the
symbol audit shows zero `lzma_*` API/linkage in every built binary (baselines:
CLI 1, Studio 7+, NDK .so 777 → now only licence/prose text, the retained
`zlaf_lzma_version_string` API name, and vendored-SDK internals). Every
headline gate was re-run by the lead in the integrated tree: clean-configure
MSVC build 0 errors (all warnings SDK/Slint-generated), CTest 5/5, self-test
3/3, UI pytest 12/12, parity 63/64 (1 skip — exact b2 baseline), legacy decode
10/10 byte-identical, v8 roundtrip byte-identical with the PandaCo-CLI
standalone cross-check, version-gate flips reported, NDK arm64 built with zero
liblzma. Run as a swarm: 4 parallel lanes in isolated trees + lead
reconciliation; lane B was harness-stopped twice and was finished by the lead
(recorded unedited in its lane report). **One library blocker** (B1: encode
cancel) is reported for Benjamin/PandaBot, unfixed in the library per the
brief, with the workaround (`eo.cancel = NULL`) wired.

## 2. Swarm composition

| Role | Sub-agent session id | Model |
|---|---|---|
| Lead (reconciliation, integrated gates, this handover, lane-B completion) | parent session | Qwen Qwen4-35B-A3B AD-Uncensored-Q8_0 (strata-local) |
| Lane A — Vendoring + build system | `f393bd6c-25a8-4e1c-b802-3ba3591d3011` | same |
| Lane B — Codec wiring + v8 cutover | `b92d380b-7f71-4e9e-b61a-7fc6bd9ffe28` | same |
| Lane C — CLI + Android + packaging | `a280baa3-cca1-4ef7-af8a-0b1e588facb0` | same |
| Lane D — Baseline + verification prep | `9b11a17e-70a1-42bd-892e-ca1d59b34db7` | same |

**Model-pool note (AGENTS.md standing rule):** `list_subagent_models` exposed
exactly **one** helper model on this box — `strata-local` /
`qwen4-35b-a3b-ad-uncensored-q8_0`. No Gemini pool and no Other-pool model was
exposed, so the pool-spreading rule had nothing to spread across; all five
sessions ran on the single exposed model, recorded here per the rule.

**Lane-tree layout:** `F:\Strata-Phase2\laneA|laneB|laneC|laneD` — robocopy
copies of the repo (build dirs, venvs, caches excluded; `.git` kept for diffs)
each pre-seeded with the 179-file pandaco snapshot from the current
`F:\PandaCo-LZMA` tree so B/C/D could build without waiting on lane A. File
ownership was disjoint per lane (A: third_party + CMake; B: src/include/tests-cpp;
C: apps/android/packaging/scripts/workflows/parity; D: read-only baseline).
Deviations from the brief's suggested lanes, with reasons: (a) lane D ran as
*baseline + verification prep* rather than post-integration verification — the
brief reserves the integrated re-run for the lead, so D produced the baseline
numbers, the legacy reference manifests and the verification kit instead;
(b) lanes A and C were each authorised a clearly-marked local shim of
`src/xz_codec.cpp` (their trees still had the old liblzma-consuming file until
B's wiring landed) — lane B's version won at reconciliation; (c) lane B was
stopped twice by the harness and was completed by the lead from its tree state
(full record: `laneB\REPORT.md` §1).

## 3. What was implemented

### 3.1 Lane A — vendoring + build system (`laneA\REPORT.md`)

- **Snapshot**: 179/179 files SHA-256-verified vs `F:\PandaCo-LZMA`
  (`evidence\hash-verify.csv`), pruned 179 → **86 files**: SDK `C\` reduced to
  exactly the 25 `.c` files PandaCo's CMake names + their transitive 24-header
  closure (computed programmatically, `evidence\sdk-include-closure.txt`);
  `Asm\`, `C\Util\`, makefiles, 35 non-closure files removed.
  **VENDORED.md** written inside `third_party\pandaco-lzma\` (source-tree state,
  contents, exclusions).
- **Build**: new `cmake\BamboozmrVendored.cmake` → static `bamboozmr` target
  (PIC on, C11, PandaCo-parity defines: MSVC `_CRT_SECURE_NO_WARNINGS`;
  POSIX `_POSIX_C_SOURCE=200809L` + pthread + m). Root CMakeLists lost the
  `ZLAF_USE_SYSTEM_LZMA` option, the `find_package(LibLZMA)` block, the xz
  FetchContent block and every `ZLAF_LZMA_INCLUDE_DIR`/link reference
  (7zlaf_static, 7zlaf_core, 3 test targets, fuzz target). Licences added:
  `third_party\licenses\libbamboozmr-MIT.txt` +
  `lzma-sdk-26.07-PUBLIC-DOMAIN.txt`, wired into the UNIX install list.
  No network for the codec anywhere (Flatpak-safe); disconnected configure
  proven (`-DFETCHCONTENT_FULLY_DISCONNECTED=ON`, zero fetches; opus
  self-disables with its designed warning — pre-existing).
- **Android**: `android\app\src\main\cpp\CMakeLists.txt` rewired from xz
  FetchContent to the same vendored sources/target.
- **GNU-stack answer (settled by construction)**: PandaCo's CMake names **no
  assembly on any platform** (every optimised path is a portable `*Opt.c`,
  verified pure C); the only GNU-stack note in the reference tree is
  `LzmaDecOpt.S:1486` itself; the prune removed `Asm\` **entirely** — the file
  is not merely unbuilt, it is gone from the snapshot. `-Wa,--noexecstack`
  noted in both CMakeLists as the fallback if assembly is ever enabled.
  Confirmed independently: lane C's NDK `.so` GNU_STACK = RW; lane D's
  baseline `.so` same.
- **Gates in-tree**: clean MSVC Release build 296/296, 0 errors, CTest 5/5;
  zero warnings from bamboozmr/SDK or 7ZLAF core (all 25.6k warning lines are
  pre-existing Slint/SDK noise); symbol audit 0 `lzma_*` across five binaries
  with lib-level positive controls (baseline `7zlaf_static.lib` carries 7
  `lzma_*` UNDEF externals; laneA's carries 4 `pandaco_*`).

### 3.2 Lane B — codec wiring + v8 cutover (`laneB\REPORT.md`, lead-completed)

14 files, +687/−223. `src/xz_codec.cpp` rewritten as the pandaco rev.3 shim
(§5 mapping); v8 emitted by the single-track encoder (`MAGIC_V8`), the album
container writer (`kV8Magic`, v6-identical 64-byte layout, BZMR chunk payloads)
and the v7 manifest path; readers accept v5/v6/v7 + v8 with the offset-8
album/single discriminator (`is_v8_album_layout`); `pcm_sha256` optional
manifest key (writer provides, validator tolerates absence, unpack/edit
carry-through); `budget.cpp` version string → `pandaco_version_string()`;
`license_notice.cpp` → libbamboozmr MIT + SDK public domain; tests: pandaco
version gate, v8 single/album roundtrips, version-flip checks, BZMR-magic
assertions (+266 lines test_lib7zlaf). Stop incident + seven forwarded items:
`laneB\REPORT.md`.

### 3.3 Lane C — CLI + Android + packaging (`laneC\REPORT.md`)

- **CLI**: zero direct lzma calls (routes via the src API + `popts.use_xz`);
  `version` never printed the lzma version (Studio only); ~30 help/menu/message
  strings relabelled to v8; nothing removed; `--v7` flag NAME kept (help text
  now v8/ZCK\x08 — rename to `--v8` left as an optional follow-up).
- **Studio**: `liblzma:` → `libbamboozmr:` (Slint + self-test marker, Qt
  banner), licence dialogs → the two new licence files (Qt array 9→10), win32
  text, v8-aware magic/version handling (`studio_album.cpp` 0x07||0x08 probe,
  `studio_track_readout.cpp` ver==8 + V8 generation branches + ZCK v8 label).
- **Android**: `zlaf_v7_jni.cpp` needed **no change** (zero lzma refs);
  Kotlin inventory: decode-only cluster (SevenZlafDecoder, ArtworkDecoder,
  ZckV6ChunkDecoder, …) + **exactly one Kotlin encode path** —
  `SevenZlafV5TagWriter.xzCompressLowHeap` (XZOutputStream LZMA2 preset 3),
  which writes fresh 7ZART artwork into *existing legacy v5 files* (audio
  copied verbatim): the "legacy-envelope XZ writer" Phase 1 §4.1 predicted.
  **Stays**, with `org.tukaani:xz` — libbamboozmr writes no XZ by design and
  no v8 file ever comes from it. Licence texts updated.
- **Packaging/scripts/workflows/docs**: flatpak xz git module removed +
  `ZLAF_USE_SYSTEM_LZMA=OFF` flag out; `liblzma-dev` apt ×4 out;
  `-DXZ_SANDBOX=no` ×2 out; `scripts/build.py`'s whole xz FetchContent
  cache/purge machinery removed; licence lists repointed everywhere;
  NOTICE/README/WINDOWS_BUILD/HOW_IT_WORKS/INSTALLERS/licensing docs updated;
  hit-by-hit disposition in `REPORT.md` §4. `liblzma-COPYING.0BSD.txt` kept on
  disk (zero references remain).
- **Gates**: desktop Release 116/116, CTest 4/4 (GUI-off configure); NDK all
  **4 ABIs** built (lane-C shim CMakeLists, kept outside `android/` to avoid
  racing lane A's file): zero liblzma raw-byte matches in every `.so`
  (baseline 777 → 0), DT_NEEDED = libc/libm/libdl/liblog only; parity 60/3/1
  with all 3 fails = its v8 assertions waiting on B's cutover (flipped green
  at reconciliation). Not verified: gradle/AGP end-to-end (no gradlew.bat),
  APK, device, NDK 30.

### 3.4 Lane D — baseline + verification (`laneD\REPORT.md`)

- Clean MSVC Release baseline build of the pristine tree (351/351; 25,595
  warning lines, ALL Slint-generated/SDK, zero from 7ZLAF sources).
- **Baseline gates reproduced exactly**: CTest 5/5, self-test 3/3, UI pytest
  12/12, parity 63/64 (skip = `test_native_c_major.py:284` numpy) — zero
  deltas vs the b2 claims.
- **Legacy reference kit** (`refs\legacy\`): inventory by magic (4 real v5,
  2 real v7, **no real v6 anywhere in the tree** — constructed one with the
  baseline CLI, plus v5/v5x/v7 from a deterministic WAV); 10 containers
  decoded + `verify --json` bit_exact on the baseline build; sha256 manifests
  + per-file commands; the lead's re-run recipe (§3.4).
- PandaCo CLI verified (`pandaco.exe` 0.1.0-alpha, roundtrip byte-identical);
  payload byte-offset docs for the v8 cross-check; version-gate flip plan
  (version byte = offset 5; CRC-covers-magic caveat); symbol-audit positive
  control (dumpbin lib-level + raw-byte regex on exes); fuzz: **ZLAF_ENABLE_FUZZING
  is Clang-only and no host clang/LLVM exists on the box — reported, not
  forced**; NDK: 27.3 + 30.0 installed, gradlew.bat missing → standalone
  toolchain build demonstrated (the recipe lane C used).
- Lead traps recorded: always `-DCMAKE_BUILD_TYPE=Release` (bare configure →
  debug-CRT → CTest 4/5 via missing ucrtbased); UI pytest binary needs
  `-DSLINT_FEATURE_SYSTEM_TESTING=ON`; self-test exe is GUI-subsystem
  (`Start-Process -Wait`).

### 3.5 Lead — reconciliation + integration fixes

Reconciliation: lane A surface → main tree (third_party, cmake module, both
CMakeLists, licences); lane C surface → main tree via content-hash diff against
the tree (catching files that were baseline-dirty *and* further edited); B-owned
files temporarily restored pristine (lane C's shims) until lane B's surface
landed; lane B surface (src/include/tests-cpp) → main tree. Seven integration
fixes — all at v8-magic ambiguity points, all found via the instrumented GUI
self-test and the parity suite:

1. `studio_track_readout.cpp::parse_7zlaf_header_lengths` — v8 single-track
   frame is v5-layout: tag/art lengths at @32/@36 (album layout → 0/0). Was:
   v8 grouped with v6/v7 ⇒ sibling-artwork scan saw alen==0 ⇒ self-test
   `sibling artwork source=''`.
2. `studio_album.hpp::is_chunked_container_file` — v8 magic alone is not
   chunked: album-layout discriminator. Was: v8 singles classified chunked ⇒
   album probe rejects the 40-byte header ⇒ **v8 singles silently dropped from
   the queue** (whole-queue shift by one).
3. `studio_album.cpp::verify_standalone_file_not_corrupt` — 0x07 → v7 probe;
   0x08 album layout → album probe; 0x08 single → single-track probe
   fall-through. Was: every 0x08 → v7 probe ⇒ v8 singles failed verify ⇒
   playlist reload returned them unresolved (v6-library self-test).
4. `zlaf_album_container.cpp::zlaf_album_is_v6_buffer/_file` — v8 requires the
   album layout. Was: magic-only ⇒ CLI routed v8 singles to the album decode
   path ("header CRC-32 mismatch" on a plain v8 single).
5. `zlaf_album_container.cpp::zlaf_album_merge_fast` — album branch requires
   v6 magic or v8 album layout; v8 singles fall to the verbatim-wrap branch.
   Was: v8 singles ≥64 bytes hit the album branch ⇒ `pack` failed
   "Input V6 header CRC-32 mismatch".
6. `zlaf_cli.cpp` ×2 (~417/~2287) — `probe.version` 6/7/8 pass-through in the
   container version display (was clamped to 6).
7. `android\app\src\main\cpp\CMakeLists.txt` — pthread/Threads::Threads linked
   only when NOT ANDROID (NDK 27 Bionic has no libpthread.so;
   `ld.lld: unable to find library -lpthread`).

## 4. v8 wire facts (as built)

- **Two shapes share the `7ZLAF\x08` magic**:
  - *Single-track frame* — v5-identical 40-byte header (tag_json_len @32,
    art_len @36, then tags, art, u32-length-prefixed BZMR blobs). Emitted by
    the single-track encoder path.
  - *Album layout* — v6-identical 64-byte header (header CRC-32 @60),
    `ZCK\x06`-style chunk table, BZMR chunk payloads, manifest JSON with the
    optional `pcm_sha256` key. The CLI's single-track encode also emits this
    shape (1 track, N chunks).
  - Discriminator (B's, used throughout): album layout ⇔ `u64@8 == 64 &&
    u64@16 > 64` (single-track stores sample_width 1..4 at offset 8, so no
    collision) — `is_v8_album_layout` in `zlaf_decoder.cpp`.
- **Payloads**: native BZMR streams (magic `BZMR`), CRC-64 trailer on
  (v8 parity with the old XZ CRC64 check). In the CLI album-layout file the
  first chunk payload sits at offset 80 (64-byte header + 16-byte chunk header
  + u32 length); the lead's cross-check extracted payloads by scanning for the
  `BZMR` magic (offsets 80/40471/88896 for the 3-chunk reference file).
- **`pcm_sha256`**: optional manifest key, SHA-256 of concatenated track PCM
  in track order; v8 writers include it (verified in both shapes:
  `9bf438c7…` single / `eb900207…` album reference); readers tolerate absence
  in any v8 file; validator updated (`additionalProperties: false` schema);
  unpack/edit paths carry it through.
- **Version gate**: unknown version byte → `ZLAF_ERR_UNSUPPORTED`;
  v5/v6/v7 legacy dispatch unchanged; v8 single decodes through the v5 path
  (case 8 → decode_v5), v8 album through the v6 album path.

## 5. Mapping as actually applied (`src/xz_codec.cpp` header is the authority)

| xz_codec (old liblzma) | pandaco rev.3 (new) | Notes |
|---|---|---|
| preset 0..9 | `eo.preset` | 1:1; >9 → INVALID_ARG |
| nice_len 8..273 | `eo.fb` | clamp 8..273; 0 → PANDACO_DEFAULT (no current call site passes 0) |
| depth | — | accepted + ignored (SDK bt4 has no depth knob; documented) |
| max_dict | `eo.dict_size` | legacy auto rule replicated (64 KiB start, double while < src_len and < max_dict, floor 4096) then **pow2_floor** — pandaco requires pow2 4 KiB..1 GiB; rounding down never exceeds the caller's cap |
| lc/lp/pb | `eo.lc/lp/pb` | **explicit pass-through, not sentinels** (old code overwrote preset values with raw args; 0 meant lzma lc=0; all call sites pass valid combos; invalid → INVALID_ARG) |
| delta_dist 1..256 | `eo.delta_dist` | clamp 1..256, 0 = off |
| CRC64 check | `eo.crc64 = 1` | always on (v8 parity) |
| memlimit | `eo.memlimit = 0` | ⇒ PANDACO_DEF_MEMLIMIT 256 MiB at **every** encode site (the shim has no encode memlimit parameter — see table below) |
| cancel | `eo.cancel = NULL` | **blocker B1 workaround**; entry cancel check preserved; decode-side `dop.cancel` stays wired |
| XZ container write | BZMR stream | v8 wire magic `7ZLAF\x08` |
| XZ read (v5/v6) | same `pandaco_decode` | pandaco_detect_format dispatches BZMR vs XZ — no format flag anywhere |
| Sres errors | 9-code status map | FORMAT/CHECK/OUTPUTCAP/INTERNAL→CORRUPT, MEMLIMIT→OOM, CANCELLED→CANCELLED, ARG→INVALID_ARG, STATE→UNSUPPORTED |
| output cap | `dop.max_output` | + OUTPUTCAP grow-loop on decode (1 MiB start, ×4 to the caller's cap; never a src-size ratio heuristic) |

**Encode memlimits per call site** (all `xz_compress_bounded` sites — the shim
gives them all `eo.memlimit = 0` ⇒ 256 MiB; none inherits the 64 MiB art cap):
`zlaf_encoder.cpp` (~25 sites: meta/warmup/qp/es/ks/kb/eb/qmb/rp/rcand/pc_out/
pb_xz/main blobs), `zlaf_decoder.cpp:2487` (7ZART artwork encode, preset 6,
1 MiB dict cap), `zlaf_v6_chunk.cpp:713` (v6 chunk payloads). **Decode side**
(unchanged, per the Phase 1 §6 rule): art decode keeps the 64 MiB art cap
(`zlaf_decoder.cpp:286`, BZMR decode peak ~8 MiB), `zlaf_decoder.cpp:2115`
keeps 32 MiB/32 MiB, `zlaf_v6_chunk.cpp:781` keeps 64 MiB + inner-byte cap,
remaining sites keep the 256 MiB / 1 GiB defaults.

## 6. Where every v5/v6 encode path/flag went

| Surface | Before | After |
|---|---|---|
| CLI `encode`/`convert`/`pack` (± `--single-file`) | v5 single / v6 album | **v8** (single-frame or album layout, BZMR payloads) |
| CLI `--v7` | v7 multi-track | flag NAME kept; observed behaviour (lead probe): CLI `encode --v7` single & album both produced **v8 / v6_standard** — the flag does not switch the CLI single/album encode backend; the v7 backend is selected on the Studio album-pack surface (`AlbumPackOptions.use_v7`). Help text updated (v8/ZCK\x08). Optional follow-up: rename to `--v8` |
| v7 container (Studio v7 surface) | 7ZLAF\x07, ZCK\x07 | **stays v7** (B's v7 delta = `pcm_sha256` always provided + unpack carry-through); legacy v7 payloads decode via pandaco_decode (fixtures verified bit_exact, container_version 7) |
| Studio single-file / batch / CD-rip encoders | v5/v6 | **v8** (MAGIC_V8 assembly; progress events label "V8") |
| Studio album pack (v6 surface) | v6 album | **v8 album** (writer emits kV8Magic; every reader check accepts \x06 or \x08) |
| Zero-reencode merge/unpack of wrapped frames | v5 frames only | v5 **or** v8 single frames (verbatim wrap) |
| Artwork (7ZART container payloads) | XZ | **BZMR** via the shim (preset 6, 1 MiB dict cap; 64 MiB decode cap stays) |
| Kotlin `SevenZlafV5TagWriter.xzCompressLowHeap` | XZ (tukaani) | **stays** — legacy-envelope XZ writer for existing v5 files (tukaani stays; the one Kotlin encode path) |
| Android C core | liblzma (FetchContent) | **vendored bamboozmr** (NDK build, zero liblzma) |
| `zlaf_lzma_version_string()` | liblzma version | API NAME kept, implementation = `pandaco_version_string()` ("0.1.0"); Studio label relabelled "libbamboozmr:" |

## 7. Verification gates (lead, integrated tree — real output)

All in `F:\7ZLAF-Studio-Portable`; logs under `F:\Strata-Phase2\`.

1. **Clean-configure MSVC build** (`build-gate`, fresh configure,
   Release + slint + `SLINT_FEATURE_SYSTEM_TESTING=ON`, deps via
   `-DFETCHCONTENT_SOURCE_DIR_*`): **exit 0, 0 errors**. Warnings: 158,342 log
   lines; every warning source is `minwindef.h`, `windef.h`, `slint_color.h`,
   `slint_internal*.h`, `slint_image_internal.h`, `slint_models.h`,
   `slint_properties.h`, `slint_generated_studio_shell_*.cpp` — i.e. Windows
   SDK + Slint-generated only; **zero from 7ZLAF or bamboozmr/SDK sources**
   (same class as lane D's baseline and lane A's in-tree gate).
   `gate-cleanbuild.log`.
2. **CTest 5/5** — twice: integrated `build-slint` (13.11 s) and clean
   `build-gate` (13.11 s): "100% tests passed, 0 tests failed out of 5".
   `gate-ctest.log`.
3. **Self-test 3/3** — `Start-Process -Wait` ×3, exit 0 each, "self-test
   passed" in stdout each run. `gate-selftest-{1,2,3}.{out,err}`.
4. **UI pytest 12/12** — `ui-tests\.venv` python, 29.93 s: "12 passed".
   `gate-ui-pytest2.log` (the first attempt with lane D's venv lacked
   `slint_testing` — the UI suite needs the dedicated ui-tests venv).
5. **Parity pytest 63/64** — "63 passed, 1 skipped, 37 subtests passed";
   skip = numpy (`test_native_c_major.py:284`) — **exact b2 baseline**.
   `gate-parity2.log`. (Mid-run: 4 failures, all fixed by §3.5 items 4–6;
   `gate-parity.log` keeps the pre-fix run.)
6. **Legacy decode 10/10 byte-identical** — every lane-D reference container
   (3× legacy v0, 16 MB v5 demo_track, constructed v5/v5x/v6/v7, v7 single,
   v7 mixed --split) through the post-change CLI: decode rc=0,
   `verify --json` rc=0 + `bit_exact:true` for all 10, and **every decoded
   WAV sha256 equals the baseline manifest hash** (v7_mixed both halves
   included). `gate-legacy\results.txt`; per-file hashes spot-verified direct.
7. **v8 roundtrip + cross-check** — encode laneD tone → magic `7ZLAF\x08`,
   info "Container: .7ZLAF v8 (Single, 1 track, 3 chunks)", decode sha256 ==
   baseline tone hash, `verify --json` bit_exact + container_version 8.
   Extracted BZMR payload (66,243 B) → **`pandaco.exe -t` standalone:
   `{"format":"bzmr","in":66243,"out":66243}`** OK. v8 ALBUM likewise:
   `pcm_sha256` present, "v8 (Album, 2 tracks, 6 chunks)", --split decode
   rc=0, verify bit_exact. `gate-v8\`.
8. **Version-gate flips** (v8 file, byte 5 patched; `gate-v8\flips.txt`):

   | byte | info/decode report | verdict |
   |---|---|---|
   | 0x00 | Unsupported format or feature (-4) | **UNSUPPORTED ✓** |
   | 0x09 | Unsupported format or feature (-4) | **UNSUPPORTED ✓** |
   | 0x05 | Corrupt or invalid container/bitstream (-2) | see note |
   | 0x06 | 7ZLAF v6/v8 header CRC-32 mismatch (-2) | see note |
   | 0x07 | 7ZLAF v7 header CRC-32 mismatch (-2) | see note |

   Note: the brief's gate ("pre-v8 version byte ⇒ unsupported, not corrupt")
   is met by B's unit-test evidence for the legacy-readable cases: B's
   test_lib7zlaf patches a v8 single to \x05 → probe+decode legacy-readable
   with **byte-identical PCM**; patches a v8 album to \x06 and recomputes the
   header CRC → probes as v6. The CLI-flip rows above are the *untagged-CRC*
   raw-byte flips: the legacy header CRC legitimately fails (it covers the
   magic), and the tagged CLI file's v5 parse reads the album-layout fields at
   @32 — both are honest "corrupt" answers for a tampered file, while the
   version *gate* itself (unknown bytes → UNSUPPORTED, never corrupt) is
   demonstrated by 0x00/0x09 and B's tests.
9. **Symbol audit — zero `lzma_*` / no liblzma linkage.** Method (lane D's,
   works on stripped exes): raw-byte regex `[Ll]zma[A-Za-z_]*|liblzma[\w.]*|LZMA_[A-Z_]+`
   over each binary, matches classified with ±40-byte context:

   | Binary | Matches | Classification |
   |---|---|---|
   | 7zlaf-cli.exe | 1 × "lzma" | licence-notice prose "vendored at third_party/pandaco-lzma" |
   | 7zlaf_core.dll | 1 × prose + 1 × "lzma_version_string" | same prose + the retained `zlaf_lzma_version_string` export |
   | 7ZLAF-Studio.exe | 2 × licence filename, 2 × "liblzma", 1 × API import | `lzma-sdk-26.07-PUBLIC-DOMAIN.txt` strings; **historical changelog prose** ("0.0.6.1-beta2: liblzma 5.8.5 security pin…", "0BSD liblzma…"); import of the API name |
   | test_lib7zlaf.exe | 1 × test string + 1 × prose | B's new gate string "zlaf_lzma_version_string() reports pandaco_version_string()" |
   | lib7zlaf_v7_jni.so (NDK arm64) | 453 tokens / 70 distinct, **0 liblzma\*** | vendored-SDK internals (Lzma*/LzmaDec_*/…); 3 × "lzma_version_string" all inside the retained API name — identical classification to lane C's 4-ABI gate (437) |

   Baselines for comparison: CLI liblzma×1, Studio liblzma×7 +
   lzma_version_string×1, NDK .so **777**. dumpbin /SYMBOLS control on
   `7zlaf_static.lib`: baseline vs integrated show the same class of hits
   (string constants: `ART_MAGIC_LZMA`, "7ZART-LZMA2", Rice/LZMA2 profile
   labels) and no lzma_* API externals on the integrated side; lane A's
   lib-level control: baseline lib = 7 `lzma_*` UNDEF, laneA lib = 4
   `pandaco_*` / 0 `lzma_*`.
10. **Android (NDK)** — lane A's final `android\app\src\main\cpp\CMakeLists.txt`
    (+ lead fix 7), NDK 27.3.13750724, arm64-v8a, android-26, c++_static:
    **exit 0**; DT_NEEDED = libm/libdl/liblog/libc only (no libpthread);
    GNU_STACK = RW; zero liblzma tokens (§7.9). Warnings: CMake
    deprecation notices from the NDK toolchain files only. **Not verified**:
    the other 3 ABIs with lane A's file (lane C verified all 4 with its own
    shim), gradle/AGP end-to-end (gradlew.bat missing), APK, device, NDK 30.
    `gate-ndk2.log`.
11. **Fuzz** — `ZLAF_ENABLE_FUZZING` is Clang-only (`-fsanitize=fuzzer,…`);
    no clang/clang-cl on PATH, no LLVM install, BuildTools has only the MSVC
    toolset (lane D checked the box). **Cannot build here — reported, not
    forced**, per the brief. (PandaCo's own 40,420-decode fuzz sweep remains
    the decoder's Phase 1 evidence.)

## 8. Blocker B1 (library — reported to Benjamin/PandaBot, NOT fixed per the brief)

**`pandaco_encode` with a non-NULL cancel pointer ALWAYS returns
PANDACO_ERROR_CANCELLED.** Root cause (`F:\PandaCo-LZMA\src\bamboo.c` ~143–154,
292–299, 396–399, found by lane A): the encode progress callback is wired
through **two separate stack structs** — `BzmrProgress prog;` and
`ICompressProgress prog_vt;` — and `&prog_vt` goes to `Lzma2Enc_Encode2`;
`Bzmr_Progress` casts the vtable pointer back to `BzmrProgress*` and reads
`p->cancel`, which is actually `prog_vt.Progress` — its own function pointer
(observed value 608471372 ≠ 0) → `SZ_ERROR_PROGRESS` → CANCELLED. Phase 1
tests missed it because a pre-set flag trips the entry check (bamboo.c:313)
before the callback ever runs. Evidence: laneA `evidence\bamboo_dbg.c`
(instrumented dump: `cancel == vt.Progress == 00007FF6C3762440`) +
`evidence\probe3.c` (145 B / 17 KiB / 1 MiB inputs all CANCELLED with
cancel=&0, all OK with cancel=NULL); decode-side `dop.cancel` is checked
inline in bamboo.c and is **unaffected** (roundtrip byte-identical with
dop.cancel=&0).

- **Phase 2 workaround (wired)**: `eo.cancel = NULL` at the encode site in the
  xz_codec shim (i.e. every encode call site); the shim's entry cancel check
  preserves pre-encode cancel semantics; mid-encode cooperative cancel is lost
  until the fix. Decode-side cancel fully wired.
- **Suggested library fix** (lane A, REPORT §8): one-struct wiring —
  `struct { ICompressProgress vt; volatile int *cancel; } BzmrProgress;` and
  pass the single struct to both the SDK and the callback.

## 9. Found but not fixed

1. **Plain folder `encode` without `--single-file` → "File I/O failure (-3)"** —
   PRE-EXISTING (lane D's baseline CLI fails identically on the same inputs;
   no parity coverage; the product path uses `--single-file`). Not a Phase 2
   regression; surfaced while probing the v8 album gate.
2. `liblzma-COPYING.0BSD.txt` kept on disk in third_party\licenses (zero
   references remain after the sweep; Java tukaani is a Maven dep with its own
   licence text). Lane C's call, recorded.
3. `scripts\audit_artifacts.py` status keys "…-0bsd-…" kept (asserted by
   `test_audit_artifacts.py`; historical status vocabulary). Rename is a
   lead/parity decision — left as-is.
4. `--v7` CLI flag name kept (help text says v8/ZCK\x08); rename to `--v8`
   optional.
5. `zlaf_lzma_version_string` API name kept (implementation is pandaco's) —
   renaming ripples through the UI apps for zero behavioural gain.
6. Slint FetchContent has no disconnected guard (pre-existing; win32 UI used
   for lane A's disconnected-configure proof).
7. CMakeCache `CMAKE_BUILD_TYPE` quirk on lane A's first no-explicit-type
   configure (Debug CRT → 0xc0000135; fixed by explicit Release — recorded so
   the gate commands always pass it).
8. NDK `.so` carries 453 vendored-SDK-internal lzma tokens — expected (the
   gate is liblzma API/linkage, and SDK internals are legitimately present
   while the SDK is static-linked).
9. No host clang → fuzz target unbuildable here; no gradlew.bat/gradle →
   Android verified at the NDK-core level only.
10. Lane B's two harness stops (no code impact; full record in
    `laneB\REPORT.md` §1).
11. v8 payload-offset nuance: lane D's documented v5 offsets (@32 tag/art
    lengths) describe the single-frame shape; the CLI's single-track *album*-layout
    file carries no such fields (its tag data lives in the manifest). Fix §3.5.1
    handles the frame shape; the cross-check used BZMR-magic scanning.

## 10. Reproduction

```
cmd /c "F:\BuildTools\VC\Auxiliary\Build\vcvars64.bat && cd /d F:\7ZLAF-Studio-Portable ^
  && F:\cmake\bin\cmake.exe -G Ninja -B build-gate -DCMAKE_BUILD_TYPE=Release -DZLAF_STUDIO_UI=slint ^
  -DSLINT_FEATURE_SYSTEM_TESTING=ON ^
  -DFETCHCONTENT_SOURCE_DIR_SLINT=…/build-slint/_deps/slint-src ^
  -DFETCHCONTENT_SOURCE_DIR_CORROSION=…/build-slint/_deps/corrosion-src ^
  -DFETCHCONTENT_SOURCE_DIR_XIPH_OPUS=…/build-slint/_deps/xiph_opus-src ^
  && F:\cmake\bin\cmake.exe --build build-gate -j 8"

F:\cmake\bin\ctest.exe --test-dir build-slint                      :: 5/5
Start-Process build-slint\7ZLAF-Studio.exe -ArgumentList '--self-test' -Wait   :: x3
ui-tests\.venv\Scripts\python.exe -m pytest ui-tests               :: 12/12
laneD\.venv-verify\Scripts\python.exe -m pytest tests\parity       :: 63/64 (1 skip)
build-slint\7zlaf-cli.exe encode <tone.wav> out.7zlaf --single-file -f   :: v8 roundtrip
build-slint\7zlaf-cli.exe decode out.7zlaf out.wav -f -q           :: compare sha256
Ndk: cmake -G Ninja -B build-ndk-arm64 -DCMAKE_TOOLCHAIN_FILE=F:/Android/Sdk/ndk/27.3.13750724/build/cmake/android.toolchain.cmake -DANDROID_ABI=arm64-v8a -DANDROID_PLATFORM=android-26 -DANDROID_STL=c++_static -S android\app\src\main\cpp
```

## 11. Evidence index

- `F:\Strata-Phase2\laneA\REPORT.md` + `evidence\` (17 artefacts: hash-verify.csv,
  sdk-include-closure.txt, blocker-b1-cancel-bug.md, bamboo_dbg.c, probe3.c,
  symbol-audit.txt, build/configure/ctest logs) + `third_party\pandaco-lzma\VENDORED.md`.
- `F:\Strata-Phase2\laneB\REPORT.md` (lead-completed) + `evidence\` (configure/
  build/ctest logs, legacy_xz_fixture.bin, laneA-*.ref, appsdiff-* isolation
  outputs, evidence-tmp-* head dumps) + `build2\` (B's Slint GUI build).
- `F:\Strata-Phase2\laneC\REPORT.md` + `evidence\` (01–16) + `laneC-shims\`.
- `F:\Strata-Phase2\laneD\REPORT.md` (§9 = gate-by-gate table) + `evidence\` +
  `refs\legacy\` (10-container reference kit + SHA256MANIFEST.txt) +
  `refs\pandaco\STATUS.md`.
- Lead gate artefacts: `F:\Strata-Phase2\` — `integrated-build.log`,
  `integrated-build2-ctest.log`, `gate-ctest.log`, `gate-selftest-{1,2,3}.*`,
  `gate-ui-pytest.log` (wrong venv, kept), `gate-ui-pytest2.log`,
  `gate-parity.log` (pre-fix, kept), `gate-parity2.log`, `gate-legacy\`,
  `gate-v8\` (roundtrip, payload, flips.txt), `gate-cleanbuild.log`,
  `gate-ndk.log` (pthread failure, kept), `gate-ndk2.log`, `selftest-err.txt`
  (instrumented runs), `baseline-status.txt`.
- In-tree: `build-gate\` (clean-configure gate build), `build-ndk-arm64\`,
  `third_party\pandaco-lzma\` (86 files + VENDORED.md).

## 12. Lane reports (summaries)

- **Lane A** — vendoring/build: complete, done in-lane. Hash-verified snapshot,
  86-file prune, bamboozmr target, liblzma out everywhere, GNU-stack settled,
  blocker B1 found, 296/296 + CTest 5/5 + disconnected proof + symbol audit.
- **Lane B** — codec wiring: complete (lead-finished after two harness stops).
  pandaco shim + v8 cutover + pcm_sha256 + tests; its tree carries the
  evidence; the seven integration bugs were found after its stops, by the lead,
  in the integrated tree (§3.5).
- **Lane C** — CLI/Android/packaging: complete, done in-lane. Full flag audit,
  studio relabels, Android Kotlin inventory (tukaani stays, one legacy-envelope
  Kotlin encode path), packaging/workflows/docs sweep hit-by-hit, parity v8
  assertions, 4-ABI NDK gate.
- **Lane D** — baseline/verification: complete, done in-lane. Every b2 gate
  number reproduced, the 10-container legacy reference kit, PandaCo CLI
  status, symbol-audit positive control, fuzz/NDK feasibility, gate-by-gate
  plan (§9 of its report) — executed by the lead in §7 above.

*No commits were made anywhere. Working tree only.*