# 7ZLAF v8 format code analysis — Strata trusted redo

- Date: 2027-01-01 (job run 2027-01-01 23:56 UTC → 2027-01-02)
- Analyst: Strata (single conversation, sequential; no subagents)
- Brief: `F:\Models\strata\brief-7zlaf-v8-analysis-test.md` (approved by Benjamin)
- Workspace: `F:\7ZLAF-Studio-Portable`, working tree as-is (master `8fbb38c` + uncommitted fixes; `git status` shows modified `src/zlaf_decoder.cpp`, `src/zlaf_encoder.cpp`, `src/zlaf_album_container.cpp`, `src/zlaf_v7_container.cpp`, `apps/cli/zlaf_cli.cpp` and others). Assessed as-is; nothing was modified.
- Context: redo of an earlier analysis by another tool whose report was substantially fabricated. This report cites only code actually read in this tree; every claim carries file, function and line numbers.

---

## 0. Do the four named functions exist?

All four names from the earlier report **do exist in the source**, verbatim:

| Suspect name | Exists? | Where |
|---|---|---|
| `encode_stored_png` | Yes | `src/zlaf_decoder.cpp:139` (anonymous namespace) |
| `decompress_7zart` | Yes | `src/zlaf_decoder.cpp:200` (anonymous namespace; re-exported via `zlaf::v5_kernel::decompress_7zart_payload`, `src/zlaf_decoder.cpp:1490-1497`, declared `src/zlaf_v7_codec.hpp:71`) |
| `checked_mul_size` | Yes — two copies | `src/zlaf_decoder.cpp:78-90`; `src/audio_ring.cpp:10-21` |
| `validate_header_bounds` | Yes | `src/zlaf_album_container.cpp:192-220` (anonymous namespace) |

So the earlier report did not invent the function names. Whether its *claims* about them were right is ruled on below.

v8 format shape (as read): a v8 file is either a **single-track** container — byte-identical 40-byte-header layout to v5, magic `7ZLAF\x08`, BZMR payloads, optional reserved-byte-31 flag and 40-byte `7ZLAFSHA` trailer (`src/zlaf_encoder.cpp:2183-2248`) — or an **album** container with the v6 64-byte-header layout, magic `7ZLAF\x08` (`src/zlaf_album_container.cpp:44-47`). Disambiguation: `is_v8_album_layout` (`src/zlaf_decoder.cpp:106-108`) and `is_v8_single_magic` (`src/zlaf_album_container.cpp:75-80`).

---

## 1. Verdict table — the four suspects

| # | Suspect (earlier report) | Verdict | Basis |
|---|---|---|---|
| 1 | Overflow in `encode_stored_png` | **NOT PRESENT** (no reachable overflow) | Function's own size math is unguarded, but its single caller bounds `w*h ≤ 32,000,000` and `ch ∈ 1..4` first; worst allocation ≈ 164 MB, fits even a 32-bit `size_t`. §2.1 |
| 2 | Overflow in `decompress_7zart` | **NOT PRESENT** | All three payload paths (LZMA / planar / JPEG) audited; every read is bounds-checked or budget-limited. §2.2 |
| 3 | Gaps in `checked_mul_size` | **NOT PRESENT** (in the function) | Both copies are the textbook-correct checked form; every size multiplication I found on the v8 decode paths goes through them. The real gap in this neighbourhood is an *addition* overflow in `zlaf_album_merge_fast` — a different operation, reported in §2.4/§2.5. §2.3 |
| 4 | Gaps in `validate_header_bounds` | **CONFIRMED** — with the location corrected | The function body is internally sound, but by design it validates only section *placement*, not chunk-table entries or artwork spans; the `zlaf_album_merge_fast` call site re-checks entries with an addition-form comparison that wraps in u64, giving an attacker-controlled out-of-bounds heap read. The gap is real and reachable; it lives in the consumer, not in the function body. §2.4, §2.5 |

---

## 2. Confirmed defects (quoted evidence)

### 2.1 Suspect 1 — `encode_stored_png`: no reachable overflow

`src/zlaf_decoder.cpp`, `encode_stored_png`, lines 139-151:

```cpp
std::vector<uint8_t> encode_stored_png(uint32_t w, uint32_t h, uint8_t ch, const std::vector<std::vector<uint8_t>> &planes) {
    uint8_t color_type = (ch == 4) ? 6 : ((ch == 3) ? 2 : ((ch == 2) ? 4 : 0));
    size_t row_bytes = 1 + static_cast<size_t>(w) * ch;
    std::vector<uint8_t> raw(row_bytes * h, 0);
```

The size math at lines 141-142 is unchecked in isolation: `(size_t)w * ch` and `row_bytes * h` could in principle wrap. However:

- A repository-wide grep over `src/`, `include/`, `apps/` for `encode_stored_png` finds exactly two hits: the definition (`zlaf_decoder.cpp:139`) and one call, `src/zlaf_decoder.cpp:271` inside `decompress_7zart`'s planar path. It is in an anonymous namespace, so no external caller is possible.
- The caller's guard, `decompress_7zart` line 223, runs before the call:

```cpp
if (w == 0 || h == 0 || ch == 0 || ch > 4 || static_cast<uint64_t>(w) * h > 32000000ULL) {
    return ZLAF_ERR_CORRUPT;
}
```

- With `w*h ≤ 32,000,000` and `1 ≤ ch ≤ 4`: `row_bytes ≤ 1 + 4w`, and `row_bytes * h = h + (w*ch)*h ≤ h + 4·(w·h)` — maximised at `w=1, h=32,000,000, ch=4` giving 160,000,000 bytes. No overflow even with a 32-bit `size_t`.
- Plane indexing (line 148, `planes[c][y*w + x]` with `y<h, x<w, c<ch`) stays inside `plane_sz = w*h` vectors allocated at line 239.

**Ruling: NOT PRESENT.** Caveat worth recording (suspicion-grade, §3.4): the function is safe only *because* of its caller's guard; lines 141-142 carry no internal check of their own.

### 2.2 Suspect 2 — `decompress_7zart`: no overflow found

`src/zlaf_decoder.cpp:200-738`. Three payload paths, all audited:

**LZMA path** (lines 208-217): magic `7ZART\x01`, remainder handed to `zlaf::xz_decompress` with `kArtXzMemLimitBytes` / `kArtXzMaxOutputBytes` caps. The shim (`src/xz_codec.cpp:132-170`) passes `dop.memlimit` and `dop.max_output` to pandaco and grows the output buffer only up to the caller's cap (lines 150-163). No arithmetic on attacker lengths here.

**Planar path** (lines 218-273): guard at line 223 (quoted above); `plane_sz = (size_t)w * h` (line 226) ≤ 32e6; `max_planar_bytes = min(kArtXzMaxOutputBytes, plane_sz * ch + 4096)` (line 227) ≤ 128,004,096 — fits any `size_t`; `raw.size() < plane_sz * ch → CORRUPT` (line 238); plane memcpy (line 241) and the two filter loops (lines 246-259) index only within `y*w+x < plane_sz`; RGB conversion (lines 261-269) indexes `plane_sz`. No overflow.

**JPEG path** (lines 274-735), the complex one:
- Block table: each of 6 blocks checked `pos + 4 > stored_len` and `pos + blens[i] > stored_len` (lines 280-287); `pos` bounded by `stored_len` + one u32, no wrap on 64-bit.
- Per-block decompression via `dec_opt` lambda with a shared `rem_art_budget` (lines 290-303): `l > rem_art_budget → CORRUPT` for stored blocks, output cap for xz blocks.
- Meta segment parse: `mp >= meta_raw.size()`, `mp + 4`, `mp + slen`, `mp + niv*2` all checked (lines 332-348); `niv*2` cast to `size_t` before add (line 345).
- `unpack_streams`: `p + 4 > src.size()` and `p + l > src.size()` per span (lines 355-358).
- SOF: precision, `w*h > 32,000,000 → CORRUPT` (lines 451-459), `nc ∈ 1..4` with `plen ≥ 6+3nc` (line 461), `hs/vs ∈ 1..4` (line 469).
- Progressive nz maps: `nzb64 > 256 MiB → CORRUPT` before the `size_t` cast (lines 478-482).
- MCU arithmetic is `int`: `sof.w * sc.hs ≤ 4 × 32e6 = 1.28e8 < INT_MAX` (lines 559-560); `total_mcus` bounded by roughly `w*h/64` rounded up, fits int.
- nz writes: `b_base + 64 > nz.size() → CORRUPT` (lines 645-646); every subsequent `nz[b_base + k]` has `k ≤ se < 64` (checks at lines 662, 704; `se` validated `ss ≤ se < 64` at line 569).
- Huffman/DHT: `hp + 17 > plen` and `hp + tot > plen` (lines 488, 495); `syms[s_idx]` covered by `tot`.
- Bit readers (`BitReader::read_bits`) set `ok=false` on exhaustion; checked every MCU (line 722).

**Verdict: NOT PRESENT.** Every attacker-controlled length on all three paths is bounds-checked or budget-capped before use.

### 2.3 Suspect 3 — `checked_mul_size`: no gap in the function

`src/zlaf_decoder.cpp:78-90`:

```cpp
inline bool checked_mul_size(uint64_t a, uint64_t b, size_t &out) noexcept {
    if (a == 0 || b == 0) { out = 0; return true; }
    const uint64_t max_sz = static_cast<uint64_t>(std::numeric_limits<size_t>::max());
    if (a > max_sz || b > max_sz || a > max_sz / b) { out = 0; return false; }
    out = static_cast<size_t>(a * b);
    return true;
}
```

This is the correct checked form: zero short-circuit, width pre-check (matters only on 32-bit `size_t`), and the division test `a > max_sz / b` which cannot itself overflow. `checked_mul3_size` (lines 92-99) chains two of them correctly; `checked_add_size` (lines 110-117) uses the `a > MAX - b` form, also correct. The second copy in `src/audio_ring.cpp:10-21` is the same test in the `size_t` domain — correct.

Coverage check: every size computation on the v8 decode paths I read goes through these helpers — `decode_v1` (line 807), `decode_v2` (lines 844-858, 886, 892-893), `decode_v3_v4` (lines 1001-1004, 1039-1043, 1090-1094, 1159), `decode_v5` (lines 1299-1302, 1340-1342, 1377-1381, 1450), the album path of `zlaf_decode_to_pcm_buffer` (line 2304), `fast_unpack_rice_to_res`'s `L*k` (line 1720, `L ≤ total_res` bounded by the `qpos + L > total_res` check at line 1654).

**Ruling: NOT PRESENT** as a gap in `checked_mul_size` itself. The one genuine arithmetic hole I found in this neighbourhood is an **addition** overflow (not multiplication) in `zlaf_album_merge_fast` — §2.4/§2.5.

### 2.4 Suspect 4 — `validate_header_bounds`: CONFIRMED gap (in its consumer)

The function, `src/zlaf_album_container.cpp:192-220`:

```cpp
bool validate_header_bounds(const V6Header &h, uint64_t file_size, std::string &err) {
    if (h.audio_offset != ZLAF_V6_HEADER_SIZE) { ... }
    if (h.chunk_table_offset < h.audio_offset || h.chunk_table_offset > file_size) { ... }
    const uint64_t tbl_bytes = static_cast<uint64_t>(h.chunk_count) * ZLAF_V6_CHUNK_ENTRY_SIZE;
    if (tbl_bytes > file_size - h.chunk_table_offset) { ... }
    if (h.artwork_offset < h.chunk_table_offset + tbl_bytes || h.artwork_offset > file_size) { ... }
    if (h.manifest_offset < h.artwork_offset || h.manifest_offset > file_size) { ... }
    if (h.manifest_length == 0 || h.manifest_length > 64ULL * 1024ULL * 1024ULL ||
        h.manifest_length > file_size - h.manifest_offset) { ... }
    return true;
}
```

**The body is internally sound**: every subtraction is protected by a preceding `≤ file_size` check on the same operand; `tbl_bytes = u32 × 20` fits u64; the `chunk_table_offset + tbl_bytes` sum can only wrap for files above ~16 EB. It validates section *placement* only — it never inspects chunk-table *entries* (`relative_offset`, `compressed_bytes`) or artwork manifest spans. That is a defensible design **iff every consumer re-checks entries with the subtraction form**. Most do:

- `zlaf_album_get_chunks_file`, line 1341: `if (abs_off > hdr.chunk_table_offset || e.compressed_bytes > hdr.chunk_table_offset - abs_off)` ✓
- `zlaf_album_verify_file`, line 1555: `if (abs_off > audio_end || e.compressed_bytes > audio_end - abs_off)` ✓
- `zlaf_decode_to_pcm_buffer` album path, line 2333: `if (rel_off > audio_span || cbytes > audio_span - rel_off)` ✓
- `zlaf_v7_reader_extract_artwork`, `src/zlaf_v7_container.cpp:2307`: `if (a.byte_offset > art_span || a.byte_length > art_span - a.byte_offset)` ✓
- `zlaf_album_extract_artwork_file`, lines 1435-1436: two-term subtraction form ✓

**`zlaf_album_merge_fast` does not.** It uses the addition form in two places — and both wrap.

### 2.5 Confirmed defect A — `zlaf_album_merge_fast` chunk-entry check wraps (u64 addition overflow)

`src/zlaf_album_container.cpp:2349-2357`:

```cpp
for (uint32_t c = 0; c < hdr.chunk_count; ++c) {
    ChunkTableEntry e = decode_chunk_entry(raw.data() + hdr.chunk_table_offset + static_cast<size_t>(c) * ZLAF_V6_CHUNK_ENTRY_SIZE);
    const uint64_t abs_off = hdr.audio_offset + e.relative_offset;
    if (abs_off + e.compressed_bytes > hdr.chunk_table_offset) {
        copy_cstr(err_out, err_cap, "Input V6 chunk out of bounds");
        return ZLAF_ERR_CORRUPT;
    }
    std::vector<uint8_t> cdata(raw.begin() + static_cast<std::ptrdiff_t>(abs_off),
                               raw.begin() + static_cast<std::ptrdiff_t>(abs_off + e.compressed_bytes));
```

`e.relative_offset` (u64) and `e.compressed_bytes` (u32) come straight from the file's chunk table. Nothing upstream constrains them: the header CRC-32 covers only the first 60 bytes (`decode_header`, lines 160-174); chunk-table entries carry no CRC of their own (the per-chunk `chunk_crc32` covers chunk *contents*, checked after the read); `validate_header_bounds` checks placement only (§2.4).

Attack arithmetic: choose `relative_offset = 2^64 − 936`, so `abs_off = 64 + relative_offset` wraps to `2^64 − 936`. Choose `compressed_bytes = 2000`. Then `abs_off + compressed_bytes` wraps to `1064`, which passes `≤ chunk_table_offset` for any table sitting past byte 1064. The constructor at lines 2356-2357 then computes `raw.begin() + (ptrdiff_t)(2^64 − 936)` = `begin − 936` and `raw.begin() + 1064`, copying **2000 bytes starting 936 bytes before the heap buffer** — an out-of-bounds heap read of up to `compressed_bytes` (≤ 4 GiB) bytes at a controllable negative displacement, whose contents are written into the merged output container (information disclosure), or crash the process on unmapped memory (DoS).

Reachability: any v6/v8-album input file to `zlaf_album_merge_fast` (public `ZLAF_API`, exported C ABI; the merge path also accepts v8 albums via `is_v8_single_magic` routing at lines 2301-2303) with a recomputed 60-byte header CRC (trivial — the algorithm is in this file) and a schema-valid manifest.

**Severity: confirmed memory-safety defect (OOB read → leak or crash), attacker-controlled input file.** Fix shape: use the subtraction form already present at lines 1341/1555/2333 (`abs_off > bound || e.compressed_bytes > bound - abs_off`).

### 2.6 Confirmed defect B — same wrap in the merge artwork check

`src/zlaf_album_container.cpp:2340-2345`:

```cpp
for (const auto &a : in_arts) {
    const uint64_t abs_off = hdr.artwork_offset + a.byte_offset;
    if (abs_off + a.byte_length <= hdr.manifest_offset) {
        art_remap[a.id] = art_dedup.add_or_reuse(
            raw.data() + abs_off, static_cast<size_t>(a.byte_length), a.mime, a.role);
    }
}
```

`a.byte_offset` / `a.byte_length` are u64 values from the manifest JSON. `validate_album_manifest` (`src/zlaf_json.cpp:634-642`) accepts them up to `UINT64_MAX` with no cross-check against file offsets (it has no file size). Same wrap: `byte_offset = 2^64 − K` makes `abs_off` wrap small, the sum passes, and `raw.data() + abs_off` (line 2344, u64→ptrdiff conversion on the Itanium/MSVC ABI) reads `byte_length` bytes from up to ~4 GiB *before* the buffer into the deduplicator, which then embeds them in the output. Contrast the correct form in `zlaf_album_extract_artwork_file` (lines 1435-1436) and the v7 reader (`zlaf_v7_container.cpp:2307`).

**Severity: same class as §2.5, manifest-driven instead of table-driven.** (Note the difference in consequence: when the check *fails* here the blob is silently skipped rather than erroring, so the wrapped-pass case is the dangerous one.)

---

## 3. Suspicions worth a human look (unverified parts stated)

### 3.1 `zlaf_album_edit_inplace` — artwork blob read with no section-bounds check
`src/zlaf_album_container.cpp:2841-2853`: for each manifest artwork record, `rec.bytes.resize(static_cast<size_t>(a.byte_length))` then `f.seekg(artwork_offset + a.byte_offset)` + read, with **no** check of `byte_offset`/`byte_length` against the artwork section (unlike `extract_artwork_file` at 1435-1436, which does check). A crafted manifest with `byte_length ≈ 2^40` causes a ~1 TB `resize` — `std::bad_alloc`/`length_error` with no visible try/catch in `zlaf_album_edit_inplace` (I read the whole function, lines 2809-2994) → `std::terminate` (DoS). A moderate value causes a short read that silently zero-fills the blob, which is then re-embedded. **Unverified:** whether some caller above the API clamps first (I did not trace every Studio caller), and I did not execute it.

### 3.2 `zlaf_album_unpack_fast` — same artwork pattern, plus no gcount check
Lines 2599-2601: `std::vector<uint8_t> ab(a.byte_length)` + seekg/read with no bounds check and no `gcount()` validation after the read. Same DoS/zero-fill consequences as §3.1. **Unverified:** same caveats.

### 3.3 `zlaf_album_export_wav` split path — manifest-controlled allocation
Line 2687: `std::vector<uint8_t> pcm(static_cast<size_t>(dur) * tfb)` where `dur = t.end_sample - t.start_sample` comes from the manifest (validator allows up to `UINT64_MAX`, `zlaf_json.cpp:671-677`). Huge `dur` → uncaught bad_alloc DoS; the u64 product wraps only for `dur ≥ 2^59`, and the reader loop would need real chunk data to write far, so a wrapped-small allocation followed by a heap overflow is *theoretically* conceivable but I could not construct it from code reading alone — the reader stops at actual chunk frames (`zlaf_album_reader_read` lines 3239, 3246, 3289). **Unverified:** whether `zlaf_album_reader_read` can be driven past `total_samples` by overlapping/corrupt track sample ranges in some manifest shape. Recorded as suspicion, not defect.

### 3.4 `encode_stored_png` internal guard is caller-dependent
Lines 141-142 have no internal overflow check; safety rests entirely on the single guarded caller (§2.1). Latent, not a present defect. **Unverified:** nothing — stated as a hardening note.

### 3.5 `validate_header_bounds` accepts `chunk_count == 0`
No `chunk_count > 0` requirement (lines 192-220). The paths I traced handle zero chunks benignly (empty table, `write_off = 0`, decoder lines 2323-2376 simply loop zero times), but I did not trace *every* consumer (e.g. Studio UI assumptions). **Unverified:** downstream tolerance of a zero-chunk album.

### 3.6 `decompress_7zart` JPEG path — `out.reserve(stored_len * 2)`
Line 440. `stored_len` originates from a u32 header field on all internal call sites, so `×2` cannot wrap a 64-bit `size_t`; on a 32-bit build the input buffer itself caps `stored_len` below the wrap point. Reservation only — a large reserve can throw `bad_alloc`, and the callers I read (probe line 2193 catch, decode line 2277 catch) do catch it. **Unverified:** the `zlaf_v7_container.cpp:2312` call path's exception posture beyond the lines I read.

---

## 4. Areas checked and found sound

- **`decode_v5` / v8 single-track decode** (`zlaf_decoder.cpp:1276-1484`): header bounds (`40 + tlen + alen + 24 ≤ len` in u64, line 1307), blob table bounds (1315-1318), meta fixed/variable split checked against `meta.size()` (1340-1344, 1377-1384), `sum_blens == frames` (1355), `od[i] ≤ blens[i/ch]` (1368), `tself ≤ total_samples` implied, warmup size check (1450). Sound.
- **v8 trailer logic** (`zlaf_decoder.cpp:2384-2441`): flag byte 31, `len ≥ 80`, magic at `len-40`, `decode_len = len - 40`, hex comparison. Sound; pre-change readers ignore byte 31 as claimed (the v5-layout parsers I read never touch offset 31).
- **`fast_unpack_rice_to_res`** (1627-1757): `qpos + L > total_res` per part, `min_q_bytes` precheck, rem/escape bounds per k-mode, LEB128 shift caps. Sound.
- **`fast_decode_v5_all`** (1759-1935): offsets derived from validated `blens`/`od`; `c0_pad` sized `max_blen + 2*crad + 4` with `crad ≤ 255` (u8) — fits. Sound.
- **`decode_v1`/`v2`/`v3_v4`** (794-1274): all size math via checked helpers; metadata offsets cross-checked against `meta.size()` before every slice. Sound.
- **Album decode path in `zlaf_decode_to_pcm_buffer`** (2288-2382): table bounds, per-chunk `rel_off`/`cbytes` subtraction-form check, CRC verify, `cpcm_len ≤ total_bytes_sz - write_off`. Sound.
- **`zlaf_probe_buffer` v5/v8 branch** (2087-2191): u64 length sums, DEF-05 sample-rate bound 1..768000, blob-0 peek bounds (2127-2129). Sound.
- **`zlaf_update_v5_metadata_buffer`** (2491-2600): `40 + tlen + alen + 24 ≤ in_len`, UINT32_MAX guards on tag/art sizes. Sound.
- **`xz_codec` shim** (`xz_codec.cpp` whole file): decode caps mapped to pandaco `dop.memlimit`/`dop.max_output`; grow-loop clamped to caller cap; encode side validates preset/lc/lp/pb and pow2-floors the dict. Sound (library internals of pandaco itself not audited — out of scope).
- **Album container writers** (`write_v6_container_file` 812-923, `rewrite_tail_or_gc_inplace` 925-999, `zlaf_album_pack_files` 1651-2254): offsets computed from actual writes; inputs are trusted local files. Sound.
- **`zlaf_album_verify_file`** (1459-1587) and **`zlaf_album_get_chunks_file`** (1265-1394): subtraction-form entry checks, gcount checks. Sound.
- **`zlaf_album_reader_read`** (3228-3303): ifstream seek+read with gcount and CRC checks; out-of-range `relative_offset` degrades to a short read → IO error, not OOB. Sound.
- **Encoder v8 assembly** (`zlaf_encoder.cpp:2173-2248`): UINT32_MAX guards on tag/art/blob sizes before `wr_u32_le` casts (2176-2181); trailer appended before self-verify decode (2264-2272). Sound. (`encode_pcm_core` and the quantizer/LPC helpers at lines 1-1100 operate on trusted in-memory PCM; read partially — see methods note.)
- **CLI decode/verify/convert** (`apps/cli/zlaf_cli.cpp`): thin wrappers over the audited library calls (`zlaf_album_export_wav` at 2872, `zlaf_decode_file_to_wav` at 2919, `zlaf_album_verify_file` at 498, `zlaf_convert_any_audio_to_v5_file` at 4248); the verify decode loop uses a fixed `65536*32` buffer with `cur_fb ≤ 32`. No new attack surface found at CLI level.
- **`validate_album_manifest`** (`zlaf_json.cpp:501-715`): thorough schema/range validation; its only weakness relevant here is that artwork `byte_offset`/`byte_length` are accepted up to `UINT64_MAX` with no file-context check (which feeds §2.6 — the file-context check belongs to the callers, and merge_fast's is the broken one).

---

## 5. Methods note — files actually read

All line numbers below are from this working tree (post-uncommitted-fixes state) and were read in this conversation.

| File | Extent read |
|---|---|
| `F:\Models\strata\brief-7zlaf-v8-analysis-test.md` | whole file (33 lines) |
| `src/zlaf_decoder.cpp` | **whole file**, lines 1-2641 |
| `src/zlaf_album_container.cpp` | **whole file**, lines 1-3424 (in chunks; every line covered) |
| `src/zlaf_encoder.cpp` | lines 1101-1718 and 2100-2384. **Not read:** lines 1-1100 (CRC, LPC/Cholesky, quantizer, Rice packing helpers) and 1719-2099 (stage orchestration/progress between PCM conversion and artwork packaging). These are encode-side helpers over trusted in-memory PCM; no decode-path claims rest on them. |
| `src/xz_codec.cpp` | whole file (244 lines) |
| `src/audio_ring.cpp` | lines 1-60 (the `checked_mul_size` copy and ring create) |
| `src/zlaf_json.cpp` | lines 501-717 (`validate_album_manifest` in full) |
| `src/zlaf_v7_container.cpp` | lines 2270-2339 (v7 reader artwork extraction — the `decompress_7zart_payload` call site) |
| `apps/cli/zlaf_cli.cpp` | lines 486-715 (`verify_v6_container`), 2826-2935 (`decode`), 4158-4263 (`verify`, `convert`); plus grep-level maps of the whole file |
| `include/zlaf/zlaf_album.h` | grep only: `ZLAF_V6_HEADER_SIZE 64`, `ZLAF_V6_CHUNK_ENTRY_SIZE 20` (lines 16-17) |

Grep-level (name/location) checks, not full reads: repository-wide search for the four suspect names; search for `relative_offset`/`byte_offset`/`abs_off` bounds-check patterns across `src/*.cpp`; search for addition-form checks (`abs_off + …`) across `src/*.cpp` — the only two hits are lines 2342 and 2352 of `zlaf_album_container.cpp`.

No code was changed, built, committed, pushed or published. No tests were run; every claim above rests on quoted source.

---

## Bottom line

The earlier report's four function names were real, but the substance splits: suspects 1-3 (the two "overflow" claims and the `checked_mul_size` claim) do not survive contact with the source — the guards are present and correct, and the planar/JPEG art paths and all v5-layout decoders are carefully bounds-checked. Suspect 4 survives, but not where the earlier report put it: `validate_header_bounds` itself is sound; the real, confirmed, exploitable defect is the **u64 addition-form bounds check in `zlaf_album_merge_fast`** (two instances: chunk table at lines 2351-2357, manifest artwork at lines 2341-2344), which a crafted v6/v8-album input file can turn into an out-of-bounds heap read of up to ~4 GiB at a chosen negative displacement. Four further suspicion-grade items (edit/unpack artwork resize DoS, export allocation, caller-dependent PNG guard, zero-chunk tolerance) are listed in §3 with their unverified parts stated.