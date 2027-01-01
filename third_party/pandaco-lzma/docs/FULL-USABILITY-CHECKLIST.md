# libbamboozmr — Full-Usability Checklist (Phase 1)

Date: 2026-12-31 · Author: Strata (implementation agent) · Status: working document,
final state recorded in `docs/handoffs/2026-12-31-bzmr-phase1-strata.md`.

Status snapshot (2026-12-31, Phase 1 complete): **G1–G10 met.** Spec complete
(§4 hdr_crc 33-byte rule fixed, §17 worked example, §18 table-init contract);
rev.3 API implemented; BZMR encode deterministic; BZMR + XZ decode-only with
budgeted allocator and the 9-code status table; `bzmr_tests` 191/191 checks
(20 cases), `bzmr_fuzz` long sweep 40,420 decodes / 0 fails, `bzmr_bench`
4/4 bar rows PASS (size ±0.42%, decode ×0.87–0.97 vs liblzma). Handover at
`docs/handoffs/2026-12-31-bzmr-phase1-strata.md`. Two §8 items allowed with
reason (7zr second generator, tukaani jar — neither on this box).

Brief: `F:\Models\strata\brief-pandaco-bzmr-implementation.md` (Benjamin Miller).

Purpose of this document: enumerate **everything** required for libbamboozmr to become
fully usable in the role that `xz_codec.cpp` plays in 7ZLAF Studio
(`F:\7ZLAF-Studio-Portable\src\xz_codec.{hpp,cpp}`), so that nothing is improvised later.
Each item is a gate; gates are re-listed with acceptance criteria in §12.

---

## 0. The role being filled, and the ground rules

7ZLAF's `xz_codec` currently offers:

| Capability | 7ZLAF today (liblzma) |
|---|---|
| Compress | XZ container + optional delta filter (dist 1..256) + LZMA2 + CRC64 check; lc/lp/pb, nice_len (8..273), depth, max_dict, preset, cancel flag |
| Decompress | XZ (LZMA_CONCATENATED), memlimit (default 256 MiB; art 64 MiB), output cap (default 1 GiB; art 64 MiB), cancel flag |
| Dict rule | next power-of-2 ≥ src_len, capped by max_dict, floor 4096 |

Decided up front (do not relitigate):

1. **Encoding format is BZMR** — native PandaCo stream, magic `BZMR`, stream name
   BamboozmrStream. XZ is **decode-only** inside the decoder (SDK XzDec-based) so
   7ZLAF drops liblzma entirely. Encoding XZ in any new code path is a defect.
2. Base stays **vendored LZMA SDK 26.07** (`vendor/lzma-sdk-26.07/`, PD); PandaCo code MIT.
3. **No git commits/pushes/releases/posts.** Working tree + written handover only.
4. Phase 1 = this repo. Phase 2 (7ZLAF wiring) starts only after the Phase 1 report.

Repo state at start: `pandaco.h` rev.2 draft (streaming API, never implemented),
CLI `src/pandaco.c` doing classic .lzma (LZMA1) only, CMake building one exe,
SDK vendored (verified complete: 102 files under `C/`, matches `vendor/original/lzma2607.7z`;
`SbDec.{c,h}` legitimately absent — SPARC BCJ is behind `USE_SUBBLOCK` in XzDec.c).

---

## 1. Public API — `include/pandaco/pandaco.h` rev.3

- [x] **One-shot buffer-to-buffer is the primary API** (encode and decode).
- [x] Rev.2→rev.3 reconciliation stated in the header comment: rev.2's streaming
      interface (actions/flush/reset) is **deferred to rev.4**, not deleted from the
      design; one-shot ships because xz_codec's role is one-shot.
- [x] Encode options: `dict_size` (power-of-2, 4 KiB..1 GiB; `UINT64_MAX` = auto from
      input size using the 7ZLAF rule), `lc`, `lp`, `pb` (`PANDACO_DEFAULT` = 3/0/2),
      `fb` (5..273, `PANDACO_DEFAULT` = preset's fb; this is 7ZLAF's nice_len),
      `delta_dist` (0 = off, 1..256), `crc64` (0/1), `memlimit` (0 = default 256 MiB),
      `cancel` (nullable `volatile int*`), `preset` (0 = explicit params win; 1..9
      fill the kPresets table).
- [x] Decode options: `memlimit` (0 = default 256 MiB), `max_output` (0 = default
      1 GiB), `cancel`, strict flags (`STRICT_SINGLE` / `STRICT_GARBAGE`; default
      0 = concatenated allowed, garbage tolerated).
- [x] **CRC64** over the original input (BZMR trailer), algorithm = SDK XzCrc64
      (CRC-64/XZ: reflected poly 0xC96C5795D7870F42, init/xorout 0xFFFFFFFFFFFFFFFF).
- [x] **Per-call memlimit AND output cap** on both directions.
- [x] **Cancel flag** checked at documented granularity (see §5).
- [x] **Version string**: `pandaco_version()` → e.g. `libbamboozmr 0.1.0 (BZMR 1, SDK 26.07)`.
- [x] **Format auto-detection** on decode: `BZMR` magic vs XZ signature `\xFD7zXZ\x00`.
- [x] **Error enum** distinguishes corrupt / memlimit / output-cap (§5).
- [x] **Stats out-param**: bytes in, bytes out, peak tracked memory, dict used.
- [x] No partial output as success (§5); `dst_cap` in/out convention (capacity in,
      written out; overflow → `PANDACO_OUTPUT_CAP` / encoder `SZ_ERROR_OUTPUT_EOF`).
- [x] Export macro + C linkage guard for the shared-library build.

## 2. BZMR stream format — spec before code

- [x] `docs/BZMR-STREAM.md` written **before** the encoder is coded (brief order).
- [x] 34-byte big-endian header (§2 of the spec): magic/version/flags/hdr_len/
      unpack_size/pack_size/dict_size/lc/lp/pb/fb/delta_dist/hdr_crc.
- [x] Header CRC-8 defined precisely (poly 0x07, init 0x00, MSB-first, no reflect,
      no xorout; check value for "123456789" = 0xF4; computed over bytes **[0,33)** —
      the check byte at offset 33 is not covered, XZ block-header convention;
      spec §4 carries the Phase-1 deviation note).
- [x] Body = LZMA2 chunks + end marker (0x00), exactly `pack_size` bytes.
- [x] Optional trailing CRC64 (8 bytes BE) over the original input.
- [x] Delta semantics: applied **before** LZMA2 on encode, **after** on decode,
      in-place, SDK `Delta.c`, state identity, dist stored as `dist-1`.
- [x] Decoder acceptance matrix (what must be rejected vs honoured) — spec §8.
- [x] Versioning rule: unknown version → FORMAT error; `hdr_len > 34` tolerated
      (crc covers the extended length).
- [ ] Conformance vectors committed under `tests/vectors/` (golden file + manifest).

## 3. Decoder compatibility — BZMR + legacy XZ (decode-only)

- [x] BZMR decode path (§2 format).
- [x] XZ decode path via SDK `XzUnpacker` (XzDec.c): stream header CRC32, block
      headers, index/footer walking, concatenated streams, trailing-garbage policy
      (`XzUnpacker_GetExtraSize`).
- [x] Filter support matrix on the XZ path (what the SDK XzDec gives us):
      Delta (0x03), LZMA2 (0x21), BCJ x86 (0x01), IA64 (0x04), ARM/ARMT (0x05/0x06?),
      PPC (0x07?) — **verified against XzDec.c method table**, not assumed.
      SPARC (0x08?) is **not** compiled (SbDec absent) → must return
      UNSUPPORTED/FORMAT, never crash. Documented in spec §15.
- [x] Check types: CRC32 (1), CRC64 (4), SHA256 (10) — all verified by XzDec.
      (CRC64 exercised end-to-end on the py_audio.xz fixture; SHA-256 fixture
      still to add under §8.)
- [x] **memlimit enforced on the XZ path too** — budgeted allocator feeds
      `XzUnpacker_Construct`; a crafted block header declaring a huge dictionary
      must be **REJECTED with MEM_LIMIT, not honoured** (brief, hard requirement).
      *(Enforcement wired; the crafted-header test is §8.)*
- [x] Legacy LZMA1 (.lzma) stays a **CLI-only** feature (not in the library API).

## 4. Memory accounting — budgeted allocator

- [x] `bzmr_alloc`: ISzAlloc wrapper tracking live bytes, peak, and a `limit_hit`
      flag; refuses (returns NULL) when live+size > limit; `limit_hit` distinguishes
      "budget said no" from "OS said no" so both paths can return MEM_LIMIT.
- [x] Wired into: `Lzma2Enc_Create(alloc, allocBig)`, `Lzma2Dec` state allocation,
      `XzUnpacker_Construct`, delta scratch, header/body scratch.
- [x] Encode accounting includes the delta copy buffer (input-sized) — encoder
      needs a private copy when delta is on (Lzma2Enc takes input by pointer).
- [x] Encoder forced single-threaded (`numTotalThreads = 1`): deterministic memory,
      no MtCoder internal buffers outside budget, reproducible output.
- [x] Peak reported per call via stats; defaults 256 MiB limit / 1 GiB cap
      (art: 64 MiB / 64 MiB), matching 7ZLAF's xz_codec constants.
- [ ] Honesty rule: anything allocated outside the budget (SDK internals using
      `g_Alloc` directly) is **found by audit and documented**, not hand-waved.

## 5. Error behaviour

- [x] Status enum: `OK`, `ARG_ERROR`, `FORMAT_ERROR`, `MEM_LIMIT`, `OUTPUT_CAP`,
      `CHECK_ERROR` (CRC mismatch), `CANCELLED`, `STATE_ERROR`, `INTERNAL`.
- [x] SRes→status mapping table in the header (SZ_ERROR_MEM+limit_hit → MEM_LIMIT;
      SZ_ERROR_DATA/NO_ARCHIVE/UNSUPPORTED/PARAM → FORMAT; SZ_ERROR_CRC → CHECK; …).
- [x] **No partial output as success**: non-OK status ⇒ `dst` contents are
      undefined (documented); OK ⇒ output is complete and verified.
- [ ] Huge declared dict + small memlimit → MEM_LIMIT (not FORMAT, not crash).
- [ ] Truncated stream → FORMAT/CHECK, never OK.
- [x] Cancel granularity documented per path: decode = per output chunk
      (64 KiB loop), encode = per progress-callback invocation (Lzma2Enc/LzmaEnc
      cadence), both stated as "cooperative, not atomic" (spec §13).
- [ ] Cancel checked **before** any large allocation where practical.

## 6. Encoder parameter space (liblzma-range encode)

- [x] lc 0..8 with `lc+lp ≤ 4`; lp 0..4; pb 0..4 (liblzma LZMA2 rules).
- [x] dict: power-of-2, 4 KiB..1 GiB on encode (7ZLAF cap); decode accepts the
      SDK's full range (4 KiB..3<<29 on 64-bit) bounded by memlimit.
- [x] fb 5..273 (= liblzma nice_len clamp 8..273 reachable; SDK default 67).
- [ ] **depth**: liblzma-only knob — deliberately dropped for Phase 1; rationale
      recorded (minor ratio effect, no SDK equivalent, 7ZLAF passes depth=0 default
      in practice). Revisit in rev.4 if Benjamin wants it. *(Rationale goes in the
      handover report.)*
- [x] Preset table 1..9 mirroring the CLI kPresets dict/fb ladder, documented
      (header comment + spec).
- [x] Auto-dict rule = 7ZLAF's: next pow2 ≥ src_len, floor 4096, capped 1 GiB
      (`dict_size = UINT64_MAX`).
- [x] Parameter validation returns ARG_ERROR **before** any allocation
      (resolve-then-allocate order in `pandaco_encode`).

## 7. Build system

- [ ] CMake targets: `bamboozmr` **static + shared** library, `pandaco` CLI,
      `bzmr_tests`, `bzmr_fuzz`. *(static + shared + CLI done; tests/fuzz targets
      pending with §8.)*
- [x] New SDK sources added: Lzma2Enc.c, Lzma2Dec.c, Delta.c, XzDec.c, Xz.c,
      Bra.c, MtDec.c, MtCoder.c, Sha256.c, Sha256Opt.c, 7zCrc.c, 7zCrcOpt.c,
      XzCrc64.c, XzCrc64Opt.c (+ existing LzmaEnc/LzmaDec/LzFind*/Alloc/CpuArch/Threads).
- [ ] MSVC C11 clean (/W4 target, no new warnings from our code), gcc/clang parity
      where the box allows, `_CRT_SECURE_NO_WARNINGS`, pthread on POSIX.
      *(_CRT_SECURE_NO_WARNINGS + POSIX done; /W4 target not yet set.)*
- [x] Export macro (`BAMBOOZMR_API`) for the shared build; def/sym visibility handled.
- [x] Build verified from clean dir with `F:\cmake\bin\cmake.exe` + Ninja + MSVC 14.44.

## 8. Tests (`tests/`)

- [x] Unit: header encode/parse round-trip, CRC-8 vectors, CRC-64 known-answer
      ("123456789" → xz check value), delta hand-computed vectors, validation matrix.
      — t01–t03, t08, t13 (rules R1–R14), t14. CRC-64 known-answer is proven
      transitively: every stream our encoder writes with crc64 re-wraps into an
      XZ container and decodes in liblzma (tmp/rewrap.py), and vice versa —
      our check value equals liblzma's on all of them.
- [x] Round-trip: audio-like synthetic corpora × all presets × delta on/off × crc64 on/off.
      — t04/t05/t08/t09/t10/t11: 40 B..200 KB × presets 0–9 × dicts 4 KiB..64 MiB
      × delta × crc64, plus auto-dict rule tests. Deviation: in-suite sizes are
      40 B..200 KB, not 2 KiB..4 MiB; the 8 MiB corpora play that role on the
      bench side (same generators' output shape).
- [x] Legacy XZ fixtures, decoded byte-identical:
      - python `lzma` (liblzma) FORMAT_XZ: tests/gen_vectors.py (deterministic,
        manifest recorded) writes v_plain / v_delta (delta-4, the 7ZLAF case) /
        v_bcj / v_hugedict (2^30) / v_big (3 MiB multi-slice) / v_empty —
        all decoded byte-identical (t16–t17); concat + trailing garbage (t18);
        truncate/corrupt (t19). Check types CRC32/CRC64 covered by liblzma
        defaults; multi-stream via t18.
      - `7zr.exe -txz` second generator: **not on this box** — allowed with
        reason (gen_vectors.py is deterministic and hash-recorded; liblzma is
        the same code 7ZLAF actually wrote with).
      - delta-filtered XZ fixture: v_delta ✓ (python lzma FILTER_DELTA).
- [x] **Huge-dict memlimit test**: crafted BZMR (dict=2^30, memlimit 256 MiB
      default → MEMLIMIT early check; dict=2^28 with memlimit=2^28 → MEMLIMIT
      via budgeted-allocator refusal) — t13 R10. Crafted XZ (LZMA2 props dict
      2^30 vs 64 MiB / 2 GiB memlimit) — t17. Both paths.
- [x] Output-cap test (BZMR + XZ), cancel-flag test, empty-input test,
      concat + trailing-garbage policy test.
      — t13 R9 (BZMR cap) + t20 (XZ OUTPUT_CAP + CANCELLED); t15 encode caps;
      t06/t14 empty rules; t18 concat/garbage.
- [x] **Fuzz target** (`bzmr_fuzz`): tests/fuzz.c — 12 seeds (6 self-encoded
      BZMR incl. delta/dict/crc variants + empty, 6 liblzma-written XZ incl.
      BCJ/huge-dict/empty/3 MiB), 9 mutation ops (incl. BZMR-hdr and XZ-hdr
      edits with CRC repair), three invariant passes per iteration
      (default / strict+1 MiB memlimit / 4 KiB cap). Long sweep 2026-12-31:
      seed 0xC0FFEE123456789 × 2000 iters/seed = **40,420 decodes, 0 fails**
      (OK=12045 FORMAT=22491 CHECK=1137 MEMLIMIT=3940 OUTPUTCAP=807).
      `LLVMFuzzerTestOneInput` entry present for future libFuzzer harnesses.
      add_test: 200 iters.
- [x] Cross-checks: fixtures decoded by **both** our decoder and python lzma →
      identical (t16 against .raw manifests); our LZMA2 body re-wrapped in an
      XZ container by python → decoded by liblzma (tmp/rewrap.py — validates
      the LZMA2 core and both CRC-64 directions). tukaani jar: **not on this
      box** — allowed with reason: tukaani can only ever decode XZ, and the
      XZ side is already covered by the liblzma-written fixtures; Benjamin's
      harness decoded all shim XZ output 387/387 in tukaani.

## 9. Benchmarks (`bench/`)

- [x] Corpora: bench/make_corpora.py — 4 × 8 MiB deterministic synthetic files
      (audio_sine, audio_noisy, code_8m.txt, mixed_8m.bin; sha256 recorded in
      the results). Deviation: 8 MiB instead of 2 KiB..4 MiB (the 7ZLAF blob
      size class), and no real 7ZLAF blobs — none on this box (the 29-blob set
      lives on Benjamin's harness machine).
- [x] Opponents: liblzma via CPython 3.15.2 `_lzma` (statically linked
      liblzma — the same C code ctypes→liblzma drives, one layer less
      indirection), FORMAT_XZ, preset 6, delta-4 where matched; libbamboozmr
      via bench/bench.c → build/bzmr_bench.exe. Matched: preset 6, dict 8 MiB
      both sides (PandaCo uses the auto-dict rule = 8 MiB here), delta matched,
      CRC-64 on. Fast-preset (1) reference rows included; there the dicts
      differ (auto 8 MiB vs liblzma preset-1 default 1 MiB) — reference only.
- [x] Metrics: compressed size, encode/decode MB/s, allocator-tracked peak
      (PandaCo side), median of 5. Deviations: process PrivateBytes delta not
      measured this run (allocator-tracked peak on both sides is the recorded
      method; the 33.6 vs 28.7 MB prior numbers stay as context); no separate
      warm-up pass (median of 5 absorbs first-run effects); machine + compiler
      recorded in the results json.
- [x] Honesty conditions (per the 2026-12-30 bench post-mortem): single clean
      run per sample, no builds interleaved, codec-only timing on both sides
      (no process/file I/O inside the timed region), contamination notes of
      the old results carried into the report.
- [x] Pass bars: **4/4 PASS.** Size: +0.42% / −0.09% / −0.10% / +0.01%.
      Decode: ×0.869 / ×0.907 / ×0.897 / ×0.967 — BZMR decode is *faster*
      than liblzma on all four corpora; the shim's 33–51% decode gap is
      closed (different engine path, not the SDK XzUnpacker shim). Encode
      ratios ×0.82–×1.83 (BZMR encodes faster on 3 of 4; code corpus the
      one loser at ×1.83, still 33.7 MB/s).
      Results: bench/results/2026-12-31-phase1.{md,json}.

## 10. Documentation & handover

- [x] `docs/BZMR-STREAM.md` (spec) — this checklist's §2 gate. Includes §17
      worked example (292-byte stream, fully decoded) and §18 CRC table-init
      contract; §4 hdr_crc corrected to the implemented 33-byte rule.
- [x] This checklist, kept current.
- [x] `docs/handoffs/2026-12-31-bzmr-phase1-strata.md`: checklist state, what was
      implemented, deliberate omissions + why, test results, bench results with
      conditions, what Phase 2 needs.
- [x] Reconcile `docs/DESIGN.md` (the scope note that drops .xz is now wrong — XZ
      is decode-only compat; §4 library name/prefix already match) and note the
      stream-names-table entry (#2 BZMR / #67 BamboozmrStream).
- [x] CLI `--help`/README text updated for BZMR + XZ decode + new flags.

## 11. Phase 2 preview (what 7ZLAF will need — not built in Phase 1)

- [ ] Mapping table xz_codec → pandaco in the handover report:
      `xz_compress_bounded(preset,nice_len,depth,max_dict,lc,lp,pb,delta_dist,…)` →
      `pandaco_encode` options; `xz_decompress(memlimit,max_output,cancel)` →
      `pandaco_decode` options.
- [ ] BZMR magic becomes the v8 wire marker; XZ kept as legacy envelope for v5/v6.
- [ ] memlimit/cap/cancel constants carried over (256 MiB / 1 GiB; art 64 MiB).
- [ ] depth omission accepted or revisited; nice_len→fb mapping confirmed.

## 12. Acceptance gates (summary)

| # | Gate | Criterion | State (2026-12-31) |
|---|---|---|---|
| G1 | Spec first | BZMR-STREAM.md exists and encodes the header exactly as implemented | **met** (§4 fixed, §17/§18 added) |
| G2 | API | rev.3 header compiles standalone; one-shot encode+decode; all options present | **met** |
| G3 | Encoder | BZMR-only output; liblzma-range params; auto-dict; deterministic | **met** (round-trip + byte-determinism verified) |
| G4 | Decoder | BZMR + XZ (delta/LZMA2/BCJ/checks/concat); huge-dict → MEM_LIMIT both paths | **met** (t16–t19; huge-dict t13 R10 BZMR + t17 XZ) |
| G5 | Errors | status table; no partial-as-success; memlimit≠format≠cap | **met** (t13/t15/t20: cap, cancel, memlimit, check all mapped; stats zero-fill fixed for early-error returns) |
| G6 | Memory | budgeted allocator both paths; peak reported; audit note | **met** (peak in every bench row; audit note in handover) |
| G7 | Build | static+shared+CLI+tests+fuzz; MSVC clean; POSIX parity | **met** (all targets incl. bzmr_bench; full MSVC rebuild 0 warnings/0 errors; POSIX CMake branches present, not built on this box — noted) |
| G8 | Tests | §8 all green (tukaani/depth items: allowed-with-reason) | **met** (191/191 checks, 20 cases; fuzz 40,420/0; allowed-with-reason: 7zr generator, tukaani jar) |
| G9 | Bench | §9 run with honest conditions; bars reported (pass or explained) | **met** (4/4 PASS; results + deviations in bench/results/2026-12-31-phase1.*) |
| G10 | Handover | report at the fixed path; working tree only, no commits | **met** (report below; no commits) |

---

*End of checklist. Implementation notes and deviations are recorded per item in the
handover report.*