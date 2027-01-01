# Handover — BZMR decode `*dst_cap` fix + doc-hygiene pass

Date: 2026-12-31 · Author: Strata (implementation agent) · Brief:
`F:\Models\strata\brief-pandaco-dstcap-fix.md` (PandaBot, for Benjamin
Miller) · Follows `2026-12-31-bzmr-phase1-strata.md` · Working tree only —
**no commits, no pushes, no releases, no GitHub posts**.

Independent review of Phase 1 (PandaBot Linux cross-check + the Strata Qwen4
swarm on the ASUS ROG Flow Z13, full report
`BZMR-PHASE1-INDEPENDENT-REVIEW.md`) confirmed one substantive defect: the
BZMR decode path never checked the stream's `unpack_size` against the
caller's `*dst_cap`. This job fixes it, adds regression tests, and reconciles
the nine doc-drift items the review found.

---

## 1. Result in one paragraph

`bzmr_decode_bzmr` now refuses **before decoding** when `unpack_size >
*dst_cap`, returning `PANDACO_ERROR_OUTPUTCAP` with `*dst_cap` untouched and
stats consistent with the XZ path on the same error (`src/bamboo.c:539-560`,
one insertion after R9). The Z13 swarm's repro — 64 KiB stream, `*dst_cap`
4096 — went from `OK` + 61,440 bytes past the buffer (canary-verified) to
`OUTPUT_CAP` + canary intact. New regression case **t21** (11 checks) covers
the small-cap BZMR case with a canary, the exact-cap success case, and the
same small-cap scenario against an XZ stream. Gates: clean rebuild 64/64
steps, **0 warnings**; suite **202/202 checks, 21 cases** (was 191/191, 20
cases); fuzz sweep at Phase 1 parameters **40,420 decodes, 0 fails** with an
identical status histogram; probe re-run clean on all three scenarios; all
20 pre-existing cases still pass unchanged, so presets, auto-dict, memlimit
enforcement, XZ decode and determinism are as before. Caller audit: every
decode call site in the tree is clean (§4). Doc pass: all 9 items (§5).
Phase 2 untouched.

## 2. Job 1 — the fix

### Defect

`bzmr_decode_bzmr` validated `unpack_size` only against `max_output` (R9)
and then decoded up to `unpack_size` bytes into the caller's `dst`. The API
contract (`pandaco.h`, decode comment: `*dst_cap` is the capacity; a cap hit
means OUTPUT_CAP) and the XZ path (`out_cap = min(*dst_cap, max_output)`)
both honour the caller's capacity; the BZMR path did not. Per the spec's
tie-break rule (spec wins; code is the bug), this was a code bug. Empirically
confirmed three times, most recently by the Z13 swarm's probe.

### Fix — `src/bamboo.c`, `bzmr_decode_bzmr`, lines 539-560

One insertion immediately after the R9 check (which stays first, so
output-cap beats memlimit/format precedence exactly as the R-rule order
prescribes):

```c
/* R9 caller-capacity guard: ... (comment in place) */
if (unpack_size > (uint64_t)*dst_cap) {
    if (stats) {
        stats->bytes_in  = src_len;
        stats->bytes_out = 0;
        stats->mem_peak  = 0;
        stats->dict_size = dict;
        stats->elapsed_ns = 0;
        stats->format    = PANDACO_FORMAT_BZMR;
    }
    return PANDACO_ERROR_OUTPUTCAP;
}
```

Design points:

- **Placement**: in the R-rule block, right after R9 and before R10. It is
  the same family of early output-cap reject as R9 (the spec's R9 row now
  says both), it runs before any allocation or write, and it preserves the
  documented rule ordering (cap before memlimit before truncation).
- **`*dst_cap` write-back**: the early return leaves `*dst_cap` untouched —
  exactly the XZ path's behaviour on OUTPUT_CAP (it writes back only on OK).
  (The BZMR path's `bzmr_done:` label writes `out_pos` on late error paths
  as before; that pre-existing difference is unchanged by this job.)
- **Stats on this error**: mirrors the XZ path — `bytes_out = 0` (the
  zero-on-non-OK convention), `bytes_in = src_len`, `mem_peak = 0` (nothing
  allocated yet; the XZ equivalent reflects whatever the unpacker had
  allocated when its cap bound), `format = BZMR`. `dict_size` reports the
  declared dict, per the header's "decode: declared" field contract (R7 has
  already validated it at this point).
- **Spec sync**: `docs/BZMR-STREAM.md` §8 R9 row now reads "`unpack_size ≤
  max_output` **and `unpack_size ≤ *dst_cap`** …", so spec and code agree
  (the fix brings the code in line with the public-header contract; the
  spec row is amended to state it explicitly rather than deviate silently).
- **Boundary**: the check is strict `>` — `unpack_size == *dst_cap` decodes
  normally (t21 covers it). The one deliberate edge: an empty stream
  (`unpack_size = 0`) with `*dst_cap = 0` passes and decodes OK (writes
  nothing), where the XZ path would report OUTPUT_CAP at `out_cap = 0`.
  Not chased — see §7.

### The caller audit (brief: "audit the remaining decode entry points and
the CLI's decode usage … even if clean")

`pandaco_decode` is the only public decode entry; it dispatches to
`bzmr_decode_bzmr` / `bzmr_decode_xz`. Every call site in the tree:

| Call site | dst_cap vs unpack_size | Verdict |
|---|---|---|
| `src/pandaco.c` `do_decode_bzmr` (~:289) | reads `unpack_size` from the header, allocates **exactly** that many bytes, passes `max_output = unpack` | clean — guard passes by equality |
| `src/pandaco.c` `do_decode_xz` (~:333) | XZ path; buffer and `max_output` grow together from 1 MiB on OUTPUT_CAP (`cap == max_output` always) | clean — unaffected |
| `tests/fuzz.c` `run_one` | all four passes set `cap = max_output` (cap_hint, or 4096/4096 on the small-cap pass) | clean — the new guard can never fire where R9 didn't first; histogram unchanged |
| `tests/bzmr_tests.c` | every case passes cap ≥ unpack except the deliberate cap tests (t13 R9: max_output binds first; t15/t20/t21 as designed) | clean — all pass |
| `tests/smoke.c` [1]–[6] | empty (0 ≤ 36), 1 MiB and delta (cap == n), R9 case (`max_output` 10000 binds before the cap-16 guard; same status), R10 case (`unpack = 0`), garbage (FORMAT at detect) | clean |
| `bench/bench.c` (~:124) | `dst_cap = max_output = raw_len + 4096` ≥ unpack | clean |

No other decode entry points exist (the CLI's `-t` test mode routes through
the same two functions). **Audit result: nothing else to fix.**

## 3. Regression tests — `tests/bzmr_tests.c`, case t21 (11 checks)

`t21_decode_dstcap()` — 64 KiB BZMR stream (preset 6), three scenarios:

1. **BZMR, `dst_cap` 4096 < `unpack_size` 65536**: buffer of 4096 + 64 KiB
   canary (0xC7) pre-filled; decode must return `OUTPUT_CAP`, leave **all**
   canary bytes intact, leave `*dst_cap` at 4096, and report
   `bytes_out = 0`, `bytes_in = stream length`. (Pre-fix: OK, 61,440 bytes
   past the cap.)
2. **BZMR, `dst_cap` exactly 65536**: still OK, byte-identical output.
3. **XZ, `v_plain.xz` (200 KB), `dst_cap` 4096 + canary**: `OUTPUT_CAP`,
   canary intact — the XZ path's already-correct behaviour stays correct.

Suite total: **202/202 checks, 21 cases** (was 191/191, 20 cases; the new
case contributes 11 checks including the shared `do_encode` bound sanity
check).

## 4. Job 2 — doc hygiene (9 items)

All doc-side; the code is the reference except where the spec's contract is
(the Job 1 fix).

| # | Item | Edit |
|---|------|------|
| 1 | `docs/BZMR-STREAM.md:7` referenced a nonexistent `src/bzmr_stream.c` | Preamble now points at `src/bamboo.c` (header/body, API, both decode paths — "there is no separate `bzmr_stream.c`") + `src/bzmr_alloc.c` |
| 2 | Phase 1 handover spec summary stale (CRC-8 "0..32", "292-byte" worked stream) | **§10 Correction notes** appended to `docs/handoffs/2026-12-31-bzmr-phase1-strata.md` (dated note, history above left intact): actual = CRC-8 over `[0,34)` of the 35-byte header, 293-byte worked stream |
| 3 | `docs/BZMR-STREAM.md` §16 claimed `vectors.json` + golden `.bzmr` streams | §16 rewritten to describe what is actually there: `manifest.txt` + `v_*.{raw,xz}` liblzma-written XZ fixtures; **BZMR golden vectors do not exist yet** — conformance evidence is t13's in-process crafted streams + the fuzz seeds; the json schema is kept as the intended future schema |
| 4 | `include/pandaco/pandaco.h:160` — NULL opts "preset 6, auto dict" | Encode comment corrected: NULL = preset 6 **with preset 6's dict (8 MiB)**; auto-dict requires explicit `dict_size = UINT64_MAX` |
| 5 | `docs/BZMR-STREAM.md` §7 caller "`max_dict`" field; auto trigger missing | §7 encoder bullet corrected: the field is `dict_size` (`0` = preset dict, explicit pow2, **`UINT64_MAX` = auto**); no `max_dict` field exists |
| 6 | `docs/BZMR-STREAM.md` §13 "stats still filled (bytes produced so far)" | §13 corrected: `bytes_out` is **zeroed on every non-OK status**; `mem_peak`/`bytes_in`/`dict_size`/`format` are filled |
| 7 | Phase 1 handover: cancel "checked in the range-coder loops" | **§10 Correction notes** (same dated section as item 2): checks are at chunk/slice boundaries (BZMR per 64 KiB chunk + pre-dict-alloc; XZ per `XzUnpacker_Code` slice) plus the encode `ICompressProgress` callback; spec §13 is accurate |
| 8 | Stale cross-references: §7 and §15 point to §10 for memory semantics | §7 decoder bullet `(§10)` → `(§12)`; §15 "hole §10/§15 close" → "§12/§15". **Bonus, same family**: §8's R10 row also said "final authority, §10" → repointed to §12 |
| 9 | §12 memlimit enumeration omits the encode scratch buffer | §12 encode bullet now lists the `pandaco_encode_bound`-sized scratch buffer alongside the delta working copy and encoder allocations (the code budgets it via `bzmr_alloc_alloc`, bamboo.c:389) |

Plus the Job 1 spec sync described in §2 (R9 row).

## 5. Verification gates

### G1 — Clean rebuild (0 errors, warnings reported verbatim)

`build\` deleted; reconfigured + rebuilt from scratch (MSVC 19.44, Ninja,
`/O2 /MD`):

```
[64/64] Linking C executable pandaco.exe
```

64/64 steps, exit 0. `Select-String -Pattern 'warning|error'` over the full
build log: **0 matches — no warnings**.

Note: a bare `cmake -G Ninja ..` in a fresh build dir seeded
`CMAKE_BUILD_TYPE=Debug` on this box despite the CMakeLists Release default
(cause not run down — no env var set at user/machine level; the phase-1
repro line in the old handover has the same exposure). Reconfigured with an
explicit `-DCMAKE_BUILD_TYPE=Release`; the repro block below includes the
flag. Observation only.

### G2 — Full test suite

```
build\bzmr_tests.exe
== 21  decode honours *dst_cap (BZMR pre-check + XZ regression)
...
202/202 checks passed, 0 failed (21 cases)
```

All 20 pre-existing cases pass unchanged (t01–t20), including the R9/R10
rule cases, XZ fixtures, caps and cancel — i.e. **presets, auto-dict rule,
memlimit enforcement, XZ decode and determinism are as before**. New-case
excerpt:

```
  ok   status OUTPUT_CAP == OUTPUT_CAP
  ok   BZMR cap 4096 < unpack 65536: canary intact (0 damaged)
  ok   error path: *dst_cap untouched (4096), bytes_out = 0, bytes_in = 776
  ok   status OK == OK
  ok   BZMR cap exactly unpack_size: OK, byte-identical
  ok   status OUTPUT_CAP == OUTPUT_CAP
  ok   XZ cap 4096 < 200000 unpacked: canary intact (0 damaged)
```

### G3 — Fuzz sweep, Phase 1 parameters

`build\bzmr_fuzz.exe 0xC0FFEE123456789 2000` (12 seeds × 2000 iters, all
four invariant passes):

```
fuzz: seed=0xC0FFEE123456789 iters/seed=2000 seeds=12
  [ 1/12] bz_plain ... [12/12] v_big.xz 3099720 B done   (12/12 seeds)
fuzz: 40420 decodes, 0 fail(s)
  OK=12045 FORMAT=22491 CHECK=1137 MEMLIMIT=3940 OUTPUTCAP=807 CANCELLED=0 STATE=0 INTERNAL=0 ARG=0
```

40,420 decodes, 0 fails — decode count and status histogram **identical to
Phase 1** (OK=12045 FORMAT=22491 CHECK=1137 MEMLIMIT=3940 OUTPUTCAP=807),
as expected: every fuzz pass sets `cap == max_output`, so the new guard can
only fire where R9 already fired first.

### G4 — dst_cap probe re-run (`tmp/dstcap_probe.c`)

Same scenario as the swarm probe, run against the **pre-fix** Phase 1 build
first (defect reproduced), then the fixed build. Probe: 64 KiB BZMR stream,
`dst_cap` 4096, 64 KiB canary region after the cap.

Pre-fix (Phase 1 `build\bamboozmr.lib`):

```
encode: status=OK stream=776 B unpack_size=65536 dict=8388608
probe1 BZMR  cap=4096: status=OK  cap_writeback=65536  stats.bytes_out=65536  canary: DAMAGED (61189/65536 bytes overwritten)
probe2 BZMR  cap=65536: status=OK  cap_writeback=65536  identical=yes
probe3 XZ   cap=4096: status=OUTPUT_CAP  cap_writeback=4096  canary: intact (0/65536 bytes overwritten)
```

Post-fix:

```
encode: status=OK stream=776 B unpack_size=65536 dict=8388608
probe1 BZMR  cap=4096: status=OUTPUT_CAP  cap_writeback=4096  stats.bytes_out=0  canary: intact (0/65536 bytes overwritten)
probe2 BZMR  cap=65536: status=OK  cap_writeback=65536  identical=yes
probe3 XZ   cap=4096: status=OUTPUT_CAP  cap_writeback=4096  canary: intact (0/65536 bytes overwritten)
```

(61,189 rather than 61,440 canary bytes read as damaged only because 251
decoded bytes coincidentally equalled 0xC7; the write extent is the full
65,536 − 4,096 = 61,440.)

### G5 — Nothing else changed

Covered by G2 (20/20 prior cases), G3 (identical histogram), and the audit
(§2): the only behavioural delta is the refuse-before-decode on
`unpack_size > *dst_cap`.

## 6. Found but not fixed (and open items)

1. **CRC table-init thread race** (`src/bamboo.c:267-275`,
   `bzmr_crc_tables_once`) — the plain-int `ready` flag under concurrent
   first-time callers. Flagged in the review as observation-only; **still
   open**, per the brief. (The generators are idempotent, so the worst case
   is a redundant table write — spec §18 says as much.)
2. **CMake build-type seeding** — fresh-bare-configure defaulted to Debug on
   this box (§5 G1 note). Worked around with the explicit flag; not run
   down. Worth a one-line `-D` in the reproduction docs either way.
3. **Empty-stream zero-cap edge** — BZMR `unpack_size = 0` with `*dst_cap =
   0` now decodes OK (writes nothing) where XZ with `out_cap = 0` reports
   OUTPUT_CAP. The brief's rule is literally "`unpack_size > *dst_cap` ⇒
   OUTPUTCAP", and 0 > 0 is false; a caller passing a NULL-but-nonempty `dst`
   with cap 0 is pathological. Left as-is; noted for rev.4 if anyone cares.
4. **`bzmr_done:` write-back asymmetry (pre-existing)** — BZMR decode writes
   `*dst_cap = out_pos` on late error paths that reach the label, where XZ
   writes back only on OK. Untouched by this job (the brief scoped the
   consistency requirement to the new error). Noted.
5. **Out of scope per the brief**: the four POSIX-only build issues
   (BUNDLE-NOTES.md), bench re-runs, Phase 2 (7ZLAF wiring, still gated on
   Benjamin).

## 7. Reproduction

```
cmd /c "F:\BuildTools\VC\Auxiliary\Build\vcvars64.bat && cd /d F:\PandaCo-LZMA ^
  && F:\cmake\bin\cmake.exe -G Ninja -DCMAKE_BUILD_TYPE=Release -B build -S . ^
  && F:\cmake\bin\cmake.exe --build build -j 8"

build\bzmr_tests.exe                        :: 202/202 checks, 21 cases
build\bzmr_fuzz.exe 0xC0FFEE123456789 2000  :: long sweep (~7 min), 40,420 / 0

:: probe (pre/post dst_cap scenario):
cl /nologo /O2 /MD /Iinclude tmp\dstcap_probe.c build\bamboozmr.lib ^
   /Fe:tmp\dstcap_probe.exe /Fo:tmp\
tmp\dstcap_probe.exe
```

## 8. File map (this job's delta)

```
src/bamboo.c                              Job 1: R9 caller-capacity guard (lines 539-560)
tests/bzmr_tests.c                        t21_decode_dstcap + main wiring + header comment
docs/BZMR-STREAM.md                       hygiene items 1,3,5,6,8,9 + R9 row sync (§2, §8)
include/pandaco/pandaco.h                 hygiene item 4 (encode NULL-options comment)
docs/handoffs/2026-12-31-bzmr-phase1-strata.md
                                          hygiene items 2,7 (§10 correction notes)
docs/handoffs/2026-12-31-bzmr-dstcap-fix-strata.md
                                          this handover
tmp/dstcap_probe.c (+ .exe)               probe (disposable, tmp/)
```

*No commits were made. Phase 2 (7ZLAF wiring) stays gated on Benjamin.*