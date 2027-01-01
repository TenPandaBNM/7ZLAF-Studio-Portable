/* xz_codec — 7ZLAF's bounded codec shim over libbamboozmr (pandaco rev.3).
 *
 * Phase 2 cutover: the liblzma implementation is replaced by pandaco_encode /
 * pandaco_decode. The function names (xz_*) and the zlaf::v5_kernel-era call
 * signatures are kept deliberately so every call site keeps compiling; the
 * container version governs the stream type, never the payload sniffing:
 *
 *   - xz_compress_bounded() now writes a native BZMR stream (magic "BZMR").
 *     v8 containers are BZMR-only; XZ is decode-only in libbamboozmr, so any
 *     NEW path that produced XZ now produces BZMR (Phase 1 handover §4/§7).
 *   - xz_decompress() dispatches BZMR vs legacy XZ internally via
 *     pandaco_detect_format inside pandaco_decode. Legacy v5/v6 XZ payloads
 *     decode through the SDK XzUnpacker decode-only path.
 *
 * Parameter mapping (Phase 1 handover §7, applied 1:1):
 *   preset            -> eo.preset (0..9, same ladder; >9 => INVALID_ARG)
 *   nice_len          -> eo.fb; 0 means "preset default" (PANDACO_DEFAULT
 *                        sentinel). The old liblzma code clamped 0 -> 8; no
 *                        current call site passes 0, and the sentinel is the
 *                        documented pandaco mapping. Clamp 8..273 otherwise.
 *   depth             -> ACCEPTED AND IGNORED. The SDK bt4 matcher has no
 *                        depth knob (Phase 1 handover §4.3 / §7). Documented.
 *   max_dict          -> eo.dict_size. The old auto rule is replicated
 *                        exactly (start 64 KiB, double while < src_len and
 *                        < max_dict, floor min 4096), then floored to a
 *                        power of two: liblzma accepted arbitrary dict sizes,
 *                        pandaco requires pow2 4 KiB..1 GiB. Rounding DOWN
 *                        (largest pow2 <= resolved dict) never exceeds the
 *                        caller's cap (Lane A interim finding, 2026-12-31).
 *   lc/lp/pb          -> explicit pass-through (NOT sentinels): the old code
 *                        overwrote the preset values with the raw arguments
 *                        (0 meant lzma lc=0), and every 7ZLAF call site
 *                        passes a valid combination (lc in {0,2,4}, lp=0,
 *                        pb in {0,2}, lc+lp<=4). BZMR accepts the same
 *                        ranges, so pass-through preserves 7ZLAF semantics;
 *                        invalid combos fail fast as INVALID_ARG.
 *   delta_dist        -> eo.delta_dist, clamped 1..256 (0 = off), as before.
 *   CRC-64            -> eo.crc64 = 1 always (v8 parity with the XZ CRC64
 *                        check the old writer used).
 *   memlimit          -> 0 => PANDACO_DEF_MEMLIMIT (256 MiB). The shim has
 *                        no encode memlimit parameter and NO encode site may
 *                        inherit the 64 MiB art decode cap (preset 6 peaks
 *                        ~98 MiB; Phase 1 handover §6).
 *   cancel            -> wired on BOTH sides. Decode: dop.cancel (checked
 *                        inline in bamboo.c — never had a bug). Encode:
 *                        eo.cancel = cancel_flag, with the entry check above
 *                        kept as the fast path (pre-encode cancel semantics
 *                        unchanged) and cooperative mid-encode cancel handled
 *                        by the library's progress callback. Phase 2 blocker
 *                        B1 (a non-NULL eo.cancel always returned CANCELLED —
 *                        bamboo.c progress-thunk vtable cast bug) is fixed in
 *                        the library (one-struct BzmrProgress, re-vendored
 *                        2027-01-01; PandaCo handover
 *                        docs/handoffs/2027-01-01-bzmr-b1-fix-strata.md).
 *                        Covered by the library's t22 and the 7ZLAF-side
 *                        regression tests/cpp/test_lib7zlaf.cpp
 *                        ::test_shim_encode_cancel().
 *
 * Decode-side parameters (unchanged API):
 *   memlimit_bytes    -> dop.memlimit (0 => 256 MiB default). The 64 MiB art
 *                        cap stays on the DECODE side only (8 MiB peak).
 *   max_output_bytes  -> dop.max_output (0 => 1 GiB default). BZMR also
 *                        pre-checks the cap against the header unpack_size.
 *
 * Status mapping to ZLAF codes (documented per Phase 2 brief):
 *   decode: OK->ZLAF_OK; FORMAT,CHECK->CORRUPT; MEMLIMIT->OOM;
 *           OUTPUTCAP->CORRUPT (bomb test: cap breach = corrupt payload);
 *           CANCELLED->CANCELLED; ARG->INVALID_ARG; STATE->UNSUPPORTED;
 *           INTERNAL->CORRUPT (defensive; should be unreachable).
 *   encode: OK->ZLAF_OK; ARG->INVALID_ARG; MEMLIMIT->OOM;
 *           OUTPUTCAP->OOM (dst bound overflow; encode_bound should prevent);
 *           CANCELLED->CANCELLED; FORMAT,CHECK->CORRUPT (defensive);
 *           STATE->UNSUPPORTED; INTERNAL->CORRUPT (defensive).
 */
#include "xz_codec.hpp"

#include "zlaf/zlaf_core.h"

#include <pandaco/pandaco.h>

#include <algorithm>
#include <cstdint>
#include <vector>

namespace zlaf {

namespace {

/* Largest power of two <= v (floor >= 1). pandaco requires an explicit
 * dict_size to be a pow2 in 4 KiB..1 GiB; the legacy auto rule can resolve a
 * non-pow2 dict when max_dict itself is non-pow2 (e.g. 6 MiB), so the
 * resolved dict is rounded DOWN — it never exceeds the caller's cap.
 * (Lane A interim finding 2026-12-31; same rule as lane A's shim.) */
uint64_t pow2_floor(uint64_t v) noexcept {
    uint64_t p = 1;
    while (p <= (v >> 1)) p <<= 1;
    return p;
}

int map_decode_status(pandaco_status st) noexcept {
    switch (st) {
        case PANDACO_OK:             return ZLAF_OK;
        case PANDACO_ERROR_ARG:      return ZLAF_ERR_INVALID_ARG;
        case PANDACO_ERROR_FORMAT:   return ZLAF_ERR_CORRUPT;
        case PANDACO_ERROR_MEMLIMIT: return ZLAF_ERR_OOM;
        case PANDACO_ERROR_OUTPUTCAP:return ZLAF_ERR_CORRUPT;
        case PANDACO_ERROR_CHECK:    return ZLAF_ERR_CORRUPT;
        case PANDACO_ERROR_CANCELLED:return ZLAF_ERR_CANCELLED;
        case PANDACO_ERROR_STATE:    return ZLAF_ERR_UNSUPPORTED;
        case PANDACO_ERROR_INTERNAL: return ZLAF_ERR_CORRUPT;
    }
    return ZLAF_ERR_CORRUPT;
}

int map_encode_status(pandaco_status st) noexcept {
    switch (st) {
        case PANDACO_OK:             return ZLAF_OK;
        case PANDACO_ERROR_ARG:      return ZLAF_ERR_INVALID_ARG;
        case PANDACO_ERROR_FORMAT:   return ZLAF_ERR_CORRUPT; /* defensive */
        case PANDACO_ERROR_MEMLIMIT: return ZLAF_ERR_OOM;
        case PANDACO_ERROR_OUTPUTCAP:return ZLAF_ERR_OOM; /* dst bound overflow */
        case PANDACO_ERROR_CHECK:    return ZLAF_ERR_CORRUPT; /* defensive */
        case PANDACO_ERROR_CANCELLED:return ZLAF_ERR_CANCELLED;
        case PANDACO_ERROR_STATE:    return ZLAF_ERR_UNSUPPORTED;
        case PANDACO_ERROR_INTERNAL: return ZLAF_ERR_CORRUPT; /* defensive */
    }
    return ZLAF_ERR_CORRUPT;
}

} // namespace

int xz_decompress(
    const uint8_t *src,
    size_t src_len,
    std::vector<uint8_t> &dst,
    volatile int *cancel_flag,
    uint64_t memlimit_bytes,
    size_t max_output_bytes
) {
    dst.clear();
    if (!src || src_len == 0) return ZLAF_OK;

    pandaco_decode_options dop{};
    dop.struct_size = static_cast<uint32_t>(sizeof(dop));
    dop.flags = 0; /* concatenated XZ allowed, trailing garbage tolerated (old LZMA_CONCATENATED parity) */
    dop.memlimit = memlimit_bytes;       /* 0 => PANDACO_DEF_MEMLIMIT (256 MiB) */
    dop.max_output = max_output_bytes;   /* 0 => PANDACO_DEF_MAX_OUTPUT (1 GiB) */
    dop.cancel = cancel_flag;

    const size_t eff_cap = max_output_bytes ? max_output_bytes
                                            : static_cast<size_t>(PANDACO_DEF_MAX_OUTPUT);
    /* Grow-the-output-buffer loop: pandaco reports OUTPUTCAP when dst is too
     * small; the required size is not known up front, so start at 1 MiB and
     * quadruple until the caller's cap is reached. Typically one attempt. */
    size_t cap = std::min<size_t>(std::max<size_t>(eff_cap, 1u << 20), 1u << 20);
    for (;;) {
        std::vector<uint8_t> buf(cap);
        size_t cap_in = cap;
        const pandaco_status st = pandaco_decode(src, src_len, buf.data(), &cap_in, &dop, nullptr);
        if (st == PANDACO_ERROR_OUTPUTCAP && cap < eff_cap) {
            cap = std::min<size_t>(std::max<size_t>(cap * 4, cap + (cap >> 1)), eff_cap);
            continue;
        }
        const int rc = map_decode_status(st);
        if (rc == ZLAF_OK) {
            dst.assign(buf.data(), buf.data() + cap_in);
        }
        return rc;
    }
}

int xz_compress_bounded(
    const uint8_t *src,
    size_t src_len,
    uint32_t preset,
    uint32_t nice_len,
    uint32_t depth,
    uint32_t max_dict,
    uint32_t lc,
    uint32_t lp,
    uint32_t pb,
    uint32_t delta_dist,
    std::vector<uint8_t> &dst,
    volatile int *cancel_flag
) {
    dst.clear();
    if (!src || src_len == 0) return ZLAF_OK;
    /* Entry cancel check: fast path preserving the old pre-encode cancel
     * semantics (mid-encode cooperative cancel is the library's job, via
     * eo.cancel below). */
    if (cancel_flag && *cancel_flag) return ZLAF_ERR_CANCELLED;

    if (preset > 9u) return ZLAF_ERR_INVALID_ARG;
    if (lc > 8u || lp > 4u || pb > 4u || (lc + lp) > 4u) return ZLAF_ERR_INVALID_ARG;
    (void)depth; /* accepted + ignored: SDK bt4 has no depth knob (documented) */

    /* Auto-dict rule replicated from the liblzma-era implementation
     * (old lines 101-105), then floored to pow2 for pandaco (never exceeds
     * the caller's max_dict cap). */
    uint64_t dict = 65536u;
    while (dict < src_len && dict < max_dict) {
        dict <<= 1u;
    }
    dict = std::min<uint64_t>(dict, std::max<uint64_t>(4096u, max_dict));
    dict = std::min<uint64_t>(std::max<uint64_t>(pow2_floor(dict), 4096u),
                              static_cast<uint64_t>(PANDACO_DICT_MAX_ENC));

    pandaco_encode_options eo{};
    eo.struct_size = static_cast<uint32_t>(sizeof(eo));
    eo.preset = preset;
    eo.dict_size = dict;
    eo.lc = lc;
    eo.lp = lp;
    eo.pb = pb;
    eo.fb = nice_len ? std::clamp<uint32_t>(nice_len, 8u, 273u) : PANDACO_DEFAULT;
    eo.delta_dist = (delta_dist > 0u) ? std::clamp<uint32_t>(delta_dist, 1u, 256u) : 0u;
    eo.crc64 = 1u;      /* v8 parity with the XZ CRC-64 check */
    eo.memlimit = 0u;   /* => PANDACO_DEF_MEMLIMIT 256 MiB; encode never
                           inherits the 64 MiB art decode cap */
    /* Encode cancel: WIRED for real (2027-01-01). Phase 2 blocker B1 forced
     * this to NULL because a non-NULL eo.cancel always returned CANCELLED
     * (bamboo.c wired the progress callback through two stack structs; the
     * cast-back read the vtable's own function pointer as the cancel flag).
     * The library fix (one-struct BzmrProgress, re-vendored 2027-01-01) makes
     * a live cancel pointer safe: never-set flag => OK; flag set (before or
     * during the encode) => PANDACO_ERROR_CANCELLED => ZLAF_ERR_CANCELLED.
     * The entry check above still short-circuits pre-encode cancels. */
    eo.cancel = cancel_flag;

    size_t cap = pandaco_encode_bound(src_len, &eo);
    if (cap == 0) cap = src_len + 4096;
    dst.resize(cap);
    size_t cap_in = cap;
    const pandaco_status st = pandaco_encode(src, src_len, dst.data(), &cap_in, &eo, nullptr);
    const int rc = map_encode_status(st);
    if (rc == ZLAF_OK) {
        dst.resize(cap_in);
    } else {
        dst.clear();
    }
    return rc;
}

} // namespace zlaf