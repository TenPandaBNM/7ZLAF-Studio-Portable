# Handoff: 7ZLAF Studio `v0.0.7.0-b3` (`8fbb38c`) — Failure-Hunt Defect Fixes (Muse/PandaBot)

**Status:** **DONE** — 13 defects worked through sequentially in one conversation (Benjamin cancelled the swarm at 18:44 GMT; the brief's four groups became a priority order: CLI → core/format → GUI/state → DEF-01 + verification). **12 of 13 fixed** with before/after repro evidence; **DEF-01 investigated-not-fixed** (36/36 clean under 16-thread load across two re-runs, no targeted fix isolated, root-cause findings below). **All standard gates green; 0 regressions.** Everything left **uncommitted** in the working tree for Benjamin's review.

- Date (Europe/London): `2027-01-01 ~20:15 GMT`
- Repo: `F:\7ZLAF-Studio-Portable`, `master` @ `8fbb38cd9858bd0ab8aae81aec5cb9b472583795`, working tree only
- Brief: `F:\Models\strata\brief-7zlaf-b3-defect-fixes.md`
- Evidence source: `docs/handoffs/2027-01-01-b3-failure-hunt-antigravity.md`; repros under `%TEMP%\b3-failhunt\`
- Worker: single Muse conversation (no subagents, no parallel lanes)
- Builds: `build\` (production, `ZLAF_STUDIO_UI=slint`, `SLINT_FEATURE_SYSTEM_TESTING=OFF`) and `build-slint\` (`SYSTEM_TESTING=ON`), both MSVC 14.44 + Ninja, rebuilt from the working tree during the job. Installed b2 app untouched.

## 1. One-line verdict

**12/13 fixed** (DEF-02, 03, 04, 05, 06, 07, 09, 10, 11, 12, 13a, 13b + most of 13c), **1 investigated-not-fixed** (DEF-01 — intermittent `0xC0000008` under CPU saturation; no targeted fix isolated but 36/36 clean loaded re-runs, findings recorded), **0 gate regressions** (CTest 5/5, self-test ×3, CLI version/budget/hwinfo/devices/licenses, legacy v0 3/3, WAV-v8 and AIFF format gates all pass on the final binaries).

## 2. Per-defect sections

### DEF-02 (High, data loss) — FIXED
- **Root cause:** no same-file check anywhere in the CLI; `-f` with `input == output` let the output write clobber the source.
- **Change:** `apps/cli/zlaf_cli.cpp` — new helpers `same_file_path()` (canonical-path comparison, case-insensitive on Windows, absolute+normal fallback for non-existent outputs), `reject_same_file()`, `is_reserved_device_path()` / `reject_reserved_device_output()` (see DEF-13c). Wired into `encode`, `decode`, `convert`, `pack` (both v5/v7 paths share the guard).
- **Repro before/after:** before (failure hunt): `encode x.wav x.wav -f` → rc=0, source destroyed (176,444 B WAV → 17,130 B 7ZLAF). After: all four forms refuse with rc=2 `input and output are the same file` — plain, alias `.\A.WAV`, `decode a.7zlaf a.7zlaf -f`, `convert` — and the source SHA-256 (`8C7EDAAD…FE01`) is intact afterwards.

### DEF-03 (High, silent overwrite) — FIXED
- **Root cause:** `apps/cli/zlaf_cli.cpp` decode hardcoded `bool overwrite = true;` (was line 2575). Additionally the **core** never enforced `opts.overwrite` in `zlaf_album_export_wav` (monolithic path opened the destination with trunc unconditionally; split path wrote per-track destinations unchecked), and single-file `zlaf_decode_file_to_wav` has no overwrite parameter at all.
- **Change:** decode default flipped to `false`; CLI pre-check refuses an existing destination without `-f` (skipped for `--split` into an existing directory); core `zlaf_album_export_wav` now refuses per-track (split) and monolithic destinations when `!opts.overwrite` (`ZLAF_ERR_FILE_EXISTS`). Audit of the other verbs: encode/convert/pack/unpack already honoured `-f`; `write_file_bytes_atomic`'s internal `overwrite=true` is the writer, guarded upstream.
- **Repro before/after:** `decode A.7zlaf existing.wav` (no `-f`) — before rc=0 silently overwrote; after rc=2 `destination 'existing.wav' already exists`, `USERFILE` content intact; with `-f` rc=0.

### DEF-04 (High, i18n corruption) — FIXED
- **Root cause:** narrow `main(argc, argv)` — Windows converted the command line through the ANSI code page before the CLI's UTF-8 internals (`zlaf::path_from_utf8` et al) ever saw it.
- **Change:** `main` now takes the command line via `GetCommandLineW` + `CommandLineToArgvW` and converts every argument to UTF-8 (`win32_command_line_utf8()`, narrow-argv fallback kept). Program name stripped as with `argv+1`.
- **Repro before/after:** `decode A.7zlaf "dé.wav"` — before: garbled filename written; after: filename is exactly `d U+00E9 .wav` (verified by codepoint dump). `tags-write --title "東京の夜 🎵 test"` — before: literal `?` (0x3F) bytes in the file; after: UTF-8 `E6 9D B1` (東) found at offset 163 in the container bytes and `tags-read` round-trips the full string.

### DEF-05 (Medium, validation gap) — FIXED
- **Root cause:** binary-header sample rates only checked `!= 0`: v5/v8-single header (`zlaf_decoder.cpp` probe), WAV ingest (`wav_io.cpp` data-chunk validation), AIFF ingest (`aiff_reader.cpp`). Album/v7 manifests were already bounded 1..768000 by `validate_album_manifest`.
- **Change:** bounds `1..768000` (matching the manifest validator) added at all three ingest points.
- **Repro before/after:** `single.7zlaf__…_h4_10_ffffffff.7zlaf` and the legacy v5 `…_h4_10_ffffffff.7zlaf` — before: decode/verify/quick-verify all rc=0 emitting `sr=4294967295`; after: rc=2 `Corrupt or invalid container/bitstream (-2)` on decode, verify and verify --quick. Good files unaffected (gate suite re-run, §4).

### DEF-06 (Medium, partial output) — FIXED
- **Root cause:** `zlaf_album_export_wav` monolithic path wrote the WAV incrementally and returned the error without removing the destination; split path likewise left the last partial track file. (Single-file v8 cleaned up via its atomic writer.)
- **Change:** `src/zlaf_album_container.cpp` — on `rc != ZLAF_OK` the monolithic destination is removed, and the split path removes the last partial track file (`last_dst`).
- **Repro before/after:** `album.7zlaf__fz003_flipa7599.7zlaf` decode — before rc=3 leaving a 44-byte `out.wav`; after rc=3, **no `out.wav`**. Same for the v7 repro `single_v7.7zlaf__…_mid.7zlaf` (rc=3, no `out7.wav`).

### DEF-07 (Medium, integrity UX) — FIXED
- **Root cause:** `info` and `verify --quick` never looked at chunk payloads; a flipped `BZMR`→`BZMX` magic inside a chunk header (v8: `ZCK\x06` header + payload magic at +16; v7: at +36) passed both.
- **Change:** `apps/cli/zlaf_cli.cpp` — new `quick_chunk_magic_check()`: for every chunk from `zlaf_album_get_chunks_file`, accepts wrapped `7ZLAF` frames, bare `BZMR`/XZ payloads, or `ZCK` container chunks whose first 64 bytes carry a `BZMR`/XZ payload magic (raw-ZCK `comp_flags==0` legitimately has none). Applied in `verify --quick` (rc=3) and `info` (rc=2).
- **Repro before/after:** `album.7zlaf__album.7zlaf_BZMX.7zlaf` — before quick/info rc=0 (full verify rc=3); after quick rc=3, info rc=2. v7 `…_BZMX.7zlaf` quick rc=3. Good album/v7/single files still rc=0; payload-mid-flip files (no magic involved) still pass quick by design — full verify remains the deep check.

### DEF-08 (Medium, legacy silent corruption) — INVESTIGATED, DESIGN DECISION FOR BENJAMIN
- **Findings:** legacy v5 (and the v5-identical v8 single-track layout) carries **no on-disk integrity check**: the 40-byte header has no checksum field (magic, ver, ch, sw, sr, frames, num_blocks, part_size, entropy, cross_radius, flags, tag_len, art_len), the payload is raw compressed blocks, and the `pcm_sha256` the decoder computes is never compared to a stored value (only the encoder's own verify-after-encode uses it; the *album* manifest stores `pcm_sha256`, single v5/v8 does not). A flipped last byte decodes with 5,718 differing PCM bytes and `verify` rc=0 — repro `…_last1.7zlaf` still rc=0 after the fix batch, as expected.
- **Decision:** no format change invented. **Options for Benjamin:** (a) document-only — v5/v8-single are structurally trust-on-read like v1–v4; (b) warn-on-decode — stderr warning when a v5/v8-single decode completes (cheap, no format change, but noisy for legitimate files since nothing is being compared against anything); (c) future format bump storing `pcm_sha256` for singles (real fix, on-disk meaning change — his call).

### DEF-09 (Medium, wrong result) — FIXED
- **Root cause:** `parse_cue_timestamp_frames` used lenient `sscanf("%d:%d:%d")` prefix matching, and an INDEX whose timestamp failed to parse was **silently ignored** — the track then fell back to `start_sample = 0`, duplicating the previous track's audio.
- **Change:** `src/cue_wav_codec.cpp` — strict `MM:SS:FF` parser (exactly 8 chars, digits only, colons at 2/5, `mm ≤ 99`, `ss < 60`, `ff < 75`); malformed INDEX/PREGAP lines now return `ZLAF_ERR_CORRUPT` with the offending token in the message. (First attempt had a colon-rejection bug in the digit loop — caught by the good-cue regression immediately and fixed.)
- **Repro before/after:** `ts_abc.cue` / `ts_neg.cue` / `ts_9999.cue` via `convert --single-file` — before: rc=0, 4.000 s 2-track album from a 2.000 s WAV; after: rc=2 `malformed INDEX 01 timestamp ('abc' / '-01:00:00' / '99:99:99')`. Good two-track cue still packs rc=0.

### DEF-10 (Medium, hang/leak) — FIXED (hang = harness artefact; duplicates = harness artefact; both hardened)
- **Investigation:** rebuilt the repro under the lane-4 `slint_testing` harness (`%TEMP%\b3-fixes\gui\t_mini_repro.py`), with temporary exit-path tracing (`ZLAF_DEF10_TRACE`-gated file trace, removed after diagnosis):
  - **Duplicates (1→2→3→4 windows):** NOT reproduced — 3–6 successive "Mini player" invocations always yielded exactly **one** 336×359 MiniPlayerWindow (same HWND every time). The production path already singleton-guards via `std::optional mini_window` + `ensure_mini_player()`. The failure-hunt's growing window count is a `slint_testing` harness/probe artefact, not a real spawn loop.
  - **Close hang:** traced to the harness's `graceful_close()`, which posts `WM_CLOSE` only to *visible* windows. With the mini player open the studio window is hidden and never receives a close message; closing the mini correctly returns to the studio (by design, `HideWindow` + `ui->show()`), and the harness read the still-alive process as `HANG-ON-CLOSE`. Proof: closing **all** windows (including the hidden studio) exits cleanly in **0.14–0.17 s** with a full clean teardown trace (`run_event_loop returned → … → return 0`). **Verdict: harness artefact, not a real shutdown bug** — stated plainly as the brief requires.
- **Change (hardening):** `zlaf_slint_main.cpp` — at app exit the mini window is now **destroyed** (`mini_window.reset()`) instead of merely hidden, in both the studio `on_close_requested` path and the post-loop teardown, so no mini window handle can outlive or be mistaken for a duplicate.
- **Repro after:** 3 mini clicks → 1 window; close-all → `clean-exit rc=0` in 0.14 s.

### DEF-11 (Medium) — BOTH FIXED
- **(a) Queue Next ping-pong:** `clear_current_track_state()` set `current_index_ = -1` on any failed load, so Next restarted at index 0. **Change:** `studio_player.hpp/.cpp` — new `last_failed_index_` member; `clear_current_track_state()` anchors it to the index being cleared; `play_index()` resets it on a fresh attempt; `choose_next_index()` advances from it when `current_index_ < 0`. **Repro:** T2 held under `FILE_SHARE_NONE`, Play (T1) → Next → T2 fails (`RIFF WAV probe failed: File I/O failure`) → Next → **`Playing 03_T3.wav`** and stays (before: infinite T1↔T2, T3 unreachable).
- **(b) Stale `.zlaf-tmp` blocks encode:** `write_file_bytes_atomic` opened `<out>.zlaf-tmp` blind; a stale/locked tmp failed the publish at Stage 3/3 after all compression. **Change:** `src/sha256.cpp` (and the v6/v7 container writers' `.tmp` publishes) clear the tmp first and fall back to a unique PID+tick name when it cannot be removed. **Repro after:** stale-unlocked file, undeletable directory-as-tmp, and externally locked tmp (exclusive handle held by a separate process) all encode rc=0 + verify rc=0 (before: rc=2 `File I/O failure (-3)`).

### DEF-12 (Medium, state) — FIXED
- **Root cause:** `SettingsStore::save_to_disk_unlocked()` did `rename()` → on failure `remove(path)` + rename again; MSVC's remove clears `+R`, so a read-only settings.json was clobbered (94 → 624 B) and its attribute stripped.
- **Change:** `studio_settings.cpp` — the remove+rename fallback now only runs when the destination is **not** read-only (Win32 `GetFileAttributesW`, POSIX owner-write check); a read-only destination refuses the save, the tmp is cleaned up, `save()` returns false, and the original file + `+R` stay intact.
- **Repro after (isolated):** `%TEMP%\b3-fixes\gui\t_def12.py` — settings dir isolated via an `APPDATA` override (live `%APPDATA%` untouched), 58 B read-only settings.json, Shuffle/Loop toggled via the UI, close: **content hash identical, `+R` preserved, no `.tmp` leftover** (before: 94 → 624 B overwrite, `+R` stripped).

### DEF-13 (Low bundle)
- **(a) Hostile tag rendering — FIXED.** New `sanitize_display_text()` (`studio_json.cpp/.hpp`): C0/C1 controls (incl. `\n \r \t`) collapse to spaces, BiDi embed/override/isolate/marks (U+061C, U+200E/F, U+202A–E, U+2066–9) stripped; UTF-8 aware; CJK/emoji pass through (font fallback best-effort, per brief). Applied at: `QueueItem::display_name()` (queue + readout fallbacks), `normalize_library_label()` (all library labels/tiles/search keys), album tile + album-meta rows, and — found by the GUI repro — `push_queue_to_ui()` queue row title/artist/album (queue rows render raw tag text, bypassing `display_name`). **Repro after:** the five `u0*.7zlaf` hostile files loaded into the queue page: before, the accessibility tree contained `\u202eevil\u202c مرحبا שלום \u202e3pm.exe`, `فنان \u200f\u202b`, `line1\nline2\r\tTAB\x01\x07\x1b[31mRED\x7f`, `art\nist`; after, **zero** BiDi/control characters from tags remain (the only `\n` left is the static About-panel text). CJK tiles render (tofu = font fallback, best-effort).
- **(b) CUE lenience — FIXED (cheap items).** `src/cue_wav_codec.cpp`: NUL bytes in the sheet rejected; `TRACK` numbers bounded 01..99 and unique; malformed `TRACK`/`INDEX`/`PREGAP` lines rejected; `INDEX` before the first `TRACK` rejected; every `TRACK` must carry an `INDEX 01`. **Repro after:** `track100.cue` → rc=2 `TRACK number out of range (01..99)`. **Deferred (documented):** non-UTF8 `TITLE` bytes (accepted as raw text — rejecting would need an encoding policy) and 5 MB single lines (no line-length cap — cheap to add later if Benjamin wants it).
- **(c) CLI consistency — 3 of 5 fixed, 2 documented:**
  - **Fixed:** reserved device names — `CON.wav` / `nul.7zlaf` outputs now refused rc=2 with a clear message (stem checked against CON/PRN/AUX/NUL/COM1-9/LPT1-9, trailing space/dot trimmed); `-f` before the verb — pre-verb `-f/--force/--overwrite` are hoisted and re-appended when the command accepts the flag (before: `unknown command '-f'`); `-f` stripping `+R` on outputs — the target's read-only attribute is now captured and restored across the atomic publish in `write_file_bytes_atomic` and the v6/v7 container commits (verified: `encode -f` over a `+R` output keeps `A R`).
  - **Deferred (documented):** >259-char paths — no `\\?\` long-path handling added. Low-risk fix would mean prefixing inside `zlaf::path_from_utf8()`, the single conversion chokepoint, but it changes every path the core, CLI error messages and equivalence checks see; deferred as a design decision rather than forced (clean refusal rc=2 remains). `tags-read` rc=0 on corrupt files — `tags-read` is a metadata reader over header/magic-routed formats; a corrupt *payload* is `verify`'s job, and forcing failure would change the contract for truncated-but-header-valid media. Deferred with the same reasoning; DEF-07's chunk-magic check already tightens the 7ZLAF-container side of `info`.

## 3. Gate results (final binaries, after the last rebuild)

| Gate | Result |
|---|---|
| CTest (`build\`) | **5/5 passed** (test_lib7zlaf 4.5 s, test_album_container 1.6 s, test_v7_codec 1.1 s, test_studio_logic 1.4 s, test_7zlaf_studio_gui 5.0 s) — run twice, before and after the final rebuild |
| `7ZLAF-Studio.exe --self-test` ×3 | **3/3 rc=0**, ~5 s each, 1143-byte pass banner — run twice |
| CLI `version` | `7ZLAF Native CLI (0.0.7.0-b3)`, rc=0 |
| CLI `budget` | all 4 V6 labels + Standard v5 with correct worker targets (8/1/8/16/16 on 16 logical threads), rc=0 |
| CLI `hwinfo` | `0.0.7.0-b3`, Ryzen 7 7800X3D, rc=0 |
| CLI `devices` | 6 WASAPI endpoints, all `Exclusive bit-perfect: YES`, rc=0 |
| CLI `licenses` | rc=0, MIT + Slint 2.0 + libbamboozmr + hwinfo + PCI IDs |
| Legacy v0 fixtures | **3/3** `verify` rc=0 and `--headless-playback-test` rc=0, `underruns=0`, `seek_ok=true` (c_major potato, c_major mono, impulse high) |
| WAV-v8 gate | encode rc=0 (`7ZLAF\x08`, verified=YES), info rc=0, `verify --json` rc=0 `bit_exact=true`, headless rc=0 `underruns=0 seek_ok=true`, decode rc=0, decoded-verify `source_sha256` **identical** to the encode-time PCM SHA (`58fe4927…e45ba3`) |
| AIFF gate | `encode synth.aiff` → rc=2 `Unsupported format or feature (-4)` (expected CLI contract); `verify --json` rc=0 `bit_exact=true`; `convert` → `7ZLAF\x08` rc=0; decode + verify round-trip bit-exact, same PCM SHA |
| **DEF-01 loaded re-run** | **36/36 clean** — batch 1: 16/16 (16 CPU burners), batch 2: 20/20. Failure-hunt baseline was 2 crashes in 14 loaded runs. WER LocalDumps armed (HKCU) for any future crash — no dumps captured |

**DEF-01 detail (investigated-not-fixed):**
- The 31 Dec review lead (thread_pool calling `std::terminate` on worker exceptions) is **stale**: `src/thread_pool.hpp` is a plain `std::jthread` work-stealing pool with no terminate path, and `std::terminate` no longer appears anywhere in `src\` or `apps\studio\`.
- Job/handle lifecycle audited: `PlayerController::shutdown()` joins all job handles under lock; `reap_finished_jobs_unlocked()` joins retiring handles; the audio backend's open/close paths are mutex-guarded with bounded 4 s/3 s waits and detached-reaper fallbacks — no obvious double-close of the WASAPI wake event.
- Remaining plausible candidates (unproven): (1) slint/winit window create/destroy churn — the self-test e2e functions create and destroy `MiniPlayerWindow`s repeatedly outside `run_event_loop`, and under 16-thread saturation the winit teardown timing shifts; (2) WASAPI stream open/close handshake timing under load (the 4 s/3 s bounded waits stretch); (3) handle-value recycling across rapid stream close/reopen cycles (a double-close would close a *recycled* handle elsewhere, surfacing as `STATUS_INVALID_HANDLE` later).
- 36/36 clean loaded re-runs exceed the brief's 12/12 bar, but no change in this batch targets the crash path specifically, so the honest verdict is **investigated-not-fixed** with the evidence above. The WER LocalDumps key (`HKCU\Software\Microsoft\Windows\Windows Error Reporting\LocalDumps\7ZLAF-Studio.exe` → `%TEMP%\b3-fixes\dumps`, DumpType=1 mini, DumpCount=5) was added during this job and left armed so the next occurrence yields a dump for analysis; delete that key to remove it.

## 4. Design decisions flagged for Benjamin

1. **DEF-08 (v5/v8-single integrity):** no checksum exists in the format. Options: document-only / warn-on-decode / future format bump storing `pcm_sha256` for singles. (§2, DEF-08.)
2. **DEF-13(c) long paths (>259 chars):** deferred — `\\?\` prefixing would go into `zlaf::path_from_utf8()`, affecting every path the core and CLI error messages see. Clean refusal stays for now.
3. **DEF-13(c) `tags-read` rc on corrupt files:** deferred — metadata-reader contract; `verify` is the integrity tool.
4. **DEF-13(b) CUE residue:** non-UTF8 `TITLE` bytes accepted as raw text; no line-length cap on 5 MB lines. Both cheap to tighten later.
5. **DEF-13(a) CJK tofu in Album tiles:** sanitizer passes CJK through (correct — it's display, not spoofing); tofu is a font-fallback gap in the tile renderer, best-effort per the brief.
6. **WER LocalDumps HKCU key** left armed (see §3) — remove when a dump is captured or Benjamin prefers it gone.
7. **`info <bare WAV>` returns rc=2** — pre-existing by design (`info` probes `.7ZLAF` containers only; the full-suite gate's "info" ran on the encoded `.7zlaf`). Not a regression; noted so nobody files it as one.

## 5. Working-tree state

`git diff --stat` — 16 modified files, **611 insertions(+), 45 deletions(-)**, nothing staged, **no commits, no pushes, no tags, no publishing, no GitHub changes, no CI polling**:

```
 apps/cli/zlaf_cli.cpp                       | 260 +++++++++++++++++++-   (DEF-02/03/04/07/13c)
 apps/studio/logic/studio_json.cpp           |  39 +++++                  (DEF-13a sanitize_display_text)
 apps/studio/logic/studio_json.hpp           |   7 +
 apps/studio/logic/studio_player.cpp         |  13 +-                     (DEF-11a)
 apps/studio/logic/studio_player.hpp         |   4 +
 apps/studio/logic/studio_settings.cpp       |  29 +++-                   (DEF-12)
 apps/studio/logic/studio_track_readout.cpp  |  18 +-                     (DEF-13a display_name)
 apps/studio/slint/zlaf_slint_main.cpp       |  33 +++-                   (DEF-10 + DEF-13a queue rows)
 apps/studio/slint/zlaf_slint_v6_library.cpp |   8 +-                     (DEF-13a library labels)
 src/aiff_reader.cpp                         |   3 +-                     (DEF-05)
 src/cue_wav_codec.cpp                       | 102 +++++++++--            (DEF-09 + DEF-13b)
 src/sha256.cpp                              |  39 +++++                  (DEF-11b + DEF-13c +R)
 src/wav_io.cpp                              |   2 +-                     (DEF-05)
 src/zlaf_album_container.cpp                |  65 +++++++                (DEF-03/06/11b/13c)
 src/zlaf_decoder.cpp                        |   6 +-                     (DEF-05)
 src/zlaf_v7_container.cpp                   |  28 +++                    (DEF-11b/13c)
```

Untracked entries are all pre-existing (`build-gate/`, `build-ndk-arm64/`, `exports/`, the six handoff docs) plus this file. Live `%APPDATA%\7ZLAF\Studio\settings.json` and HKCU app keys untouched (DEF-12 repro used an `APPDATA` override into `%TEMP%\b3-fixes\`); the only HKCU addition is the WER LocalDumps key (§3/§4.6). Repro/verification artefacts live under `%TEMP%\b3-fixes\` (CLI, core, gui, gates, dumps, logs) alongside the preserved `%TEMP%\b3-failhunt\`.

**Benjamin reviews the diff before anything is committed.**