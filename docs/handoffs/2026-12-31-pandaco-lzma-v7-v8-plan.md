# Handoff: Plan replacing `liblzma` with PandaCo-LZMA (`libbamboozmr`) in 7ZLAF v7 / v8

- Date/time (Europe/London): 2026-12-31 00:36 GMT (UTC+0)
- Antigravity chat / model actually used: Conversation `fdfa5b0f-7189-4156-a2b0-3306d8e92660` — Gemini Carbon (Medium)
- Swarm roster & models (`/swarm` read-only planning swarm — all workers cleanly killed after reporting):
  - `coordinator` (coordinator): `gemini-4-carbon-medium` (Gemini Carbon (Medium))
  - `pandaco-api-lane` (read-only research worker, `workspace: "inherit"`): `claude-opus-5-5-medium` (Claude Opus 5.5 (Medium)) — **killed** after posting `#4`
  - `v7-v8-format-lane` (read-only research worker, `workspace: "inherit"`): `claude-sonnet-5-5-high` (Claude Sonnet 5.5 (High)) — **killed** after posting `#6`, `#7`, `#8`
  - `build-android-ci-lane` (read-only research worker, `workspace: "inherit"`): `gemini-4-carbon-medium` (Gemini Carbon (Medium)) — **killed** after posting `#5`
  - *(No `swarm_monitor` daemon spawned per brief: lean 3-worker read-only planning swarm with 2 workers on Other-models pool and 1 worker on Gemini pool.)*
- Brief / issue: `/plan /swarm` — Plan replacing `liblzma` (XZ Utils) with PandaCo-LZMA (`libbamboozmr`) in the 7ZLAF v7 / v8 encoder and decoder across `F:\7ZLAF-Studio-Portable` (strict planning-only, zero code or git mutations).
- Branch and exact commit SHA (or "uncommitted"): `master` at `cb9efe3` (`0.0.7.0-b2`), uncommitted pre-existing dirty working tree left completely untouched; this handoff file is uncommitted working evidence.
- App version shown in evidence: `0.0.7.0` (`CMakeLists.txt` line 2; `0.0.7.0-b2` workspace baseline; `PandaCo-LZMA` `0.0.4-alpha`).

## Quota snapshot (see §6)

### At job start (`2026-12-31T00:23:55Z`, via `swarm{action:"models", all:true}`)
- Gemini models — 5-hour limit: `unknown` (unexposed by `swarm{action:"models"}` because the weekly window binds; provably `>= 17%`)
- Gemini models — weekly limit: `17%` remaining, resets `2027-01-04T20:55:52Z`
- Other/third-party models — 5-hour limit: `100%` remaining, resets `2026-12-31T05:19:15Z`
- Other/third-party models — weekly limit: `unknown` (unexposed by `swarm{action:"models"}` because the 5-hour window reset is displayed at `100%`; Benjamin's brief stated Other pool is at `~100%`)
- 5-hour effective remaining: `unknown` exact (`Gemini_5h + 0.25 × 100 = Gemini_5h + 25.0`; provably `>= 42.0` since `Gemini_5h >= 17%`)
- Weekly effective remaining: `unknown` exact from tool alone (`17 + 0.25 × Other_weekly`; `>= 17.0` even under worst-case `Other_weekly = 0`, and `~42.0` at Benjamin's reported `~100%` Other pool)
- Binding effective remaining at start: `>= 17.0` (`~42.0` with `Other_weekly ~ 100%`; weekly window binds; above the `15` floor)

### At job completion (`2026-12-31T00:34:15Z`, via `swarm{action:"models", all:true}`)
- Gemini models — 5-hour limit: `unknown` (unexposed by `swarm{action:"models"}` because weekly binds at `14%`; provably `>= 14%`)
- Gemini models — weekly limit: `14%` remaining, resets `2027-01-04T20:55:52Z`
- Other/third-party models — 5-hour limit: `100%` remaining, resets `2026-12-31T05:31:52Z`
- Other/third-party models — weekly limit: `unknown` (unexposed by `swarm{action:"models"}`; `~100%` per Benjamin's prompt context)
- 5-hour effective remaining: `unknown` exact (`Gemini_5h + 25.0`; provably `>= 39.0` since `Gemini_5h >= 14%`)
- Weekly effective remaining: `14 + 0.25 × Other_weekly` (`~39.0` at `Other_weekly ~ 100%`, or `unknown` from tool output alone where unassumed `Other_weekly` leaves Gemini-only lower bound at `14.0 <= 15`)
- Binding effective remaining at completion: `~39.0` (weekly window binds; **note:** Gemini raw weekly is now `14%`, so before starting any post-approval coding swarm, verify Other weekly `%` directly in the Antigravity usage UI and keep coding workers predominantly on Claude Opus/Sonnet 5.5 or wait for Benjamin's explicit confirmation)
- Read at: `2026-12-31T00:23:55Z` (start) and `2026-12-31T00:34:15Z` (post-swarm), via `swarm{action:"models", all:true}`.

## What was done
1. Read `AGENTS.md`, `docs/AI_RULES.md`, `.agents/rules/muse-handoff.md`, `docs/muse-antigravity-routine.md`, global `7zlaf-muse-handoff.md`, and `F:\PandaCo-LZMA` baseline/design/reverse-engineering/API files strictly read-only.
2. Executed a 3-worker strictly read-only research `/swarm` spread across both model pools (2 Other-pool Claude workers + 1 Gemini Carbon worker, `workspace: "inherit"`), then killed all 3 workers cleanly:
   - **Lane 1 (`pandaco-api-lane`, `claude-opus-5-5-medium`)**: Audited `F:\PandaCo-LZMA` (`pandaco.h`, `CMakeLists.txt`, `src/pandaco.c`, and LZMA SDK 26.07 `Lzma2Enc`, `Lzma2Dec`, `Delta`, `XzDec`, `LzFind*`, `MtCoder`, `CpuArch`, `Asm/`). Identified exact `CLzma2EncProps` / `CLzmaEncProps` parameter mappings, `lc+lp <= 4` enforcement in LZMA2, `Delta` `1..256` post-LZMA2 in-place decode pitfall, one-shot/pull `Lzma2Enc_Encode2` architecture, `InitOnceExecuteOnce`/`pthread_once` init requirements, and exact `XzDec.c` link set + counting `ISzAlloc` `memlimit` design.
   - **Lane 2 (`v7-v8-format-lane`, `claude-sonnet-5-5-high`)**: Audited every `<lzma.h>`, `xz_compress_bounded`, `xz_decompress`, `7ZLAF\x07`, `ZCK\x07`, and `7ZART` call site across `F:\7ZLAF-Studio-Portable`. Uncovered four critical facts: (a) mainstream default encoders `v5` and `v6` (`use_xz=1`) also call `xz_compress_bounded`, requiring a tiny ~80-line `xz_wrap_lzma2` single-block `.xz` envelope writer in `7zlaf_core` once `liblzma` is removed; (b) `.xz` magic `FD 37 7A 58 5A 00` collides syntactically with a valid raw LZMA2 `lc=0,lp=0,pb=0` first chunk header, ruling out magic sniffing inside `7ZLAF\x07`; (c) `7ZART\x01–\x03` are already taken and unknown `7ZART` magics fall back to raw pixels on old decoders, so raw-LZMA2 embedded art in `7ZLAF\x08` must use `7ZART\x04` while `.7zart` sidecars remain `7ZART\x01`; (d) `v5` inline sub-blob encoding duplicates `v5_kernel::encode_pcm_core` and should be unified first. Designed the exact `7ZLAF\x08` / `ZCK\x08` `BlobDesc` wire format (`~250–330 B/chunk` saved, full header+body CRC-32, exact-buffer zero-dict-alloc parallel decode).
   - **Lane 3 (`build-android-ci-lane`, `gemini-4-carbon-medium`)**: Audited root `CMakeLists.txt`, `scripts/build.py`, `scripts/audit_artifacts.py`, offline `packaging/linux/linux-flatpak.yaml`, `packaging/windows/build_msi.{ps1,wxs}`, Android `CMakeLists.txt` + `zlaf_v7_jni.cpp` + Kotlin `org.tukaani:xz` call sites, `.github/workflows/*.yml`, and licensing files. Caught the commented-out `.note.GNU-stack` in `Asm/arm64/LzmaDecOpt.S` (requiring `-Wa,--noexecstack` + `-Wl,-z,noexecstack` to prevent `RWE` stack / Android SELinux `dlopen` failure), verified API-26 bionic symbol safety and 16 KB ELF page compatibility across all 4 Android ABIs, identified `SevenZlafV5TagWriter.kt` `.xz` cover-art encoding on Android, and catalogued every self-test marker (`system_info_report_has_markers`, `ZERO_BSD_MARKER`, `test_installer.py`, `test_audit_artifacts.py`) and Permissive Licence Inventory update.
3. Wrote the decision-ready `implementation_plan.md` artifact (`C:\Users\TenPa\.gemini\antigravity\brain\fdfa5b0f-7189-4156-a2b0-3306d8e92660\implementation_plan.md`) and this handoff file, recorded Benjamin & Ace's paused 5-pair internal stream ID / display-name shortlist (`#1 7ZMR / 7ZLAF ZMR`, `#2 BZMR / BamboozmrStream`, `#6 BMB7 / PambooStream`, `#7 ZMRX / ZMR Engine`, `#13 PZRS / SplitStream`, verified against `F:\PandaCo-LZMA\docs\stream-names-table.md`), and stopped cleanly for Benjamin's review.

## Files changed (exact paths)
- **Zero** source, build, test, packaging, or git files were modified in `F:\7ZLAF-Studio-Portable` or `F:\PandaCo-LZMA`.
- Planning deliverables created:
  - `C:\Users\TenPa\.gemini\antigravity\brain\fdfa5b0f-7189-4156-a2b0-3306d8e92660\implementation_plan.md` (user-facing plan artifact with `RequestFeedback: true`)
  - `F:\7ZLAF-Studio-Portable\docs\handoffs\2026-12-31-pandaco-lzma-v7-v8-plan.md` (this uncommitted handoff file)

## Tests and builds run (command, result)
- None run — strict planning-only brief forbade executing builds, fetch scripts, or mutating commands in `F:\7ZLAF-Studio-Portable` or `F:\PandaCo-LZMA`.

## Skipped / failed / not verified (honest list)
- No C++ / CMake / Gradle / Flatpak / MSI builds or benchmarks were executed (by explicit planning-only instruction).
- Inside `pandaco-api-lane`, directory listing outside `F:\7ZLAF-Studio-Portable` was sandbox-restricted, so files in `F:\PandaCo-LZMA` were audited via direct `read_file` paths (`Asm/x86/LzmaDecOpt.asm`, `Asm/arm64/LzmaDecOpt.S`, `7zAsm.S`, and all relevant `vendor/lzma-sdk-26.07/C/*.{h,c}` headers and sources were read directly and verified).
- Expected encoder ratio/speed deltas (`libbamboozmr` SDK 26.07 parser + fast `HC4` pilots vs `liblzma 5.8.5`) are unmeasured until Stage 3's 5-run benchmark harness executes.

## Screenshots / evidence (exact paths, version visible)
- Plan artifact: `C:\Users\TenPa\.gemini\antigravity\brain\fdfa5b0f-7189-4156-a2b0-3306d8e92660\implementation_plan.md`
- Lane 1 detailed SDK 26.07 & `pandaco.h` technical spec: `C:\Users\TenPa\.gemini\antigravity\brain\87dbd8bd-79e2-46c3-b55a-96ff7e776545\lane1-pandaco-api-report.md`
- Lane 2 & Lane 3 full board transcripts: `C:\Users\TenPa\.gemini\antigravity\brain\fdfa5b0f-7189-4156-a2b0-3306d8e92660\.system_generated\steps\50\output.txt` and `...\steps\74\output.txt`

## Blockers and open questions
Waiting on Benjamin's decisions on the **6 open design questions** in `implementation_plan.md` §2:
1. **Option A (`7ZLAF\x08` / `ZCK\x08` / `7ZART\x04` clean wire bump, recommended)** vs Option B.
2. **Legacy encoding & `--v7` CLI behaviour:** Confirm keeping v5/v6/`.7zart` sidecars writable via `7zlaf_core`'s ~80-line `xz_wrap_lzma2` envelope over `libbamboozmr`, and choose whether `--v7` becomes an alias to `--v8` or remains `.xz`-wrapped `7ZLAF\x07` compat until Android ships v8 support.
3. **Where the legacy `.xz` compatibility shim lives:** Inside `7zlaf_core` (`src/xz_codec.cpp`, keeping `PandaCo-LZMA` 100% `.xz`-free per its 30 Dec scope note — recommended) vs opt-in `-DBAMBOOZMR_LEGACY_XZ=ON` in `PandaCo-LZMA`.
4. **Cross-repo consumption model:** Tracked `third_party/pandaco-lzma/` snapshot (~380 KiB PD SDK C/ASM subset + `-DZLAF_PANDACO_SOURCE_DIR=` local co-dev override, 100% offline Flatpak/Android/CI safe — recommended) vs external Git `FetchContent` + Flatpak `sources:`.
5. **Android Kotlin `org.tukaani:xz:1.12` (`0BSD`):** Retain pure-Java `org.tukaani:xz` for legacy Kotlin v1–v6 + `SevenZlafV5TagWriter.kt` while routing v7 & v8 through `lib7zlaf_v7_jni.so` (`libbamboozmr` + `XzDec.c`) (recommended) vs unified C++ JNI rewrite of v1–v6.
6. **Optional per-track `"pcm_sha256"` in `7ZLAF\x08` JSON manifest** (recommended: include).

## Exact next steps
1. Benjamin reviews `implementation_plan.md` and confirms Decisions 1–6.
2. Verify all four Antigravity usage windows (especially Other-models weekly `%` in the Antigravity UI, since Gemini weekly is at `14%` until `2027-01-04T20:55:52Z`) before launching Stage 1 (`libbamboozmr` target & T1/T3 tests in `F:\PandaCo-LZMA`) and Stage 2–3 (`7ZLAF\x08` + `XzDec.c` integration, Android JNI, licensing & 5-run benchmark gate in `F:\7ZLAF-Studio-Portable`).

## What Muse / Benjamin should pick up
- Review `implementation_plan.md` §2 (Decisions 1–6) and §3 (the `xz_wrap_lzma2` legacy v5/v6 writer insight, `FD 37 7A 58 5A 00` collision proof against magic sniffing, and `-Wa,--noexecstack` ARM64 `LzmaDecOpt.S` fix).
- If Gemini weekly remains `<= 15%` before `2027-01-04T20:55:52Z`, Muse or Claude-pool execution workers can execute Stage 1 (`PandaCo-LZMA` `bamboozmr` library target) once Benjamin approves.

## Approval gate status (what is waiting on Benjamin)
- **STOPPED AT PLANNING GATE:** Waiting on Benjamin's explicit review and approval of `implementation_plan.md` (and answers to Decisions 1–6) before touching any code in `F:\PandaCo-LZMA` or `F:\7ZLAF-Studio-Portable`. Nothing has been edited, staged, committed, pushed, posted, closed, or published on GitHub.
