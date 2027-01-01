/* libbamboozmr — public C11 API (rev.3, 31 Dec 2026)
 *
 * Copyright (c) 2026 Benjamin Nicholas Miller (PandaCo). MIT licence.
 * Compression core based on the public-domain LZMA SDK (Igor Pavlov);
 * the SDK itself is not covered by this licence. See LICENSE.
 *
 * ---------------------------------------------------------------------------
 * rev.3 — one-shot buffer-to-buffer API (replaces the rev.2 streaming draft)
 * ---------------------------------------------------------------------------
 * rev.2 specified a streaming interface (actions/flush/reset, reusable
 * stream objects). It was never implemented, and the role libbamboozmr has
 * to fill — 7ZLAF's xz_codec — is one-shot: compress a buffer, decompress a
 * buffer, with a memory limit, an output cap and a cancel flag per call.
 * rev.3 makes that the primary and only public surface:
 *
 *   - pandaco_encode(): input buffer -> BZMR stream (native format).
 *   - pandaco_decode(): BZMR stream or legacy XZ stream -> input buffer.
 *   - XZ is DECODE-ONLY. Encoding XZ in any new path is a defect.
 *
 * rev.2's streaming API (create/encode(action)/reset/destroy, custom
 * allocators, flush points) is deferred to rev.4, not discarded; the
 * design rules it carried (no global state, explicit errors, T3-safe
 * reuse) still govern. The rev.2 FORMAT enum's LZMA1/LZMA2 raw formats
 * shrink to CLI-only features; the library speaks BZMR and XZ.
 *
 * Stream format: docs/BZMR-STREAM.md (BZMR v1, magic "BZMR", Bamboozmr-
 * Stream). Usability gates: docs/FULL-USABILITY-CHECKLIST.md.
 *
 * Conventions:
 *  - No global state; every call is self-contained. Thread-safe: distinct
 *    calls may run concurrently (the budgeted allocator is per-call).
 *  - All errors are explicit return codes; nothing fails silently.
 *  - Non-OK status => *out_len bytes written are NOT meaningful (no
 *    partial output as success). OK => output complete and verified.
 *  - NULL options = all defaults. NULL stats = discard.
 *  - struct_size versioning: 0 or > sizeof(struct) => treat as full size;
 *    smaller => only the first struct_size bytes are read (forward compat).
 */
#ifndef PANDACO_H
#define PANDACO_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ---------- export ---------- */
#if defined(_WIN32) || defined(__CYGWIN__)
  #ifdef BAMBOOZMR_SHARED
    #ifdef BAMBOOZMR_BUILD
      #define BAMBOOZMR_API __declspec(dllexport)
    #else
      #define BAMBOOZMR_API __declspec(dllimport)
    #endif
  #else
    #define BAMBOOZMR_API
  #endif
  #define BAMBOOZMR_API_LOCAL
#else
  #define BAMBOOZMR_API __attribute__((visibility("default")))
#endif

#define PANDACO_VERSION_MAJOR 0
#define PANDACO_VERSION_MINOR 1
#define PANDACO_VERSION_PATCH 0

/* ---------- status ---------- */
typedef enum {
    PANDACO_OK            = 0,
    PANDACO_ERROR_ARG     = -1,  /* null/invalid argument or bad option value */
    PANDACO_ERROR_FORMAT  = -2,  /* corrupt or unsupported stream (BZMR rules
                                    R1-R8/R11-R13; XZ signature/headers/filters) */
    PANDACO_ERROR_MEMLIMIT= -3,  /* memlimit refused: declared dict or tracked
                                    allocation exceeded the budget (early R10
                                    or budgeted-allocator refusal) */
    PANDACO_ERROR_OUTPUTCAP=-4,  /* output cap: unpack_size > max_output up
                                    front, cap hit mid-decode, or encode body
                                    overflowed dst */
    PANDACO_ERROR_CHECK   = -5,  /* integrity check failed: BZMR CRC-64 trailer
                                    or XZ check (CRC32/CRC64/SHA-256) mismatch */
    PANDACO_ERROR_CANCELLED=-6,  /* cancel flag set by the caller */
    PANDACO_ERROR_STATE   = -7,  /* reserved for rev.4 streaming reuse */
    PANDACO_ERROR_INTERNAL= -8   /* SDK invariant broken; should be unreachable */
} pandaco_status;

/* ---------- formats ---------- */
typedef enum {
    PANDACO_FORMAT_BZMR = 0,     /* native BamboozmrStream, magic "BZMR" */
    PANDACO_FORMAT_XZ   = 1,     /* legacy XZ container, decode-only */
    PANDACO_FORMAT_UNKNOWN = 2   /* neither magic (detect result) */
} pandaco_format;

/* ---------- defaults ---------- */
#define PANDACO_DEF_MEMLIMIT   ((size_t)256 << 20)  /* 256 MiB (7ZLAF default) */
#define PANDACO_DEF_MAX_OUTPUT ((size_t)1 << 30)    /* 1 GiB   (7ZLAF default) */
#define PANDACO_DICT_MIN       ((size_t)4096)
#define PANDACO_DICT_MAX_ENC   ((size_t)1 << 30)    /* 1 GiB encoder cap */
#define PANDACO_DICT_MAX_DEC   ((size_t)0xF0000000) /* SDK kLzmaMaxHistorySize */

/* ---------- stats ---------- */
typedef struct {
    uint64_t bytes_in;    /* input bytes handed to the call */
    uint64_t bytes_out;   /* output bytes produced (valid on OK) */
    uint64_t mem_peak;    /* peak library-tracked allocation (budgeted allocator) */
    uint64_t dict_size;   /* dictionary in use (encode: chosen; decode: declared) */
    uint64_t elapsed_ns;  /* 0 unless the caller/CLI fills it */
    pandaco_format format;/* decode: detected format; encode: always BZMR */
} pandaco_stats;

/* ---------- encoder ---------- */
/* Presets mirror the CLI ladder (kPresets in src/pandaco.c):
 *   p0  dict 64 KiB  fb  8  algo fast      p5  dict 4 MiB   fb  64
 *   p1  dict 256 KiB fb 32  algo fast      p6  dict 8 MiB   fb  64  (default)
 *   p2  dict 1 MiB   fb 32  algo fast      p7  dict 16 MiB  fb 128
 *   p3  dict 2 MiB   fb 32  algo normal    p8  dict 32 MiB  fb 273
 *   p4  dict 4 MiB   fb 32  algo normal    p9  dict 64 MiB  fb 273
 * Explicit non-sentinel fields below override the preset. */
#define PANDACO_DEFAULT        UINT32_MAX  /* lc/lp/pb/fb sentinel */

typedef struct {
    uint32_t struct_size;     /* sizeof(pandaco_encode_options) */
    uint32_t preset;          /* 0..9, default 6 */
    uint64_t dict_size;       /* 0 = preset dict; UINT64_MAX = auto from input
                                 (7ZLAF rule: next pow2 >= src_len, floor 4 KiB,
                                 cap 1 GiB); else explicit pow2 4 KiB..1 GiB */
    uint32_t lc, lp, pb;      /* PANDACO_DEFAULT = 3/0/2; lc+lp <= 4 */
    uint32_t fb;              /* PANDACO_DEFAULT = preset's fb; else 5..273 */
    uint32_t delta_dist;      /* 0 = off; 1..256 (7ZLAF clamp) */
    uint32_t crc64;           /* 0/1: CRC-64 trailer over the original input */
    uint64_t memlimit;        /* 0 = PANDACO_DEF_MEMLIMIT */
    volatile int *cancel;     /* NULL = no cancel */
} pandaco_encode_options;

/* ---------- decoder ---------- */
#define PANDACO_DECODE_STRICT_SINGLE    0x01u /* XZ: stop after the first stream;
                                                 trailing bytes => FORMAT error */
#define PANDACO_DECODE_STRICT_GARBAGE   0x02u /* XZ: trailing bytes after the last
                                                 stream => FORMAT (BZMR is always
                                                 length-exact per its header) */

typedef struct {
    uint32_t struct_size;     /* sizeof(pandaco_decode_options) */
    uint32_t flags;           /* PANDACO_DECODE_* bitmask, 0 = defaults:
                                 concatenated XZ allowed, garbage tolerated
                                 (reported via stats.bytes_in) */
    uint64_t memlimit;        /* 0 = PANDACO_DEF_MEMLIMIT; enforced on BOTH
                                 paths via the budgeted allocator — a crafted
                                 huge-dict header is rejected, not honoured */
    uint64_t max_output;      /* 0 = PANDACO_DEF_MAX_OUTPUT */
    volatile int *cancel;     /* NULL = no cancel */
} pandaco_decode_options;

/* ---------- API ---------- */

/* Compress src into dst as a BZMR stream.
 *   *dst_cap: capacity in, bytes written out. Body overflow => OUTPUT_CAP
 *   (header not patched; dst may be dirty).
 *   opt NULL = preset 6 (preset 6's dict, 8 MiB), no delta, no crc64,
 *   default memlimit. The auto-dict rule requires an explicit
 *   dict_size = UINT64_MAX; NULL options do NOT auto-size the dict.
 *   Deterministic: identical (src, effective options) => identical bytes. */
BAMBOOZMR_API pandaco_status pandaco_encode(const void *src, size_t src_len,
    void *dst, size_t *dst_cap,
    const pandaco_encode_options *opt, pandaco_stats *stats);

/* Decompress a BZMR or XZ stream (format detected by magic).
 *   *dst_cap: capacity in, bytes written out. Cap hit mid-stream => OUTPUT_CAP.
 *   opt NULL = concatenated allowed, garbage tolerated, default limits.
 *   OK => output complete; XZ check verified (unless the stream has none);
 *   BZMR CRC-64 verified when flagged. */
BAMBOOZMR_API pandaco_status pandaco_decode(const void *src, size_t src_len,
    void *dst, size_t *dst_cap,
    const pandaco_decode_options *opt, pandaco_stats *stats);

/* Format probe: BZMR / XZ / FORMAT. No allocation, no decoding. */
BAMBOOZMR_API pandaco_format pandaco_detect_format(const void *src, size_t src_len);

/* Upper bound for pandaco_encode dst sizing (generous; exact size unknown
 * without encoding). Returns 0 on overflow of size_t arithmetic. */
BAMBOOZMR_API size_t pandaco_encode_bound(size_t src_len,
    const pandaco_encode_options *opt);

/* Version / diagnostics */
BAMBOOZMR_API uint32_t pandaco_version_number(void);  /* MAJOR*10000+MINOR*100+PATCH */
BAMBOOZMR_API const char *pandaco_version_string(void);   /* "0.1.0" */
BAMBOOZMR_API const char *pandaco_build_string(void);     /* "libbamboozmr 0.1.0 (BZMR 1, SDK 26.07)" */
BAMBOOZMR_API const char *pandaco_status_string(pandaco_status st);

#ifdef __cplusplus
}
#endif
#endif /* PANDACO_H */