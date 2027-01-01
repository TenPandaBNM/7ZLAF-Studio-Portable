# Handover — libbamboozmr Phase 1 (BZMR + XZ decode-only)

Date: 2026-12-31 · Author: Strata (implementation agent) · Brief:
`F:\Models\strata\brief-pandaco-bzmr-implementation.md` (Benjamin Miller) ·
Working tree only — **no commits, no pushes** (ground rule 3).

Phase 1 goal: make libbamboozmr fully usable as the `xz_codec` replacement
in 7ZLAF Studio — native **BZMR** stream (magic `BZMR`, stream #2; display
name BamboozmrStream #67) replacing XZ for encoding, **XZ decode-only**
compat so legacy v5/v6 files stay readable with liblzma removed entirely.

---

## 1. Result in one paragraph

Phase 1 is complete: gates **G1–G10 all met**
(docs/FULL-USABILITY-CHECKLIST.md §12). The rev.3 API
(`pandaco_encode`/`pandaco_decode`, one-shot, struct_size forward-compat,
budgeted allocator, 9-code status table) is implemented over the vendored
LZMA SDK 26.07; the BZMR container is specified in docs/BZMR-STREAM.md and
matches the implementation byte-for-byte; the test suite passes **191/191
checks (20 cases)**; the fuzz harness ran **40,420 decodes, 0 fails**; and
the benchmark beats the pass bars on every corpus — output within
**±0.42%** of liblzma and decode **×0.87–0.97** (BZMR decode is *faster*
than liblzma, closing the shim's 33–51% gap). Phase 2 (7ZLAF wiring) can
start; §7 below is the mapping and the gotchas.

## 2. What was implemented

| Piece | Where | Notes |
|---|---|---|
| Public API rev.3 | `include/pandaco/pandaco.h` | `pandaco_encode`, `pandaco_decode`, `pandaco_detect_format`, `pandaco_encode_bound`, `pandaco_default_options`; `pandaco_stats` on every call (zero-filled at entry — see §6); 9 status codes, 3 format codes |
| BZMR encoder | `src/bamboo.c` | header 35 B (magic/ver/flags/hdr_len/u64 unpack+pack size/dict/lc/lp/pb/fb−5/delta_dist/hdr_crc8@34), LZMA2 body, optional CRC-64 trailer (+8 B); auto-dict rule (next pow2 ≥ src_len, cap 1 GiB — the 7ZLAF rule); presets 0–9 (`kBzmrPresets`, dict 64 KiB–64 MiB, hc4/bt4, fb 8–273) |
| BZMR decoder | `src/bamboo.c` | rules R1–R14 (magic, version, reserved bits, hdr_len, hdr_crc, dict pow2/range, lc/lp/pb/fb ranges, delta-flag consistency, output cap from unpack_size, declared-dict vs memlimit, truncation, CRC trailer); length-exact per header (trailing garbage after a stream is OK) |
| XZ decode-only | `src/bamboo.c` (bzmr_decode_xz) | SDK XzUnpacker; LZMA2 + delta + BCJ + CRC32/CRC64/SHA256 checks; concatenated blocks; multi-stream; **nothing writes XZ** — XzEnc is not linked into the codec path |
| Budgeted allocator | `src/bzmr_alloc.c` | 16-B header tracks live bytes; refuse when `size > limit − live`; peak/live accounting in stats; default memlimit 256 MiB (`PANDACO_DEF_MEMLIMIT`) |
| Errors | `src/bamboo.c` | OK=0 ARG=−1 FORMAT=−2 MEMLIMIT=−3 OUTPUTCAP=−4 CHECK=−5 CANCELLED=−6 STATE=−7 INTERNAL=−8; memlimit ≠ format ≠ cap are distinct codes; no partial-as-success |
| CLI | `src/pandaco.c` | `-z/-d/-t`, `-0..-9`, `--format=bzmr\|lzma\|xz(decode-only)`, `--dict-size`, `--delta=N`, `--no-crc`, `--mem-limit`, `--max-output`, `--lc/--lp/--pb/--fb`, `--strict`, `--json` (elapsed_ns), `--no-banner` |
| Build | `CMakeLists.txt` | `bamboozmr` (static+shared), `pandaco` CLI, `bzmr_tests`, `bzmr_fuzz`, `bzmr_bench`; MSVC `_CRT_SECURE_NO_WARNINGS`; POSIX `_POSIX_C_SOURCE=200809L` + pthread branches (CMake-side; not built on this box) |
| Stream spec | `docs/BZMR-STREAM.md` | §4 hdr_crc = CRC-8 over bytes 0..32; §17 worked 292-byte stream; §18 CRC table-init contract |
| Checklist | `docs/FULL-USABILITY-CHECKLIST.md` | §0–§12, final state recorded per item |
| DESIGN reconciliation | `docs/DESIGN.md` | scope note amended (XZ decode-only), §3 annotated, "Phase 1 reconciliation" section appended |

## 3. Evidence

### Tests (`build\bzmr_tests.exe`) — 191/191 checks, 20 cases

t01 version · t02 detect (BZMR/XZ/none) · t03 CRC-8 vectors · t04 round-trip
small · t05 round-trip 200 KB + CRC-64 trailer · t06 empty · t07
byte-determinism · t08 delta hand-computed · t09 lc/lp/pb/fb matrix · t10
dicts × presets (incl. dict > 1 GiB → ARG) · t11 auto-dict rule · t12
struct_size forward-compat · t13 BZMR rules R1–R14 (crafted streams, incl.
R9 output cap, R10 huge-dict memlimit both refusal paths, R11 truncation,
R14 CRC/body corruption) · t14 empty end-marker rule · t15 encode caps ·
t16 XZ fixtures (v_plain/v_delta/v_bcj/v_big/v_empty, byte-identical vs
.raw manifests) · t17 XZ huge dict 2^30 vs memlimit · t18 XZ concat +
trailing garbage · t19 XZ truncate/corrupt · t20 XZ output cap + cancel.

### Fuzz (`build\bzmr_fuzz.exe`)

12 seeds (6 self-encoded BZMR incl. delta/dict/crc variants + empty; 6
liblzma-written XZ incl. BCJ/huge-dict/empty/3 MiB multi-slice), 9 mutation
ops (flip/window/truncate/append/insert/splice/BZMR-hdr-edit with CRC-8
repair/XZ-hdr-edit with CRC-32 repair), three invariant passes per
iteration (default; strict flags + 1 MiB memlimit every 8th; 4 KiB cap
every 32nd). Long sweep 2026-12-31: seed `0xC0FFEE123456789` × 2000
iters/seed → **40,420 decodes, 0 fails** (OK=12045 FORMAT=22491
CHECK=1137 MEMLIMIT=3940 OUTPUTCAP=807). Invariants: status ∈ 9 codes;
OK ⇒ bytes_in ≤ src_len, bytes_out ≤ cap, format ∈ {BZMR, XZ};
mem_peak ≤ effective memlimit. `LLVMFuzzerTestOneInput` entry present for
future libFuzzer harnesses.

### Bench (`bench\results\2026-12-31-phase1.{md,json}`)

Conditions: this Windows box; liblzma side = CPython 3.15.2 `_lzma`
(statically linked liblzma, FORMAT_XZ, preset 6, delta-4 where matched);
PandaCo side = `bzmr_bench.exe` linking bamboozmr.lib (QPC, codec-only —
no process/file I/O inside the timed region); median of 5; corpora 4 ×
8 MiB deterministic synthetic (sha256 in the results); MSVC release build,
0 warnings. Deviations recorded: no PrivateBytes delta (allocator-tracked
peak both sides), no separate warm-up pass, no real 7ZLAF blobs on the box.

| corpus | delta | size vs xz | dec ratio | enc ratio |
|---|---|---|---|---|
| audio_sine_8m.bin | 4 | **+0.42%** | **×0.869** | ×0.84 |
| audio_noisy_8m.bin | 4 | **−0.09%** | **×0.907** | ×0.82 |
| code_8m.txt | 0 | **−0.10%** | **×0.897** | ×1.83 |
| mixed_8m.bin | 0 | **+0.01%** | **×0.967** | ×0.96 |

Bars (±1% size, decode ≤ ×1.25): **4/4 PASS.** Decode MB/s: bzmr 44.7 /
44.8 / 475.8 / 63.5 vs xz 38.9 / 40.6 / 426.8 / 61.4. Encoder peaks:
97.6 / 89.5 MiB (preset 6, 8 MiB dict); decoder peak 8.03 MiB
(dict + probs). Encode ratio < 1 = BZMR encodes *faster* than liblzma;
the code corpus is the one loser at ×1.83 (33.7 MB/s). Fast-preset-1
reference rows: BZMR 6.9% *smaller* on audio (larger dict), enc ×0.83.

### Cross-checks

- liblzma-written fixtures (tests/vectors, `gen_vectors.py`, deterministic,
  manifest recorded) decode byte-identical in our decoder (t16–t19).
- Our LZMA2 body re-wrapped in an XZ container by python (`tmp/rewrap.py`)
  decodes in liblzma — validates the LZMA2 core and both CRC-64 directions.
- Prior (Benjamin's harness, context): shim output decoded 387/387 in
  tukaani on Android; PandaCo CLI vs xz .lzma interop 261/261.

## 4. Deliberate omissions (and why)

1. **XZ writing** — the point of the exercise: BZMR replaces it; XZ stays
   decode-only. A future XZ writer is a legacy-envelope concern inside
   7ZLAF v8, not libbamboozmr.
2. **Streaming API** (rev.2's init/update/final) — the 7ZLAF role is
   whole-blob, one call each. rev.4 can add it without breaking rev.3
   (struct_size forward-compat is in place).
3. **`depth` parameter** — the SDK's LzmaEnc/bt4 has no depth knob; the
   honest mapping is nice_len → fb (see §7). Documented, not hidden.
4. **BCJ/filters in BZMR** — the BZMR header has no filter field; the
   7ZLAF role uses delta only (which BZMR has natively via delta_dist).
   Legacy BCJ XZ blobs still decode (SDK filter chain in the XZ path).
5. **Multithreading** — single-threaded; the role is one blob per call.
6. **7zr.exe / tukaani fixtures** — neither on this box; allowed with
   reason in checklist §8 (liblzma via `_lzma` is the same code 7ZLAF
   wrote with; tukaani can only decode XZ, already covered).
7. **ASan/UBSan** — not run on this box; the fuzz sweep covers the
   decoder's untrusted-input paths (40k decodes, 0 crashes).
8. **SHA-256 check-type fixture** — liblzma wrote CRC-64/CRC-32 by
   default; the SDK XzDec handles all check types and fuzz exercised the
   header-corruption paths; a SHA256-check fixture is a nice-to-have.

## 5. Bugs found and fixed during Phase 1

1. **Uninitialized `pandaco_stats` on early-error returns** (fuzz-found:
   19 memlimit "overshoots" whose peaks were deterministic garbage, one a
   pointer value). Root cause: error paths that return before writing
   stats left the caller's struct untouched. Fix: zero-fill `*stats` at
   entry of `pandaco_encode`/`pandaco_decode`; detect-fail sets
   `PANDACO_FORMAT_UNKNOWN`. The budget arithmetic itself was sound.
2. **Fuzz seed builder** sent `fb = 0` (< 5 → ARG) because memset-zeroed
   options need the `PANDACO_DEFAULT` sentinels for lc/lp/pb/fb. Test bug;
   fixed in tests/fuzz.c (and noted here because Phase 2 callers will hit
   the same sentinel rule).
3. **bench/make_corpora.py**: invalid hex literal; `bytes.format`; and a
   bytearray slice-assignment that *shrank* the buffer when the 88-byte
   record tail was shorter than 88 (fixed with an exact-width tail).

## 6. Memory accounting audit note

- Every encode/decode carries `pandaco_stats` with `mem_peak` from the
  budgeted allocator (16-byte per-block header, refuse-on-overflow,
  `size > limit − live` check before every allocation).
- Peaks measured (preset 6, 8 MiB dict, 8 MiB inputs): **encode 97.6 /
  89.5 MiB**, **decode 8.03 MiB** (dict + probability arrays). Prior shim
  measurement was 33.6 MB encode / 28.7 MB liblzma on real blobs — the
  difference is dict size and measurement method (that harness measured
  smaller blobs); the decoder side is now well under the 64 MiB art cap.
- **Phase 2 flag:** if 7ZLAF applies the 64 MiB art memlimit on the
  *encode* side too, preset 6 with the 8 MiB auto-dict will return
  MEMLIMIT (needs ~98 MiB). Either give encode its own limit (256 MiB
  default) or cap encode dict/preset on the art path. Decode side is fine
  (8 MiB peak at 8 MiB dict; 1 GiB dict would need ~1 GiB — the declared
  dict vs memlimit rule catches crafted files early).

## 7. Phase 2 preview — xz_codec → pandaco mapping

| xz_codec (liblzma) | pandaco rev.3 | Notes |
|---|---|---|
| `preset` (0..9) | `eo.preset` | 1:1; preset 6 default both sides |
| `nice_len` (8..273) | `eo.fb` (5..273) | `PANDACO_DEFAULT` sentinel = preset's fb; explicit nice_len maps straight through (range covers 8..273) |
| `depth` | — | omitted; SDK bt4 has no depth knob (checklist §11: "omission accepted or revisited" — accepted, documented) |
| `max_dict` | `eo.dict_size` | `UINT64_MAX` = auto rule (next pow2 ≥ src_len, cap 1 GiB) = 7ZLAF's rule; explicit pow2 4 KiB..1 GiB also accepted |
| `lc/lp/pb` | `eo.lc/lp/pb` | `PANDACO_DEFAULT` sentinels; validation lc≤8, lp≤4, pb≤4, lc+lp≤4 |
| `delta_dist` (1..256) | `eo.delta_dist` (0..256) | 0 = no delta |
| CRC64 check | `eo.crc64 = 1` | BZMR trailer (+8 B); keep on for v8 parity with the XZ check |
| `memlimit` (256 MiB; art 64 MiB) | `eo.memlimit` / `dop.memlimit` | 0 = 256 MiB default; decode-side art 64 MiB is ample (8 MiB peak); see §6 encode-side flag |
| output cap (1 GiB; art 64 MiB) | `dop.max_output` | BZMR also pre-checks cap against unpack_size |
| `cancel` flag | `eo.cancel` / `dop.cancel` (`volatile int*`) | checked in the range-coder loops |
| XZ container write | BZMR stream | v8 wire magic `BZMR`; spec docs/BZMR-STREAM.md |
| XZ read (v5/v6) | same `pandaco_decode` | `pandaco_detect_format` dispatches BZMR vs XZ — one entry point, no format flag needed |
| liblzma Sres errors | 9-code `pandaco_status` | mapping in pandaco.h; FORMAT/MEMLIMIT/OUTPUTCAP/CHECK distinct |

Phase 2 gotchas:
- **Sentinels**: options built by `memset` must set lc/lp/pb/fb to
  `PANDACO_DEFAULT` (fb=0 → ARG — the fuzz-seed bug, §5.2).
- **struct_size**: set it; forward-compat copies only the first
  `struct_size` bytes.
- **Determinism**: same input + options ⇒ same bytes (t07), so 7ZLAF can
  keep hash-based dedup/verification.
- **tukaani/liblzma still decode** the legacy XZ fixtures unchanged;
  nothing in Phase 1 altered the XZ decode path's inputs.
- Re-run the bench on the target hardware after wiring (conditions in
  bench/results; runner: `python bench/run_bench_phase1.py`).

## 8. Reproduction

```
cmd /c "F:\BuildTools\VC\Auxiliary\Build\vcvars64.bat && cd /d F:\PandaCo-LZMA\build ^
  && F:\cmake\bin\cmake.exe -G Ninja .. && F:\cmake\bin\cmake.exe --build . -j 8"

build\bzmr_tests.exe                      :: 191/191 checks, 20 cases
build\bzmr_fuzz.exe 0xC0FFEE123456789 2000 :: long sweep (~7 min)
python bench\make_corpora.py              :: regenerates the 4 corpora (sha256 printed)
python bench\run_bench_phase1.py          :: writes bench/results/<date>-phase1.{md,json}
build\pandaco.exe -z file -6 --format=bzmr --delta=4 --json
```

Fixtures: `tests/vectors/` (liblzma-written, `gen_vectors.py`). Corpora:
`bench/corpora/` (deterministic; regenerate rather than commit-shipping —
32 MiB total).

## 9. File map (Phase 1 delta)

```
include/pandaco/pandaco.h        rev.3 API
src/bamboo.c                     BZMR encode/decode, XZ decode-only, presets
src/bzmr_alloc.c                 budgeted allocator
src/bzmr_internal.h              internal contract
src/pandaco.c                    CLI (BZMR + legacy .lzma, --json)
tests/bzmr_tests.c               20 cases / 191 checks
tests/fuzz.c                     mutation fuzzer + LLVMFuzzerTestOneInput
tests/gen_vectors.py             legacy XZ fixtures
tests/smoke.c                    early smoke (kept)
bench/bench.c                    codec-only bench harness
bench/make_corpora.py            4 × 8 MiB corpora
bench/run_bench_phase1.py        bench runner + report writer
bench/results/2026-12-31-phase1.{md,json}
docs/BZMR-STREAM.md              stream spec
docs/FULL-USABILITY-CHECKLIST.md final state (§8/§9/§10/§12 updated)
docs/DESIGN.md                   reconciliation section
tmp/                             worked examples, rewrap cross-check, logs (disposable)
```

*No commits were made anywhere. Phase 2 (7ZLAF repo) starts on Benjamin's
go.*

---

## 10. Correction notes (added 2026-12-31, by the dst_cap-fix job)

Two statements above were found stale by the independent review (full report:
BZMR-PHASE1-INDEPENDENT-REVIEW.md). Recorded here as dated notes rather than
rewrites of the history above, per the doc-hygiene brief:

1. **§2 "Stream spec" row** — says "§4 hdr_crc = CRC-8 over bytes 0..32;
   §17 worked 292-byte stream". Stale. The spec's actual values are
   **CRC-8 over `[0, 34)` of the 35-byte header** (the u16 `fb` field made
   the header 35 bytes; the spec's own §4 carries the draft-to-v1 note) and
   a **293-byte worked stream** (spec §17: 35 header + 250 body + 8
   trailer). The code always agreed; only this summary drifted.
2. **§7 mapping table, `cancel` row** — says cancel is "checked in the
   range-coder loops". Not accurate: the checks are at **chunk/slice
   boundaries** (BZMR decode: each 64 KiB output chunk + before dictionary
   allocation; XZ decode: each `XzUnpacker_Code` slice) **plus the encode
   progress callback** (`ICompressProgress` cadence, roughly per subblock).
   Spec §13 states this accurately; the table row over-promised granularity.