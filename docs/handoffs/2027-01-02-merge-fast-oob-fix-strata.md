# 7ZLAF merge_fast OOB fix + artwork DoS guards — Strata

- Date: 2027-01-02 (job run 00:32–01:05 UTC)
- Analyst: Strata (single conversation, sequential; no swarm, no subagents)
- Brief: `F:\Models\strata\brief-7zlaf-merge-fast-oob-fix.md` (approved by Benjamin)
- Predecessor: `docs/handoffs/2027-0101-v8-analysis-strata.md` (the analysis that confirmed the defect and flagged suspicions 3.1/3.2)
- Workspace: `F:\7ZLAF-Studio-Portable` — working tree on top of master `8fbb38c` + the uncommitted defect-fix batch. **Working tree only: no commits, no pushes, no tags, no publishing, no GitHub changes, no CI polling.**

**Status: DONE.** All three fixes implemented in `src/zlaf_album_container.cpp` (plus one new regression test in `tests/cpp/test_album_container.cpp`). Re-grep clean. Pre-fix vs post-fix repro evidence captured with the *same* binaries before and after the rebuild (the `build-gate\` tree was still pre-fix when the job started, which made the before/after comparison exact). Valid-album merge/edit/unpack outputs **byte-identical** pre vs post. Crafted wrap inputs rejected; crafted 2^40 lengths fail with CORRUPT instead of crashing. **All gates green: CTest 5/5 in both builds (with the new test), --self-test ×3, CLI smoke, legacy fixtures 3/3, WAV-v8 and AIFF bit-exact.**

---

## 1. What changed

Two files touched; no API, signature, or format changes.

### FIX A (confirmed defect) — `src/zlaf_album_container.cpp`, `zlaf_album_merge_fast`

**A1 — chunk-entry bounds check** (now at lines 2350-2360; was 2351-2355 pre-fix):

```cpp
// BEFORE (addition form — wraps in u64 for relative_offset near 2^64):
const uint64_t abs_off = hdr.audio_offset + e.relative_offset;
if (abs_off + e.compressed_bytes > hdr.chunk_table_offset) {
    copy_cstr(err_out, err_cap, "Input V6 chunk out of bounds");
    return ZLAF_ERR_CORRUPT;
}

// AFTER (subtraction form, as at lines 1341 / 1555 / 2333 of the same file):
const uint64_t abs_off = hdr.audio_offset + e.relative_offset;
/* Subtraction form (as at zlaf_album_get_chunks_file / verify_file /
 * zlaf_decode_to_pcm_buffer): the addition form wraps in u64 for a
 * crafted relative_offset near 2^64 and admitted OOB iterators. */
if (abs_off > hdr.chunk_table_offset || e.compressed_bytes > hdr.chunk_table_offset - abs_off) {
    copy_cstr(err_out, err_cap, "Input V6 chunk out of bounds");
    return ZLAF_ERR_CORRUPT;
}
```

Same error string and return code (`ZLAF_ERR_CORRUPT`); the second iterator at (now) line 2367 (`raw.begin() + (ptrdiff_t)(abs_off + e.compressed_bytes)`) is now protected because the check guarantees `abs_off + compressed_bytes ≤ chunk_table_offset ≤ file_size` — no wrap possible.

**A2 — manifest artwork span check** (now at lines 2341-2349; was 2341-2345 pre-fix):

```cpp
// BEFORE:
const uint64_t abs_off = hdr.artwork_offset + a.byte_offset;
if (abs_off + a.byte_length <= hdr.manifest_offset) { ... embed ... }

// AFTER (skip-on-fail behaviour preserved, per the brief):
const uint64_t abs_off = hdr.artwork_offset + a.byte_offset;
/* Subtraction form (skip-on-fail preserved): the addition form
 * wrapped in u64 for a crafted manifest byte_offset near 2^64. */
if (abs_off <= hdr.manifest_offset && a.byte_length <= hdr.manifest_offset - abs_off) { ... embed ... }
```

### FIX B (suspicion 3.1) — `zlaf_album_edit_inplace` artwork read (now at lines 2855-2884)

Added before the resize/loop body, using `art_span = hdr.manifest_offset - hdr.artwork_offset` (safe: `validate_header_bounds` guarantees `artwork_offset ≤ manifest_offset`):

```cpp
if (a.byte_offset > art_span || a.byte_length > art_span - a.byte_offset) {
    copy_cstr(err_out, err_cap, "Artwork blob out of bounds");
    return ZLAF_ERR_CORRUPT;
}
```

and after the read:

```cpp
if (!f || static_cast<uint64_t>(f.gcount()) != a.byte_length) {
    copy_cstr(err_out, err_cap, "Failed reading artwork blob");
    return ZLAF_ERR_IO;
}
```

(Bounds violation → `ZLAF_ERR_CORRUPT` per the brief; short read → `ZLAF_ERR_IO`, matching the existing `zlaf_album_extract_artwork_file` convention at lines 1444-1448.)

### FIX C (suspicion 3.2) — `zlaf_album_unpack_fast` artwork read (now at lines 2598-2625)

Identical treatment inside the `t.art_id` lookup: the same subtraction-form span check before `std::vector<uint8_t> ab(a.byte_length)` (→ `ZLAF_ERR_CORRUPT`), and the same gcount check after the read (→ `ZLAF_ERR_IO`), where previously there was **no** gcount check at all.

### Regression test — `tests/cpp/test_album_container.cpp`

New `test_merge_fast_bounds_and_artwork_guards(tmp)` (appended before the closing `} // namespace`, registered in `main` after `test_v7_pcm_roundtrip_and_events`). It packs a 1-track album with embedded PNG artwork, then checks:

1. control merge of the untouched album → `ZLAF_OK`;
2. chunk entry 0 `relative_offset = 2^64−937` → merge rejects `ZLAF_ERR_CORRUPT` (old code: OOB read);
3. manifest `byte_offset = 2^64−500`, `byte_length = 2^64−100` (with `art_id` nulled so the skipped blob leaves no dangling reference) → merge `ZLAF_OK` and the merged output probes with `artwork_count == 0` (old code: OOB copy/crash);
4. manifest `byte_length = 2^40` → `zlaf_album_edit_inplace` and `zlaf_album_unpack_fast` both return `ZLAF_ERR_CORRUPT` (old code: 1 TiB resize → `std::terminate`).

Manifest surgery in the test is small local helpers (replace a JSON uint value; rebuild file tail + `manifest_length` + header CRC-32 via `zlaf_crc32_ieee`). No production code involved beyond the API under test.

---

## 2. Re-grep result (remaining addition-form checks)

`Select-String` over `src/*.cpp` and `src/*.hpp` for `(abs_off|byte_offset|relative_offset|byte_length|compressed_bytes) + ` returns exactly two hits after the fix:

- `zlaf_album_container.cpp:2367` — the second `raw.begin()` iterator inside the now-fixed merge chunk loop; guarded by the subtraction check immediately above it (sum ≤ `chunk_table_offset` ≤ file size), no fix needed.
- `cd_optical.cpp:1933` — `std::min<int64_t>(raw_size, base_byte_offset + target_bytes)`, a size computation, not a bounds check.

A broader sweep for `(abs_off|_off|offset|pos|base) + <expr> (> |<= |>= |< )` across `src/` (~55 hits in aiff_reader, cd_optical, ctdb_verify, cue_wav_codec, flac_reader, media_tags, ogg_reader, sha256, wav_io, zlaf_decoder, zlaf_v6_chunk, zlaf_v7_codec) shows the same shape everywhere else, but with operands that cannot wrap u64:

- `pos + len32` patterns where `pos` is bounded by a buffer of at most 2^32 bytes and `len32` is a u32 field — sum < 2^33 (flac/media_tags/ogg/cue/sha256/zlaf_decoder blob loops etc.);
- `offset + csize32 > file_sz` in `wav_io.cpp:102/112/156` — would need a file above 2^64−2^32 (~16 EB) to wrap; identical theoretical nuance to `validate_header_bounds`' own `chunk_table_offset + tbl_bytes`;
- `rpos + L` / `qpos + L` in `zlaf_decoder.cpp:1654/1675/1721` — both operands memory-bounded size_t values.

**None of these can wrap on any real file; no further fixes made.** The two merge_fast sites were the only ones where an attacker-controlled u64 offset met an attacker-controlled length in the same expression.

---

## 3. Proof — crafted inputs, before vs after

Method: fixtures and crafted files built under `%TEMP%\oobfix\`; **the "before" runs used `build-gate\7zlaf-cli.exe` as it stood before this job's rebuild** (the tree was still pre-fix), the "after" runs used the rebuilt `build\7zlaf-cli.exe`. Craft tool: `%TEMP%\oobfix\craft.py` (header parse, chunk-table/manifest patch, `manifest_length` + header CRC-32 fixup; CRC algorithm matches `zlaf_crc32_ieee`).

Fixtures:

- `dirA\` = two legacy v0 fixture `.7zlaf` files → `pack` → `albumA.7zlaf` (v8 album, 2 v5-frame tracks, 99 B embedded art).
- `dirB\` = `synth.wav` + `aiff_dec.wav` → `convert --single-file` → `albumB.7zlaf` (v8 album, 2 v6-chunk tracks), then `edit --cover _cover.png` (99 B art blob, `art_0`, referenced by track 1).

Crafted from `albumB.7zlaf` (header verified: magic `7ZLAF\x08`, 2 chunks, `tbl_off=92103`, `art_off=92143`, `man_off=92242`, `man_len=1576`, header CRC OK):

| Craft | Patch | Old-check arithmetic | New-check arithmetic |
|---|---|---|---|
| `cw.7zlaf` | entry0 `relative_offset = 2^64−936` | `abs_off = 2^64−873`; `abs_off+4423` wraps to 3550 ≤ 92103 → **passes** | `abs_off > tbl_off` → **reject** |
| `aw.7zlaf` | manifest `byte_offset = 2^64−500`, `byte_length = 2^64−100` | `abs_off = 91642`; sum wraps to 91541 ≤ 92242 → **passes** → copy of 2^64−100 bytes | `byte_length > man_off − abs_off` → **skip** |
| `aw2.7zlaf` | as `aw` + `art_id: null` on tracks | same | same (skip), output stays manifest-consistent |
| `ah.7zlaf` | manifest `byte_length = 2^40`, offset unchanged | `resize(2^40)` → 1 TiB alloc | `byte_length > art_span(99) − byte_offset` → **reject** |

### Results (commands: `7zlaf-cli.exe pack <dir> <out> -f`, `edit <album> --album X`, `unpack <album> <dir> -f`, `info`)

| Case | BEFORE (pre-fix build-gate binary) | AFTER (post-fix build\ binary) |
|---|---|---|
| merge `cw` | **rc=3** — check passed, chunk 0 copied from 873 bytes *before* the heap buffer; post-pack CRC verify caught the garbage: `Chunk 0 (track 1) CRC-32 mismatch: expected 0x998F4375, got 0xCB76768D`. Memory-unsafe read proven (a heap-shaped the bytes would have leaked) | **rc=2** `pack failed: Input V6 chunk out of bounds` |
| merge `aw` | **rc=−1073741819 (0xC0000005)** — ACCESS_VIOLATION in the 2^64−100 byte artwork copy | **rc=3** with `art_id` left dangling: `tracks[].art_id references unknown artwork blob: art_0` — blob skipped, no crash, no leak; the output's own manifest validation (correctly) flags the dangling reference |
| merge `aw2` (no dangling ref) | (same crash class) | **rc=0**; `info` rc=0, `Artwork: none (0 deduplicated blobs)` — clean skip, consistent output |
| `edit ah` | **rc=−1073740791 (0xC0000409)** — 1 TiB `resize` → bad_alloc → terminate | **rc=2** `edit failed: Artwork blob out of bounds` (no allocation attempted) |
| `unpack ah` | **rc=−1073740791 (0xC0000409)** — same | **rc=2** `unpack failed: Artwork blob out of bounds` |

Raw logs: `%TEMP%\oobfix\prefix_log.txt`, `%TEMP%\oobfix\postfix_log.txt`.

### Byte-identical valid behaviour (pre vs post)

| Artefact | Pre-fix SHA-256 | Post-fix | Identical |
|---|---|---|---|
| `pack dirA → albumA.7zlaf` | `92FA2A446AAEFAC4340F705DD6AA8FC7E6D1D1940D2AD31D4B39B8132345981C` | same hash | ✓ |
| `convert dirB → albumB.7zlaf` + `edit --cover` | `98FDE730464B8FD1C6281A5477C4E8742FD1402F9FBCF2F156CD9DCBC453736E` | same hash | ✓ |
| `unpack albumA` (2 files) | — | per-file hashes equal | ✓ |
| `unpack albumB` (2 files) | — | per-file hashes equal | ✓ |

(Plus the CTest suite's own `test_pack_determinism_dedup_verify_edit` byte-identity checks pass unchanged.)

---

## 4. Gate results (final binaries)

| Gate | Result |
|---|---|
| CTest (`build\`) | **5/5 passed** (14.9 s) — includes the new `test_merge_fast_bounds_and_artwork_guards` inside `test_album_container` |
| CTest (`build-gate\`) | **5/5 passed** (13.0 s) |
| `7ZLAF-Studio.exe --self-test` ×3 | **3/3 rc=0**, 1143-byte pass banner each |
| CLI smoke (`version`, `budget`, `hwinfo`, `devices`, `licenses`) | **5/5 rc=0** |
| Legacy v0 fixtures ×3 | **3/3** `verify` rc=0 **and** `--headless-playback-test` rc=0 (c_major potato, c_major mono standard, impulse high) |
| WAV-v8 gate | `convert synth.wav` rc=0 → `.7ZLAF v8`; `info` rc=0; `verify --json` rc=0 `bit_exact=true`; headless rc=0; `decode` rc=0 |
| AIFF gate | `encode synth.aiff` rc=2 (expected CLI contract); `verify --json` rc=0; `convert` rc=0; `decode` rc=0; `verify --json` rc=0 `bit_exact=true`, source PCM SHA `58fe4927…` (same as the prior handovers' value) |

Gate sequence note: CTest/self-test/smoke/fixtures/WAV/AIFF were first run green after the source fixes (before the test file existed); after adding the regression test only `test_album_container` recompiled/relanked, CTest was re-run 5/5 in both builds, and the non-CTest gates were re-confirmed against the final binaries (results above are from the final-binary runs).

---

## 5. Notes, nuances, and what was deliberately left alone

1. **`aw` merge rc=3 is correct behaviour, not a workaround.** With the blob skipped, the output manifest's track still referenced `art_0`; the format's own `validate_album_manifest` rejects a dangling `art_id`, so the CLI's post-pack verify fails with rc=3. The merge itself returns OK and is memory-safe; the `aw2` variant (no reference) shows the fully clean rc=0 path. The C++ regression test nulls `art_id` for the same reason. A future hardening option (out of scope) would be for merge_fast to clear `art_id` when its blob is skipped.
2. **Residual wrong-content nuance (all call sites, memory-safe).** If a crafted offset wraps `abs_off` to a *small* value (e.g. `relative_offset = 2^64−64` → `abs_off = 0`), both the old and the new checks pass and the read is *in bounds* but points at the wrong file region. This is identical at every other consumer (`get_chunks_file`, `verify_file`, the album decode path, the v7 reader) — the subtraction form fixes memory safety everywhere; content-level pinning would need per-entry hashing, which the format only has for chunk contents (checked after read). Recorded, not fixed.
3. **`wav_io.cpp` chunk-scan additions** (`offset + csize32 > file_sz`, lines 102/112/156): same shape as `validate_header_bounds`' internal sum — wrap requires a >16 EB file. Flagged, not fixed (§2).
4. **Error-code choice for gcount failures** in Fixes B/C: `ZLAF_ERR_IO`, matching `zlaf_album_extract_artwork_file`'s existing short-read convention; bounds violations use `ZLAF_ERR_CORRUPT` per the brief.
5. `zlaf_album_edit_inplace`'s artwork read still has no CRC (the format stores none for blobs) — unchanged, out of scope.

---

## 6. Files touched / read

**Modified (working tree, uncommitted):**

| File | Change |
|---|---|
| `src/zlaf_album_container.cpp` | Fix A1 (~2350-2360), Fix A2 (~2341-2349), Fix C (~2598-2625), Fix B (~2855-2884) — three hunks, +~33 lines net on top of the pre-existing uncommitted batch |
| `tests/cpp/test_album_container.cpp` | New regression test (+~140 lines) and its registration in `main` |

**Read during the job (beyond the analysis job's reads):** `apps/cli/zlaf_cli.cpp` lines 2242-2361 (`pack_single_file_album_cmd`), 2826-2935 and 3060-3170 (`pack`/`decode`), 3717-3788 (`edit`), 4158-4263 (`verify`/`convert`); `tests/cpp/test_album_container.cpp` lines 1-200, 297-451, 1130-1192; `docs/handoffs/2027-01-01-b3-defect-fixes-strata.md`, `2027-01-01-v8-single-integrity-strata.md`, `2027-01-01-def08-warn-strata.md` (gate definitions); `include/zlaf/zlaf_album.h` (constants, grep); `F:\Models\strata\brief-7zlaf-merge-fast-oob-fix.md`.

**Builds:** `build\` and `build-gate\` (both Ninja/Release, same source dir), rebuilt via `vcvars64` + `cmake --build`. Repro/craft artefacts under `%TEMP%\oobfix\` (`craft.py`, `postfix.ps1`, `prefix_log.txt`, `postfix_log.txt`, fixtures, crafted files, outputs). Nothing else in the tree was touched; no commits/pushes/tags/GitHub/CI.

---

*Job ends here. Follow-ups not started, per the brief:* none required; optional hardening ideas recorded in §5 items 1-3 for Benjamin's discretion.