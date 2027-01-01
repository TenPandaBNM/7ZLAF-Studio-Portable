# BZMR Stream Format — Specification

Version: 1.0 (format version byte = 1) · Date: 2026-12-31
Stream id: `BZMR` (#2 in `stream-names-table.md`) · Stream name: **BamboozmrStream** (#67)
Status: normative for libbamboozmr Phase 1. Written before the encoder, per the brief.

Reference implementation: `src/bamboo.c` (header/body, public API, both
decode paths — there is no separate `bzmr_stream.c`),
`src/bzmr_alloc.c` (budgeted allocator). Base codec: vendored LZMA SDK 26.07
(`vendor/lzma-sdk-26.07/`, public domain), PandaCo glue MIT.

---

## 1. Purpose and scope

BZMR is the native one-shot stream format of libbamboozmr. It replaces XZ for
**encoding** in 7ZLAF's `xz_codec` role: an optional delta pre-filter, LZMA2
compression, an optional CRC-64 integrity check, and — unlike XZ — a flat header
carrying the uncompressed size, the compressed body length, the dictionary size
and the LZMA2 parameters, so a decoder can validate and bound everything
**before** it allocates a single dictionary byte.

Non-goals for version 1:

- No random access / block index (Phase 2+ may add one via `hdr_len` growth).
- No multithreading in the reference encoder (deterministic single-thread).
- No XZ compatibility in the *encoder*: XZ is decode-only (legacy v5/v6 files).
- No BCJ filters of its own (XZ decode path still honours them for legacy files).

## 2. Stream layout

A BZMR stream is:

```
+---------------------------+
| Header          (35 bytes)|   fixed, big-endian, see §3
+---------------------------+
| Body            (pack_size bytes)
|   LZMA2 chunks + end marker (0x00)
+---------------------------+
| Trailer         (8 bytes) |   present only if flags bit1 (crc64) set
|   CRC-64 of original input|   big-endian
+---------------------------+
```

- `pack_size` counts **body bytes only** (no header, no trailer).
- Total stream length = `hdr_len + pack_size + (flags & 2 ? 8 : 0)`.
- All multi-byte integers are **big-endian** (network order), including the
  trailer CRC-64. The LZMA2 body is internally little-endian per the LZMA2
  spec (that is the SDK's doing, not ours).

## 3. Header (35 bytes, v1)

| Off | Size | Field         | Encoding / rules |
|----:|-----:|---------------|------------------|
|  0  |  4   | `magic`       | ASCII `BZMR` (0x42 5A 4D 52) |
|  4  |  1   | `version`     | = 1 |
|  5  |  1   | `flags`       | bit0 = delta, bit1 = crc64; bits 2–7 reserved, must be 0 (§6) |
|  6  |  2   | `hdr_len`     | total header length in bytes; v1 = 35 (§11 allows growth) |
|  8  |  8   | `unpack_size` | original (pre-compression) length in bytes |
| 16  |  8   | `pack_size`   | LZMA2 body length in bytes |
| 24  |  4   | `dict_size`   | LZMA2 dictionary size; power of two, 4096 .. 0xF0000000 (§7) |
| 28  |  1   | `lc`          | literal context bits, 0..8 |
| 29  |  1   | `lp`          | literal position bits, 0..4 |
| 30  |  1   | `pb`          | position bits, 0..4 |
| 31  |  2   | `fb`          | nice_len encoded as `fb - 5`, u16 BE, stored 0..268 ⇒ fb 5..273 |
| 33  |  1   | `delta_dist`  | `delta_dist - 1`, stored 0..255 ⇒ distance 1..256; valid only if flags bit0, must be 0 otherwise |
| 34  |  1   | `hdr_crc`     | CRC-8 of the header, see §4 |

Encoder rule: `lc + lp ≤ 4` (the LZMA constraint shared with liblzma).
Decoder acceptance: `lc ≤ 8`, `lp ≤ 4`, `pb ≤ 4`, `lc + lp ≤ 4` (§8, R4).

## 4. Header CRC-8

Parameters (ISO 3309 / CRC-8 family, "CRC-8/STD"-style but init 0):

| Property   | Value |
|------------|-------|
| Width      | 8 |
| Polynomial | 0x07 (x⁸ + x⁷ + x² + x + 1), normal/MSB-first |
| Init       | 0x00 |
| Reflect in | no |
| Reflect out| no |
| XorOut     | 0x00 |

Computation rule: CRC over bytes `[0, 34)` — every header byte **preceding**
the check field. The crc byte itself (offset 34, the last header byte) is not
covered; this follows the XZ block-header convention, where the check CRC
covers the bytes preceding it. The encoder computes `crc8(hdr, 34)` and stores
the result at offset 34; the decoder recomputes over the stored 34-byte prefix
and compares.

*Phase 1 note: the original draft specified a 34-byte header with `fb` as a
single byte at offset 31 (max stored 255 ⇒ fb 259, silently truncating fb 260
.. 273) and the crc at offset 33 over `[0, 33)`. The u16 `fb` field needs one
more byte, so the v1 header is 35 bytes with the crc at offset 34 over
`[0, 34)`. The header table, R5/R6 and the reference implementation were
updated together; the change is recorded in the handover report.*

Reference vector: CRC-8(`"123456789"`) with these parameters = **0xF4**.

Purpose: cheap tripwire against truncated/garbage headers and bit-rot of the
35-byte prefix. It is **not** a security MAC; body integrity comes from LZMA2
chunk structure plus the optional CRC-64 trailer.

## 5. Trailer CRC-64

Present iff `flags & 0x02`. Eight bytes, big-endian, after the body.

Algorithm: the SDK's `XzCrc64` — identical to the XZ format's CRC64 check and
to CRC-64/XZ from the catalogue:

| Property   | Value |
|------------|-------|
| Width      | 64 |
| Polynomial | reflected 0xC96C5795D7870F42 (normal 0x42F0E1EBA9000000) |
| Init       | 0xFFFFFFFFFFFFFFFF |
| Reflect in | yes |
| Reflect out| yes |
| XorOut     | 0xFFFFFFFFFFFFFFFF |

Implementation: `crc = CRC64_INIT_VAL; crc = Crc64Update(crc, input, len);
digest = CRC64_GET_DIGEST(crc);` stored big-endian. Computed over the
**original input bytes** (pre-delta, pre-compression), i.e. the same bytes the
encoder was handed.

Reference vector: CRC-64/XZ(`"123456789"`) = **0x9924A4C90C2BD51E**.

Empty input with crc64 flag: digest of zero bytes updated from CRC64_INIT_VAL
without any Update call ⇒ `CRC64_GET_DIGEST(CRC64_INIT_VAL)` = **0x0000000000000000**,
trailer = eight 0x00 bytes.

## 6. Flags

| Bit | Meaning |
|----:|---------|
| 0   | delta pre-filter active; `delta_dist` meaningful (1..256) |
| 1   | CRC-64 trailer present |
| 2–7 | reserved; a conforming **writer** sets them 0; a conforming **reader** rejects `flags & 0xFC` with FORMAT error (forward-compat rule §11) |

## 7. Dictionary size

`dict_size` must be a power of two in `[2¹², 0xF0000000]` (4 KiB .. 3.75 GiB —
the SDK's `kLzmaMaxHistorySize = 15 << 28`).

- **Encoder**: additionally capped at 1 GiB (2³⁰). The caller's knob is the
  `dict_size` field of `pandaco_encode_options` (there is no `max_dict`
  field): `0` = the preset's dict, explicit power of two 4 KiB..1 GiB, or
  `UINT64_MAX` = **auto** mode, which uses 7ZLAF's rule — smallest power of
  two ≥ input length, floor 4 KiB, ceiling 1 GiB.
- **Decoder**: any power of two in range that the memlimit can cover (§12).
  Non-power-of-two values are FORMAT errors (our format, our rule — liblzma's
  arbitrary dict sizes only matter on the XZ path, which does not consult this
  field).

## 8. Decoder acceptance rules (normative order)

A conforming decoder validates in this order and reports the first failure:

| # | Rule | Failure status |
|--:|------|----------------|
| R1 | input ≥ 35 bytes | FORMAT |
| R2 | `magic == "BZMR"` | FORMAT |
| R3 | `version == 1` (or a known newer version, §11) | FORMAT |
| R4 | `flags & 0xFC == 0`; delta flag ⇒ `1 ≤ delta_dist+1 ≤ 256`; crc flag ⇒ input long enough for trailer | FORMAT |
| R5 | `hdr_len == 35` (v1; ≥ 35 with §11 tolerance otherwise) | FORMAT |
| R6 | `hdr_crc` matches (§4) | FORMAT |
| R7 | `dict_size` power of two in [4096, 0xF0000000] | FORMAT |
| R8 | `lc ≤ 8`, `lp ≤ 4`, `pb ≤ 4`, `lc + lp ≤ 4`, `5 ≤ fb_stored+5 ≤ 273` | FORMAT |
| R9 | `unpack_size ≤ max_output` **and `unpack_size ≤ *dst_cap`** (output cap known up front — early reject against both the option cap and the caller's declared destination capacity; the XZ path's `min(*dst_cap, max_output)` equivalent) | OUTPUT_CAP |
| R10 | `dict_size ≤ memlimit` (early reject; the budgeted allocator is the final authority, §12) | MEM_LIMIT |
| R11 | input length ≥ 35 + pack_size (+8 if crc flag) — stream not truncated | FORMAT |
| R12 | body decodes as LZMA2, consuming exactly `pack_size` bytes, ending with the 0x00 end marker | FORMAT |
| R13 | decoded length == `unpack_size` | FORMAT |
| R14 | crc64 flag ⇒ trailer digest matches | CHECK_ERROR |

R9/R10 are the *early* bounds that make the flat header worthwhile: a crafted
`dict_size = 0xF0000000` header under a 64 MiB memlimit is rejected at R10
before any dictionary is allocated. R12/R13 then guarantee **no partial output
is ever reported as success**: any mismatch is FORMAT, and `dst` contents are
undefined on any non-OK status.

Note on R11 vs `pack_size`: `pack_size` is trusted for length accounting but
the LZMA2 decode itself re-validates chunk structure; a lying `pack_size` fails
R11 (too short) or R12/R13 (chunk mismatch).

## 9. Body: LZMA2 encoding rules

- The body is a standard LZMA2 stream (ISO/IEC 23001-16 range / the LZMA2
  spec as implemented by SDK 26.07 `Lzma2Enc`): control-byte chunks, optional
  reset-dic chunks, terminated by a single 0x00 end-marker chunk.
- Encoder parameters come from the header: `dict_size`, `lc`, `lp`, `pb`,
  `fb` map onto `CLzma2EncProps.lzmaProps` (`dictSize/lc/lp/pb/fb`); the LZMA2
  chunk props byte is produced by `LzmaEnc_WriteProperties` (first byte =
  `(pb*5 + lp)*9 + lc`, per the LZMA spec).
- `blockSize` = `LZMA2_ENC_PROPS_BLOCK_SIZE_SOLID` semantics via
  `Lzma2Enc_SetDataSize(unpack_size)` + solid mode: one-shot encode of a known
  buffer, no internal blocking decisions, deterministic output for identical
  (input, options).
- Single thread: `numTotalThreads = 1`, `numBlockThreads_* = 1`.
- Encode writes the LZMA2 body into a **scratch buffer** of
  `pandaco_encode_bound` size — the SDK's outBuf encode loop probes one
  subblock past the last chunk and needs 5 bytes of slack, so an exactly-sized
  caller buffer cannot double as the encode window. Then it checks
  `35 + body + (8 if crc) ≤ dst_cap` (OUTPUT_CAP on overflow, dst untouched),
  writes header + body + trailer into `dst`, and patches the header in place
  (`unpack_size`, `pack_size`, `fb`, `hdr_crc` last). Body length is
  deterministic for identical (input, options).

## 10. Delta pre-filter semantics

When flags bit0 is set, `delta_dist = delta_dist_stored + 1` (1..256):

- **Encoder**: after copying input into the working buffer (delta needs a
  private copy — input is not mutated for the caller), run
  `Delta_Init(state); Delta_Encode(state, delta_dist, buf, len);` then LZMA2 the
  buffer. In-place, rolling window of the last `delta_dist` bytes, initial state
  all zeros (SDK `Delta.c`).
- **Decoder**: LZMA2-decode into `dst`, then
  `Delta_Init(state); Delta_Decode(state, delta_dist, dst, len);` in place.
- Equivalence: identical to liblzma's XZ delta filter (filter id 3) and to
  7-Zip's delta filter — empirically confirmed by the 2026-12-30 shim runs
  (real liblzma-produced 7ZLAF blobs with delta round-tripped byte-identical
  through SDK `Delta.c`).
- The `delta_dist` byte is stored even when the flag is clear (must be 0) so
  R4 can catch flag/field inconsistency.

## 11. Versioning and extensibility

- `version` byte: 1. Unknown version ⇒ FORMAT error.
- `hdr_len` is the extension mechanism: a future version 2 may set `hdr_len`
  > 35 and append fields after offset 34; the CRC covers the full `hdr_len`
  with the crc byte zeroed, and readers tolerant of the growth skip
  `[35, hdr_len)`. V1 readers keep working on v2 streams **only** if they
  tolerate the growth — hence the strict `hdr_len == 35` rule for v1 readers
  and the tolerant rule for v2+ readers.
- `flags` reserved bits: writers must set 0; readers reject unknown bits (R4).
  A v2 that needs new features either spends reserved bits or grows the header.
- The format never needs a magic change: that is the point of having a version
  byte. (7ZLAF's v8 wire marker is a separate, outer concern.)

## 12. Memory and limits semantics

`memlimit` (decode and encode) bounds **library-tracked allocations**:

- decode: LZMA2 dictionary + decoder state + (XZ path) unpacker internals, all
  routed through the budgeted `ISzAlloc` (`bzmr_alloc`): live-bytes counter,
  peak counter, `limit_hit` flag. A refusal to allocate sets `limit_hit` and
  surfaces as MEM_LIMIT (never conflated with OS-level OOM or with FORMAT).
- encode: the delta working copy (input-sized, when delta on), the
  `pandaco_encode_bound`-sized scratch buffer the LZMA2 body is encoded into
  before being placed into the caller's buffer (§9), plus encoder allocations
  through the same budget. `Lzma2Enc_Create(alloc, allocBig)` and the scratch
  allocation all take the budgeted allocator.
- `max_output` (decode): bound on bytes written to `dst`; enforced up front by
  R9 and incrementally during decode (chunk loop stops at cap ⇒ OUTPUT_CAP if
  the stream is not finished).
- Defaults when options say 0: memlimit 256 MiB, max_output 1 GiB
  (matching 7ZLAF `xz_codec` constants; art profile 64 MiB / 64 MiB).

## 13. Cancel semantics

`cancel` is a `volatile int*`; the caller sets it nonzero to abort.
Cooperative, not atomic — checked at:

- **decode (BZMR)**: each output-chunk iteration of the decode loop
  (chunk = 64 KiB) and before dictionary allocation.
- **decode (XZ)**: each `XzUnpacker_Code` iteration and before unpacker init.
- **encode**: the `ICompressProgress` callback cadence of `Lzma2Enc`/`LzmaEnc`
  (periodic, roughly per subblock) — encode cancel latency is coarser than
  decode; documented as such.

Status on cancel: CANCELLED; `dst` undefined; stats still filled — but
`bytes_out` is **zeroed on every non-OK status** (no partial-output
reporting; the convention is non-OK ⇒ output not meaningful), while
`mem_peak`, `bytes_in`, `dict_size` and `format` are filled as usual.

## 14. Error/status mapping (library surface)

| pandaco status | BZMR causes | XZ-path causes |
|----------------|-------------|----------------|
| OK | all rules pass | stream(s) decode + check passes |
| ARG_ERROR | bad options (ranges, preset, delta, lc+lp) | bad options |
| FORMAT_ERROR | R1–R8, R11–R13 | bad signature/headers, unknown filters, truncated, `XzUnpacker` data/parse errors |
| MEM_LIMIT | R10, budget refusal | R10-equivalent (dict from block props), `SZ_ERROR_MEM` with `limit_hit` |
| OUTPUT_CAP | R9, cap reached mid-decode, encode body overflow | cap reached / `SetOutBuf` size exceeded |
| CHECK_ERROR | R14 | `XzUnpacker` CRC/check mismatch (`SZ_ERROR_CRC`) |
| CANCELLED | cancel flag | cancel flag |
| STATE_ERROR / INTERNAL | SDK invariant breaks (should be unreachable) | same |

## 15. XZ decode-only compatibility (appendix)

Legacy inputs (7ZLAF v5/v6) are XZ streams: signature `FD 37 7A 58 5A 00`.
Decoded via SDK `XzUnpacker` (Interface-2: direct output buffer, `SetOutBuf` +
`Code(dest=NULL)` loop) with the budgeted allocator fed to
`XzUnpacker_Construct`.

Supported (what SDK 26.07 XzDec.c gives us; verified against the source, the
method table at XzDec.c:104–178 and `XZ_IS_SUPPORTED_FILTER_ID` at :267):

| Filter id | Name | Support |
|----------:|------|---------|
| 3 | Delta | yes (SDK Delta.c) |
| 0x21 | LZMA2 | yes |
| 4 | BCJ x86 | yes (Bra.c) |
| 5 | PPC | yes (XzDec.c) |
| 6 | IA64 | yes |
| 7 | ARM | yes |
| 8 | ARMT | yes |
| 9 | SPARC | yes via Bra filter path (the *Subblock* variant id 1 needs SbDec and is not compiled — `USE_SUBBLOCK` off) |
| 0xA | ARM64 | yes |
| 0xB | RISCV | yes |
| 1 | Subblock | **no** (SbDec absent) ⇒ UNSUPPORTED → FORMAT |

Checks: CRC32 (1), CRC64 (4), SHA-256 (10) — all verified by XzDec.
Concatenated streams: decoded while input remains (`allow_concatenated`,
default on — mirrors 7ZLAF's LZMA_CONCATENATED); trailing garbage after the
last stream: detected via `XzUnpacker_GetExtraSize`, reported in stats,
not an error by default.

Finish policy (what `bamboo.c`'s `bzmr_xz_finish` decides when the unpacker
stops):

- **Output cap**: if no stream has finished yet and the output buffer is full
  at an unfinished stream, the cap — not corruption — is the binding
  constraint ⇒ OUTPUT_CAP. (A finished stream completing exactly at the cap
  is fine.)
- **extra == 0, stream finished** ⇒ OK, `bytes_in = src_pos`. With
  STRICT_SINGLE and `numStartedStreams > 1` (a valid second stream decoded)
  ⇒ FORMAT: the flag means *stop after the first stream, trailing bytes are
  an error*.
- **extra == 0, stream not finished**: `numStartedStreams > numFinishedStreams`
  ⇒ a follow-up stream started but its input ran out — truncation ⇒ FORMAT.
  Otherwise, if some stream had finished, the remaining bytes are a garbage
  tail whose stream header never validated (the SDK returns NO_ARCHIVE before
  `numStartedStreams++`) ⇒ tolerated by default (`bytes_in` stops at the last
  confirmed stream), FORMAT under STRICT_GARBAGE or STRICT_SINGLE. With no
  finished stream at all ⇒ truncated first stream ⇒ FORMAT.
- **extra > 0** (partially parsed follow-up header, or leftover padding):
  FORMAT under either strict flag; otherwise OK with
  `bytes_in = src_pos − extra`. A bad header at the very start (nothing
  decoded, `extra ≥ src_len`) is FORMAT even by default.

Destination handling: the unpacker is driven with a **per-call destination
pointer** (`dst + outDataWritten`), not `XzUnpacker_SetOutBuf`. The unpacker's
own outBuf mode bypasses the budgeted allocator for the LZMA2 dictionary
(`XzDecMix_Init` takes `outBuf + written` instead of the allocator vt), which
would re-open the crafted-huge-dictionary hole §12/§15 close; the per-call
pointer keeps every dictionary allocation inside `BzmrAlloc`.

Memlimit on this path is the hard requirement from the brief: a crafted block
header declaring a huge LZMA2 dictionary must be **rejected** (MEM_LIMIT via
the budget refusal when `Lzma2Dec` allocates the dict), never honoured.

## 16. Conformance vectors

**What `tests/vectors/` actually holds today** (corrected 2026-12-31; the
earlier draft of this section described a planned `vectors.json` + golden
`.bzmr` set that was never produced):

- `manifest.txt` — name, raw length, xz length and provenance of each
  fixture, regenerated by `tests/gen_vectors.py`.
- `v_*.{raw,xz}` pairs — **legacy XZ** fixtures written by liblzma (python
  `_lzma`, the same code 7ZLAF v5/v6 used): `v_plain`, `v_delta`, `v_bcj`,
  `v_hugedict`, `v_big` (3 MiB multi-slice), `v_empty`.

**BZMR golden vectors do not exist yet.** The BZMR-side conformance evidence
is: (a) `bzmr_tests` case t13, which crafts negative BZMR streams in-process
(bad magic/version/flags/hdr_len/hdr_crc/dict/lc/fb, lying sizes, truncated
body, corrupt CRC trailer) and checks the expected status per rule; and
(b) the fuzz harness, which seeds from self-encoded BZMR streams and mutates
them. A golden `.bzmr` vector set (with the `vectors.json`-style manifest
shown below as the intended schema) remains a future nicety, not a gate.

## 17. Worked example

The smallest non-trivial stream produced by the reference encoder, fully
decoded. Every number below is reproducible with `tmp/worked.py`.

**Input** — 1024 bytes: 512 little-endian int16 sine samples, 4 cycles,
amplitude 32000: `s[i] = int(32000 · sin(2π·4·i/512))`, packed `int16` LE.

**Command** — `pandaco -z -c --no-banner -6 worked_in.bin > worked.bzmr`
(preset 6 ⇒ dict 8 MiB, fb 64, bt4; CRC-64 trailer auto-enabled; delta off).

**Stream** — 293 bytes = 35 header + 250 body + 8 trailer:

```
00000000  42 5a 4d 52 01 02 00 23 00 00 00 00 00 00 04 00  |BZMR...#........|
00000010  00 00 00 00 00 00 00 fa 00 80 00 00 03 00 02 00  |................|
00000020  3b 00 fa e0 03 ff 00 f2 5d 00 00 60 86 8a 23 e4  |;.......]..`..#.|
00000030  d4 ce 17 0e dc 90 63 15 8b bc f2 b9 a8 f8 cf 81  |......c.........|
00000040  fb d3 b7 b4 37 34 11 fe 3f dc 03 af 98 d6 b7 ff  |....74..?.......|
00000050  1a 39 3c f6 e1 1e bb 87 4d f9 54 8b 6c 4e 50 c2  |.9<.....M.T.lNP.|
00000060  b8 fb dd f7 53 40 c4 b8 c6 c3 02 d9 14 ef 01 1a  |....S@..........|
00000070  60 cb b5 cc a4 27 0e 2e 68 bb 65 7d 0b d2 c0 64  |`....'..h.e}...d|
00000080  9f 65 d3 c7 d8 99 36 9d 30 dc 7b 76 57 47 1b cc  |.e....6.0.{vWG..|
00000090  0d d9 36 05 62 bd 10 e6 e1 18 4f 96 53 94 f2 29  |..6.b.....O.S..)|
000000a0  52 82 11 27 89 4b 02 60 f2 74 36 6f 2b 93 79 51  |R..'.K.`.t6o+.yQ|
000000b0  1b 36 d9 4b 50 e1 c7 25 3a 3b 3a 1b 8d 81 37 11  |.6.KP..%:;:...7.|
000000c0  c2 83 2e 9f d7 99 77 d0 2e 08 cb d4 2d 8d 75 1c  |......w.....-.u.|
000000d0  5a f2 d6 e3 3e 3c 32 e7 fb 65 d6 e5 de 39 bd 52  |Z...><2..e...9.R|
000000e0  88 e2 59 fc bc 5b 05 e3 2d 4a 04 0f 1c 55 9b 48  |..Y..[..-J...U.H|
000000f0  0a 26 e1 d0 ab 37 c3 50 11 37 40 c6 da cc 2b 95  |.&...7.P.7@...+.|
00000100  d1 4a cc 79 88 51 cb 5d 0a fa 03 b7 89 87 8b 09  |.J.y.Q.]........|
00000110  bc 2c cf d1 d9 00 e3 3b f4 8b a0 00 00 ab a7 54  |.,.....;.......T|
00000120  1e e3 f6 56 88                                   |...V.|
```

**Header decode** (bytes `00`–`22`):

| Off | Bytes | Field | Value | Note |
|----:|-------|-------|-------|------|
| 0 | `42 5a 4d 52` | magic | `BZMR` | |
| 4 | `01` | version | 1 | |
| 5 | `02` | flags | 0x02 | delta off, crc64 on (§6) |
| 6 | `00 23` | hdr_len | 35 | |
| 8 | `00 00 00 00 00 00 04 00` | unpack_size | 1024 | |
| 16 | `00 00 00 00 00 00 00 fa` | pack_size | 250 | body only |
| 24 | `00 80 00 00` | dict_size | 8388608 | 2²³, preset 6 |
| 28 | `03` | lc | 3 | |
| 29 | `00` | lp | 0 | |
| 30 | `02` | pb | 2 | |
| 31 | `00 3b` | fb | 59 ⇒ fb 64 | `fb − 5`, u16 BE |
| 33 | `00` | delta_dist | 0 | delta off ⇒ must be 0 (§8 R4) |
| 34 | `fa` | hdr_crc | 0xfa | CRC-8(`[0,34)`) = 0xfa ✓ (§4) |

**Body decode** (bytes `23`–`11a`, 250 bytes): one LZMA2 chunk + end marker.
The chunk header is 6 bytes — control, unpack_size−1 (2 B), pack_size−1 (2 B,
big-endian), then the props byte because control bit 6 is set:

| Bytes | Field | Value |
|-------|-------|-------|
| `e0` | control | bit 7 = 1 (compressed); bits 6–5 = mode 3 (first chunk: init state + props); `ctrl & 0x1F` = 0 |
| `03 ff` | unpack_size − 1 | 1023 ⇒ 1024 — the whole input fits one chunk |
| `00 f2` | pack_size − 1 | 242 ⇒ 243 compressed bytes |
| `5d` | props | 93 = `(pb·5 + lp)·9 + lc` ⇒ lc=3, lp=0, pb=2 — matches the header (§8 R8 cross-check) |
| next 243 | LZMA2 data | `00 00 60 86 …` |
| `00` | end marker | `LZMA2_CONTROL_EOF`; 6 + 243 + 1 = 250 = pack_size ✓ |

**Trailer** (bytes `11d`–`124`): `ab a7 54 1e e3 f6 56 88` =
CRC-64/XZ(original input) = `0xABA7541EE3F65688` ✓ (§5).

**Verification**: `pandaco -t worked.bzmr` → rc 0; `pandaco -d -c
worked.bzmr` → 1024 bytes, byte-identical to the input.

Note on prop bytes: the *chunk* props byte is the lc/lp/pb encoding above
(§9); the *XZ-container* LZMA2 filter props byte (only on the legacy XZ path,
§15) is a different field — a dictionary-size code, e.g. `0x16` for 8 MiB.
`Lzma2Enc_WriteProperties` returns the dictionary code; bamboo ignores it and
the chunk carries the lc/lp/pb byte written by `LzmaEnc_WriteProperties`.

## 18. CRC table initialization

Both SDK CRC engines are table-driven and read module-global tables that are
only populated by explicit generation calls:

- `CrcUpdate` (7zCrc, CRC32) — used by `XzUnpacker` for the stream header,
  block header, index and footer checks on the legacy XZ decode path;
- `Crc64Update` (XzCrc64) — used for the XZ block check field and the BZMR
  CRC-64 trailer.

The SDK library never calls `CrcGenerateTable()` / `Crc64GenerateTable()`
itself — in 7-Zip the host application does, once at startup. Without an
explicit call the tables are all zeros, every check fails, and the XZ path
reports `SZ_ERROR_NO_ARCHIVE` / `SZ_ERROR_CRC`.

Contract:

- **libbamboozmr owns the tables.** An internal `bzmr_crc_tables_once()`
  (src/bamboo.c) generates both behind a static `ready` flag; every encode
  and decode entry point calls it before its first CRC use.
- **The generators are idempotent** — they write identical values on every
  call — so concurrent first-time callers race benignly: the flag is a plain
  int, not an atomic, and the worst case is a redundant table write, never
  mixed contents.
- A host that links the SDK itself may call `CrcGenerateTable()` +
  `Crc64GenerateTable()` once at startup; the `once` helper then degenerates
  to a flag read. An embedder of libbamboozmr alone needs no table calls of
  its own.

---

*Normative text lives in this file; if code and spec disagree, the spec wins
and the code is a bug — unless the disagreement is recorded in the handover
report as a deliberate deviation.*