# Handoff: v8 single-track integrity check (Benjamin's decision, 1 Jan 2027)

**Status:** **DONE** — DEF-08 option (c), scoped to v8 singles. The v8 single-track encoder now stores the track's PCM SHA-256 in a 40-byte trailer after the payload, flagged by the header's reserved byte; decode and verify compare it when present (mismatch ⇒ `rc=3`, like albums) and fall back to the warn-on-decode path when absent (every pre-change v8 single, all v5). Compatibility proven **both directions** with the saved pre-change binaries; albums untouched; all gates green. Working tree only, built on the uncommitted DEF fixes + warning change. **No commits, no pushes, no tags, no publishing, no GitHub changes, no CI polling.**

- Date (Europe/London): `2027-01-01 ~21:05 GMT`
- Brief: `F:\Models\strata\brief-7zlaf-v8-single-integrity.md`
- Decision chain: failure-hunt DEF-08 → `2027-01-01-b3-defect-fixes-strata.md` §4.1 (option c flagged) → `2027-01-01-def08-warn-strata.md` (option b shipped for v5+v8) → **this job: option (c) for v8 singles**
- Repo: `F:\7ZLAF-Studio-Portable`, `master` @ `8fbb38c`, working tree only
- Worker: single Muse conversation (sequential, no swarm/subagents)
- Files touched by this job: `src/zlaf_encoder.cpp` (+30/−2), `src/zlaf_decoder.cpp` (+49/−6 area), `apps/cli/zlaf_cli.cpp` (warning suppression + rc=3 mapping) — nothing else

## 1. Storage choice and reasoning

**Chosen: 40-byte trailer at EOF + reserved-byte flag in the header.**

- `magic "7ZLAFSHA"` (8 bytes) + **raw 32-byte SHA-256 of the source PCM**, appended after the sixth blob.
- **Header byte 31** — the field the v5 layout marks `/* reserved */` and the encoder always wrote as `0` — is set to `1` by the v8 encoder to mean "integrity trailer present at EOF".

Why this and not an alternative:

1. **The 40-byte header has no room** for 32 bytes of hash (every field is live: magic, ch, sw, sr, frames, num_blocks, part_size, entropy, cross_radius, flags, reserved, tag_len, art_len) — a trailer after the payload is the only non-invasive location.
2. **Both existing v5-layout readers are blob-driven**: the C++ `decode_v5` walks exactly six length-prefixed blobs (`pos + 4 > len` guards per blob) and never looks at bytes past the sixth, and the Android/Kotlin `decodeV5` (`SevenZlafDecoder.kt`) does the same. Neither reads header byte 31 (C++ reads 28/29/30 then jumps to 32; Kotlin identical). So **pre-change readers ignore both the flag and the trailer by construction** — no format-version bump, no size field change, no reader surgery.
3. **The trailer is self-identifying**: the magic at EOF distinguishes "has a trailer" from "doesn't", and the reserved flag distinguishes "encoder promised a trailer" from "legacy file". Flag set + magic missing ⇒ the trailer itself was corrupted ⇒ integrity failure (nothing left to trust). Flag clear ⇒ legacy ⇒ warning path.
4. A **header-embedded hash was ruled out** (no room, would shift every offset); a **separate sidecar file** (ruled out: breaks single-file portability); **trailer-internal CRC** (not needed: the magic check already catches last-byte/trailer corruption because the flag independently promises the trailer — see the one documented blind spot below).

**Blind spot (documented):** a flip targeting header byte 31 itself (1→0) demotes a new file to the warning path (rc=0). The encoder never wrote `1` before this change, so no *existing* file can carry a false flag; only deliberate corruption of that one byte evades the check. Flipping any byte in the payload, the hash, or the trailer magic fails correctly (magic-flip ⇒ corrupt-trailer `VERIFY_FAILED`).

## 2. The change

- **Encoder (`zlaf_encoder.cpp`, `zlaf_encode_pcm_to_v5_buffer`):** header byte 31 written as `1`; trailer appended after the blob assembly and **before** the encode-time Stage-3 verify, so the encoder's own independent SHA-256 verify decodes the file exactly as written (trailer stripped, hash compared). First placement after the verify failed the encoder's own check (flag set, no trailer yet) — caught immediately and moved.
- **Decoder (`zlaf_decoder.cpp`, `zlaf_decode_to_pcm_buffer` dispatch):** for `version == 8`, non-album layout, `len >= 80`: byte 31 == 1 ⇒ require `7ZLAFSHA` at `len-40` — magic OK ⇒ strip 40 bytes before `decode_v5` and compare the decoded PCM's SHA-256 against the stored hash (mismatch ⇒ `ZLAF_ERR_VERIFY_FAILED`); magic bad ⇒ `ZLAF_ERR_VERIFY_FAILED` (corrupt trailer). Flag absent ⇒ unchanged behaviour. `zlaf_decode_file_to_pcm`, `zlaf_decode_file_to_wav`, `zlaf_decode_any_audio_file`, the DLL exports and the headless path all route through this one dispatch.
- **CLI (`zlaf_cli.cpp`):**
  - `single_track_no_checksum_version()` now reads 40 header bytes and returns 0 (no warning) for a v8 single with byte 31 == 1 — the warning is reserved for files with genuinely no stored check.
  - `decode` single-file branch maps `ZLAF_ERR_VERIFY_FAILED` ⇒ **rc=3** (album parity).
  - `verify_one` maps a `VERIFY_FAILED` decode failure ⇒ **rc=3** with an explicit "failed the stored SHA-256 integrity check (v8 single-track trailer)" message (on the non-album path, `VERIFY_FAILED` can only come from this comparison).
- **Unchanged, verified by construction:** `zlaf_update_v5_metadata_buffer` (tags-write/edit) copies the 40-byte header and the trailing payload verbatim — flag and trailer survive a tag rewrite, and the PCM (hence the hash) is untouched. Proven in §3 case 6.

## 3. Compatibility findings (other parsers of the v8 single layout)

| Consumer | Finding |
|---|---|
| **C++ `decode_v5`** (pre-change readers) | Blob-driven; never reads byte 31 or bytes past blob 6 ⇒ trailer invisible. **Proven**: saved pre-change `7zlaf-cli.exe` decodes + verifies a NEW v8 single rc=0, bit-exact (`[PASS]`, decoded PCM SHA `58fe4927…` identical to source) |
| **Android/Kotlin `SevenZlafDecoder.kt decodeV5`** | Same blob-driven structure (six length-prefixed blobs, header fields 28/29/30 then 32) ⇒ trailer invisible, playback unaffected. **Flagged, not changed**: the Kotlin decoder does not perform the hash comparison itself — adding it there is a separate Kotlin change (out of scope per the brief's "fix in scope only where the same comparison belongs"; the C++ paths all compare) |
| **Android tag writers (`SevenZlafV5TagWriter.kt`)** | Streaming rewriter: 40-byte fixed header + tags + art + "trailing compressed audio payload verbatim" ⇒ flag and trailer preserved across an Android tag save (same shape as the C++ updater, proven there) |
| **DLL (`7zlaf_core.dll`)** | `zlaf_decode_file_to_pcm` / `zlaf_decode_to_pcm_buffer` live in the same translation unit as the dispatch ⇒ comparison applies automatically to every DLL consumer |
| **Headless playback path** | `--headless-playback-test` decodes via `zlaf_decode_file_to_pcm` ⇒ comparison applies (a corrupted new-style v8 single now fails the headless test: rc=2 with the decode error, proven in §3 case 7) |
| **GUI (Slint + Qt)** | Both decode through the core library ⇒ a corrupted v8 single now surfaces as a decode error instead of silently wrong PCM (no stderr warning in the GUI — out of scope per the brief) |
| **Encoder callers** | `zlaf_encode_wav_to_v5_file`, `zlaf_convert_any_audio_to_v5_file` (8-bit path), `encoder_benchmark`, `cd_optical` (CD rip to .7ZLAF) all go through `zlaf_encode_pcm_to_v5_buffer` ⇒ every newly written v8 single carries the trailer; benchmark decode strips it via the same dispatch |
| **`zlaf_probe_buffer` / `info` / `tags-read`** | Header-only field reads ⇒ unaffected |

## 4. Proof output (final `build\7zlaf-cli.exe`, artefacts in `%TEMP%\b3-fixes\v8int\`)

| # | Case | Result |
|---|---|---|
| 1 | **New v8 single** (encode 1 s 440 Hz synth) | File: 5,542 B, **byte31=1**, trailer magic `7ZLAFSHA` at EOF. `verify` **rc=0** `[PASS] bit-exact round trip` — **no warning**. `decode` **rc=0** — **no warning** |
| 2 | **Same file, last byte flipped** (XOR 0xFF) | `verify` **rc=3** — `verify: 'flipped.7zlaf' failed the stored SHA-256 integrity check (v8 single-track trailer)`. `decode` **rc=3** — `Decode failed: Lossless SHA-256 verification failed (-5)` |
| 3 | **Pre-change v8 single** (byte31=0, saved from the warn-job build) via new CLI | `decode` rc=0 **with** the no-checksum warning; `verify` rc=0 **with** the warning — legacy warning path intact |
| 4 | **OLD pre-change binary reads the NEW file** | `cli_prechange.exe decode new.7zlaf` **rc=0** (old warning fires — the old code doesn't know the trailer; harmless), `verify` **rc=0 `[PASS] bit-exact`**, decoded PCM SHA `58fe4927…` identical to the source. **Compatibility proven both directions** |
| 5 | **v8 album** (6-track Lossless Horizons) | `verify` rc=0 `[PASS] bit-exact 7ZLAF v8 container`, `decode` rc=0 — **no new warnings**, album path untouched |
| 6 | **tags-write round-trip** on the new single | rc=0; byte31=1 and trailer magic still present afterwards; re-decode rc=0, no warning |
| 7 | **Headless playback** | new file rc=0; flipped file rc=2 (fails the decode — the check now bites the CI smoke path too) |

## 5. Gate results (final binaries)

| Gate | Result |
|---|---|
| CTest (`build\`) | **5/5 passed** (12.7 s) |
| `7ZLAF-Studio.exe --self-test` ×3 | **3/3 rc=0** |
| CLI `version` | `7ZLAF Native CLI (0.0.7.0-b3)`, rc=0 |
| CLI `budget` / `hwinfo` / `devices` / `licenses` | all rc=0 |
| WAV-v8 round-trip | encode rc=0 (byte31=1, `7ZLAFSHA` trailer), `info` rc=0, `verify --json` rc=0 `bit_exact=true`, headless rc=0 `underruns=0 seek_ok=true`, decode rc=0, decoded-verify `source_sha256` **identical** to encode-time PCM SHA (`58fe4927…`) |
| AIFF round-trip | `encode` → rc=2 `(-4)` expected contract; `verify --json` rc=0 `bit_exact=true`; `convert` → rc=0; verify/decode/verify bit-exact, same PCM SHA |

No regressions. The v5 warn-on-decode behaviour from the previous job is unchanged (v5 files never carry the flag).

## 6. Working-tree state

`git diff --stat` — **17 files, 749 insertions(+), 48 deletions(-)**: the 16 defect-fix files (unchanged by this job except `zlaf_cli.cpp` growing 310→328) plus `src/zlaf_encoder.cpp` (+30/−2) and the decoder dispatch (~49 lines). Nothing staged; `master` @ `8fbb38c`; **zero commits** across all three jobs. Untracked: the two prior handoffs plus this file. Pre-change binaries saved at `%TEMP%\b3-fixes\v8int\{cli,studio}_prechange.exe` for any future compatibility comparison. Installed b2 app and live settings untouched.

**Benjamin reviews the diff before anything is committed.**