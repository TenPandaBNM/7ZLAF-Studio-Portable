# Handoff: DEF-08 warn-on-decode (Benjamin's decision, 1 Jan 2027)

**Status:** **DONE** — DEF-08 option (b) implemented: single-track v5 / v8-single decodes and verifies now print a one-line stderr warning that the format stores no integrity checksum. Return codes unchanged, album/v7 files stay silent, all proofs and gates green. Built on the uncommitted DEF-01..13 fix tree; this job touched **one file** (`apps/cli/zlaf_cli.cpp`, +50 lines on top of the previous +260 there) and added this handover. **No commits, no pushes, no tags, no publishing, no GitHub changes, no CI polling.**

- Date (Europe/London): `2027-01-01 ~20:40 GMT`
- Brief: `F:\Models\strata\brief-7zlaf-def08-warn-on-decode.md`
- Decision source: `docs/handoffs/2027-01-01-b3-defect-fixes-strata.md` §2 DEF-08 / §4.1 — Benjamin picked **option (b): warn-on-decode** (no format change)
- Repo: `F:\7ZLAF-Studio-Portable`, `master` @ `8fbb38c`, working tree only
- Worker: single Muse conversation (sequential, no swarm/subagents)
- Build: `build\` production Release (MSVC 14.44 + Ninja), incremental on top of the defect-fix build

## 1. The decision

Legacy v5 files — and v8 single-track files, which share the v5 40-byte-header layout — carry **no on-disk integrity check**: no checksum field in the header, no stored `pcm_sha256`. A corrupted payload (the failure-hunt repro: flipped last byte → 5,718 PCM bytes silently different) decodes rc=0 and verifies rc=0. Album and v7 manifests *do* store `pcm_sha256` and are checked, so they must not warn. Benjamin chose the middle option: keep the format as-is, warn at decode/verify time.

## 2. The change

All in `apps/cli/zlaf_cli.cpp`:

- **`single_track_no_checksum_version(const char *path)`** — reads the first 16 bytes; returns `5` for `7ZLAF\x05`, `8` for `7ZLAF\x08` **unless** the v8 album-layout discriminator holds (audio_offset u64 LE at offset 8 == 64, the same discriminator used across the codebase), else `0`. WAV/FLAC/album/v7 inputs all classify as 0.
- **`warn_single_track_no_checksum(verb, ver)`** — one line to stderr via the existing `print_warning` (styled/TTY-aware like every other CLI warning), naming the reason:
  `Warning: <verb>: '.7ZLAF v5' single-track container stores no integrity checksum (no pcm_sha256 on disk) — the decoded output could not be verified against the original.`
- **Call sites (once per file, rc unchanged):**
  - `decode` — single-track branch only (after `zlaf_decode_file_to_wav` succeeds). Album/v7/`--cue`/`--split` take the export branch above it and never reach the warning.
  - `verify` — inside `verify_one` (the non-container path the `verify` verb dispatches v5/v8-single files to): flag computed at entry, warning emitted before the final return when `bit_exact` (i.e. rc=0). `verify_v6_container` (albums/v7) untouched.
  - `convert` — shares the single-file decode path for `.7zlaf` inputs (`zlaf_convert_any_audio_to_v5_file` → `zlaf_decode_any_audio_file` → `zlaf_decode_file_to_pcm`), so it warns on a successful convert whose *input* is a single-track v5/v8 file.
- **Scope notes:** `pack`/`unpack` also decode single-track `.7zlaf` inputs internally but were left alone (the brief scopes decode/verify/convert); `--headless-playback-test` is a CI smoke tool, likewise left silent; **GUI playback is out of scope** — no stderr in the GUI, and no UI surface was invented for it, per the brief.

## 3. Proof output (final `build\7zlaf-cli.exe`)

| Case | Command | rc | Warning? |
|---|---|---|---|
| **DEF-08 repro** — v5 flipped last byte (`repros\legacy_impulse_24_96000_stereo_high.7zlaf__…_last1.7zlaf`) | `decode flipped_v5.7zlaf flipped_dec.wav -f` | **0** | **yes** — `Warning: decode: '.7ZLAF v5' … could not be verified against the original.` |
| same file | `verify flipped_v5.7zlaf` | **0** (`[PASS] bit-exact round trip`) | **yes** — `Warning: verify: '.7ZLAF v5' …` |
| **clean v5** (`tests\parity\fixtures\legacy_v0\c_major_16_44100_stereo_potato.7zlaf`) | `decode … -f` | **0** | **yes** (expected — nothing was compared) |
| same clean v5 | `verify` | **0** | **yes** |
| **v8 single** (CLI-encoded `self.7zlaf`) | `decode … -f` | **0** | **yes** — `.7ZLAF v8` wording |
| **convert with v5 input** | `convert flipped_v5.7zlaf conv_out.7zlaf -f` | **0** | **yes** — `Warning: convert: '.7ZLAF v5' …` |
| **v8 album** (`Lossless_Horizons_Album.7zlaf`, 6-track v8) | `verify` | **0** | **no** |
| same album | `decode … -f` | **0** | **no** |
| **v7 good** (freshly encoded `--v7`) | `decode … -f` | **0** | **no** |

The flipped-byte repro still decodes rc=0 with the warning exactly as the failure hunt recorded (5,718 differing PCM bytes, verify rc=0) — the warning is the only behavioural change, and it fires on every single-track v5/v8 decode/verify regardless of corruption, because nothing is being compared against anything.

## 4. Gate results (final binaries)

| Gate | Result |
|---|---|
| CTest (`build\`) | **5/5 passed** (13.2 s) |
| `7ZLAF-Studio.exe --self-test` ×3 | **3/3 rc=0** |
| CLI `version` | `7ZLAF Native CLI (0.0.7.0-b3)`, rc=0 |
| CLI `budget` | rc=0 (all labels as before) |
| CLI `hwinfo` | rc=0 |
| CLI `devices` | rc=0 |
| CLI `licenses` | rc=0 |

No regressions: the only source change is additive CLI code; the core library was not touched by this job.

## 5. Working-tree state

- `git diff --stat` for the whole job: **16 files, 661 insertions(+), 45 deletions(-)** — the 15 previous defect-fix files unchanged plus `apps/cli/zlaf_cli.cpp` growing from +260 to +308 (the DEF-08 warning helpers and call sites). Nothing staged; still `master` @ `8fbb38c` with **zero commits** made by either job.
- Untracked additions from this job: only `docs/handoffs/2027-01-01-def08-warn-strata.md` (this file).
- Verification artefacts under `%TEMP%\b3-fixes\def08\` (flipped/clean v5, v8 single, v7 good, album copies, decoded WAVs). Installed b2 app and live `%APPDATA%` settings untouched.

**Benjamin reviews the diff before anything is committed.**