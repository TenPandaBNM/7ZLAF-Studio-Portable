/* bamboo.c - libbamboozmr core.
 *
 * Public one-shot API (pandaco.h rev.3):
 *   - pandaco_encode(): buffer -> BZMR stream (native format, spec v1).
 *   - pandaco_decode(): BZMR stream or legacy XZ stream -> buffer.
 *   - XZ is DECODE-ONLY compatibility (7ZLAF v5/v6 legacy files).
 *
 * Build blocks on the public-domain LZMA SDK 26.07 (Igor Pavlov):
 * Lzma2Enc/Lzma2Dec (LZMA2), XzDec (XzUnpacker), Delta, XzCrc64.
 *
 * Conventions (pandaco.h rev.3 header comment):
 *   - non-OK status => *out_len / dst contents are not meaningful;
 *   - memlimit bounds library-tracked allocations via the budgeted
 *     ISzAlloc (bzmr_alloc.c);
 *   - cancel is cooperative (decode: per chunk/slice; encode: per
 *     subblock via ICompressProgress).
 *
 * Copyright (c) 2026 Benjamin Nicholas Miller (PandaCo). MIT licence.
 */
#include <stdlib.h>
#include <string.h>

#define BZMR_XZ_DEBUG 0   /* set 1 for XZ path trace prints (see §15) */
#include <stdio.h>

#include "pandaco/pandaco.h"
#include "bzmr_internal.h"

#include "7zTypes.h"
#include "LzmaEnc.h"
#include "Lzma2Enc.h"
#include "Lzma2Dec.h"
#include "Xz.h"
#include "Delta.h"
#include "XzCrc64.h"
#include "7zCrc.h"

#ifdef BZMR_DEBUG
#include <stdio.h>
#define BZMR_LOG(...) fprintf(stderr, __VA_ARGS__)
#else
#define BZMR_LOG(...) ((void)0)
#endif

/* ---------- version / diagnostics ---------- */

#define BZMR_VERSION_STRING "0.1.0"

uint32_t pandaco_version_number(void)
{
    return PANDACO_VERSION_MAJOR * 10000u + PANDACO_VERSION_MINOR * 100u
         + PANDACO_VERSION_PATCH;
}

const char *pandaco_version_string(void) { return BZMR_VERSION_STRING; }

const char *pandaco_build_string(void)
{
    return "libbamboozmr " BZMR_VERSION_STRING " (BZMR 1, SDK 26.07)";
}

const char *pandaco_status_string(pandaco_status st)
{
    switch (st) {
    case PANDACO_OK:             return "OK";
    case PANDACO_ERROR_ARG:      return "ARG_ERROR";
    case PANDACO_ERROR_FORMAT:   return "FORMAT_ERROR";
    case PANDACO_ERROR_MEMLIMIT: return "MEM_LIMIT";
    case PANDACO_ERROR_OUTPUTCAP:return "OUTPUT_CAP";
    case PANDACO_ERROR_CHECK:    return "CHECK_ERROR";
    case PANDACO_ERROR_CANCELLED:return "CANCELLED";
    case PANDACO_ERROR_STATE:    return "STATE_ERROR";
    case PANDACO_ERROR_INTERNAL: return "INTERNAL";
    default:                     return "UNKNOWN";
    }
}

/* ---------- format probe ---------- */

pandaco_format pandaco_detect_format(const void *src, size_t src_len)
{
    const uint8_t *p = (const uint8_t *)src;
    if (!p || src_len < 6)
        return PANDACO_FORMAT_UNKNOWN;
    if (p[0] == BZMR_MAGIC_0 && p[1] == BZMR_MAGIC_1 &&
        p[2] == BZMR_MAGIC_2 && p[3] == BZMR_MAGIC_3)
        return PANDACO_FORMAT_BZMR;
    if (p[0] == 0xFD && p[1] == 0x37 && p[2] == 0x7A &&
        p[3] == 'X' && p[4] == 'Z' && p[5] == 0x00)
        return PANDACO_FORMAT_XZ;
    return PANDACO_FORMAT_UNKNOWN;
}

/* ---------- CRC-8 and BE helpers ---------- */

uint8_t bzmr_crc8(const uint8_t *p, size_t n)
{
    uint8_t c = 0;
    size_t i;
    int b;
    for (i = 0; i < n; i++) {
        c ^= p[i];
        for (b = 0; b < 8; b++)
            c = (uint8_t)((c & 0x80) ? ((c << 1) ^ 0x07) : (c << 1));
    }
    return c;
}

void bzmr_put_u16(uint8_t *p, uint16_t v)
{ p[0] = (uint8_t)(v >> 8); p[1] = (uint8_t)v; }

uint16_t bzmr_get_u16(const uint8_t *p)
{ return (uint16_t)(((uint16_t)p[0] << 8) | p[1]); }

void bzmr_put_u32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)(v >> 24); p[1] = (uint8_t)(v >> 16);
    p[2] = (uint8_t)(v >> 8);  p[3] = (uint8_t)v;
}

uint32_t bzmr_get_u32(const uint8_t *p)
{
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) |
           ((uint32_t)p[2] << 8)  |  (uint32_t)p[3];
}

void bzmr_put_u64(uint8_t *p, uint64_t v)
{
    int i;
    for (i = 0; i < 8; i++)
        p[i] = (uint8_t)(v >> (56 - 8 * i));
}

uint64_t bzmr_get_u64(const uint8_t *p)
{
    uint64_t v = 0;
    int i;
    for (i = 0; i < 8; i++)
        v = (v << 8) | p[i];
    return v;
}

/* ---------- cancel progress thunk (encode side) ---------- */

/* B1 fix: the vtable MUST be the first member of BzmrProgress, because the
 * SDK hands the callback back the same pointer we pass to Lzma2Enc_Encode2
 * and Bzmr_Progress casts it to BzmrProgress*. With the vtable and the cancel
 * pointer in two separate structs (the old wiring), the cast read the
 * callback's own function pointer as the cancel flag -> every non-NULL
 * cancel encoded as CANCELLED. */
typedef struct { ICompressProgress vt; volatile int *cancel; } BzmrProgress;

static SRes Bzmr_Progress(const ICompressProgress *pp, UInt64 inSize, UInt64 outSize)
{
    BzmrProgress *p = (BzmrProgress *)pp;
    (void)inSize; (void)outSize;
    if (p->cancel && *(p->cancel))
        return SZ_ERROR_PROGRESS;
    return SZ_OK;
}

/* ---------- presets (mirror src/pandaco.c kPresets) ---------- */

static const struct { uint32_t dict; int algo; uint32_t fb; } kBzmrPresets[10] = {
    { 1u << 16, 0,   8 },  /* -0 */
    { 1u << 18, 0,  32 },  /* -1 */
    { 1u << 20, 0,  32 },  /* -2 */
    { 1u << 21, 1,  32 },  /* -3 */
    { 1u << 22, 1,  32 },  /* -4 */
    { 1u << 22, 1,  64 },  /* -5 */
    { 1u << 23, 1,  64 },  /* -6 (default) */
    { 1u << 24, 1, 128 },  /* -7 */
    { 1u << 25, 1, 273 },  /* -8 */
    { 1u << 26, 1, 273 },  /* -9 */
};

/* ---------- encoder option resolution ---------- */

typedef struct {
    uint32_t dict, lc, lp, pb, fb, delta;
    int algo;
    uint32_t crc64;
    uint64_t memlimit;
    volatile int *cancel;
} BzmrEncParams;

static int bzmr_is_pow2(size_t v) { return v != 0 && (v & (v - 1)) == 0; }

static void bzmr_enc_opts_defaults(pandaco_encode_options *o)
{
    memset(o, 0, sizeof(*o));
    o->struct_size = (uint32_t)sizeof(*o);
    o->preset = 6;
    o->lc = PANDACO_DEFAULT;
    o->lp = PANDACO_DEFAULT;
    o->pb = PANDACO_DEFAULT;
    o->fb = PANDACO_DEFAULT;
}

static pandaco_status bzmr_resolve_enc(const pandaco_encode_options *opt_in,
        size_t src_len, BzmrEncParams *out)
{
    pandaco_encode_options o;
    uint32_t preset;
    size_t dict;

    if (!opt_in) {
        bzmr_enc_opts_defaults(&o);
    } else if (opt_in->struct_size == 0 ||
               opt_in->struct_size > (uint32_t)sizeof(o)) {
        o = *opt_in;
    } else {
        /* forward compat: only the first struct_size bytes are read */
        memset(&o, 0, sizeof(o));
        memcpy(&o, opt_in, opt_in->struct_size);
    }

    if (o.preset > 9)
        return PANDACO_ERROR_ARG;
    preset = o.preset;

    if (o.dict_size == 0)
        dict = kBzmrPresets[preset].dict;
    else if (o.dict_size == UINT64_MAX) {
        /* auto: next pow2 >= max(src_len, 4 KiB), capped at 1 GiB (7ZLAF rule) */
        dict = PANDACO_DICT_MIN;
        while (dict < src_len && dict < PANDACO_DICT_MAX_ENC)
            dict <<= 1;
        if (dict > PANDACO_DICT_MAX_ENC)
            dict = PANDACO_DICT_MAX_ENC;
    } else {
        dict = (size_t)o.dict_size;
        if (dict < PANDACO_DICT_MIN || dict > PANDACO_DICT_MAX_ENC ||
            !bzmr_is_pow2(dict))
            return PANDACO_ERROR_ARG;
    }

    {
        uint32_t lc = (o.lc == PANDACO_DEFAULT) ? 3 : o.lc;
        uint32_t lp = (o.lp == PANDACO_DEFAULT) ? 0 : o.lp;
        uint32_t pb = (o.pb == PANDACO_DEFAULT) ? 2 : o.pb;
        uint32_t fb = (o.fb == PANDACO_DEFAULT) ? kBzmrPresets[preset].fb : o.fb;
        if (lc > 8 || lp > 4 || pb > 4 || lc + lp > 4)
            return PANDACO_ERROR_ARG;
        if (fb < 5 || fb > 273)
            return PANDACO_ERROR_ARG;
        out->lc = lc; out->lp = lp; out->pb = pb; out->fb = fb;
    }

    out->dict = (uint32_t)dict;
    out->algo = kBzmrPresets[preset].algo;
    out->delta = o.delta_dist;
    if (out->delta > 256)
        return PANDACO_ERROR_ARG;
    out->crc64 = o.crc64 ? 1 : 0;
    out->memlimit = o.memlimit ? o.memlimit : PANDACO_DEF_MEMLIMIT;
    out->cancel = o.cancel;
    return PANDACO_OK;
}

/* ---------- CRC tables ---------- */

/* One-time table generation for the two SDK CRC engines:
 *   CrcGenerateTable()   - 7zCrc CRC32, used by XzUnpacker for the stream
 *                          header, block header, index and footer checks
 *   Crc64GenerateTable() - XzCrc64 CRC-64/XZ, used for XZ block check
 *                          fields and the BZMR trailer
 * The SDK library never calls them (the 7-Zip host application does once
 * at startup); without this the tables are all zeros, every check fails,
 * and the XZ path reports SZ_ERROR_NO_ARCHIVE / SZ_ERROR_CRC. Both
 * generators are idempotent - they write identical values - so a benign
 * race between concurrent first-time callers cannot corrupt the tables. */
static void bzmr_crc_tables_once(void)
{
    static int ready = 0;
    if (!ready) {
        CrcGenerateTable();
        Crc64GenerateTable();
        ready = 1;
    }
}

/* ---------- encode ---------- */

pandaco_status pandaco_encode(const void *src, size_t src_len,
    void *dst, size_t *dst_cap,
    const pandaco_encode_options *opt, pandaco_stats *stats)
{
    BzmrEncParams p;
    BzmrAlloc ba;
    CLzma2EncHandle enc;
    CLzma2EncProps props;
    uint8_t *hdr;
    uint8_t *body;
    const uint8_t *in_data;
    uint8_t *work = NULL;
    uint8_t *scratch = NULL;
    BzmrProgress prog;
    ICompressProgress *prog_ptr = NULL;
    uint8_t prop_byte;
    size_t out_len, scratch_size, total;
    SRes res;
    pandaco_status st;

    /* stats is always filled, even on the early-arg paths below */
    if (stats)
        memset(stats, 0, sizeof(*stats));

    if ((!src && src_len != 0) || !dst || !dst_cap)
        return PANDACO_ERROR_ARG;

    bzmr_crc_tables_once();

    st = bzmr_resolve_enc(opt, src_len, &p);
    if (st != PANDACO_OK)
        return st;

    if (p.cancel && *p.cancel)
        return PANDACO_ERROR_CANCELLED;

    if (*dst_cap < BZMR_HDR_LEN + BZMR_TRAILER_LEN + 1)
        return PANDACO_ERROR_OUTPUTCAP;

    bzmr_alloc_init(&ba, p.memlimit);
    enc = NULL;
    in_data = (const uint8_t *)src;

    if (p.delta) {
        /* delta needs a private copy: the caller's input is not mutated
         * (CRC-64 is computed over the ORIGINAL bytes) and the budget
         * counts the copy */
        work = (uint8_t *)bzmr_alloc_alloc(&ba.vt, src_len ? src_len : 1);
        if (!work) {
            st = ba.limit_hit ? PANDACO_ERROR_MEMLIMIT : PANDACO_ERROR_INTERNAL;
            goto done;
        }
        if (src_len)
            memcpy(work, src, src_len);
        {
            Byte dstate[DELTA_STATE_SIZE];
            Delta_Init(dstate);
            Delta_Encode(dstate, p.delta, work, src_len);
        }
        in_data = work;
    }

    enc = Lzma2Enc_Create(&ba.vt, &ba.vt);
    BZMR_LOG("Create enc=%p\n", (void *)enc);
    if (!enc) {
        st = ba.limit_hit ? PANDACO_ERROR_MEMLIMIT : PANDACO_ERROR_INTERNAL;
        goto done;
    }

    Lzma2EncProps_Init(&props);
    props.lzmaProps.level = -1;              /* take the fields literally */
    props.lzmaProps.dictSize = p.dict;
    props.lzmaProps.lc = (unsigned)p.lc;
    props.lzmaProps.lp = (unsigned)p.lp;
    props.lzmaProps.pb = (unsigned)p.pb;
    props.lzmaProps.fb = (unsigned)p.fb;
    props.lzmaProps.algo = p.algo;
    props.lzmaProps.writeEndMark = 1;        /* known size, but keep the
                                                marker: unambiguous decode */
    props.blockSize = LZMA2_ENC_PROPS_BLOCK_SIZE_SOLID;
    props.numBlockThreads_Reduced = 1;
    props.numBlockThreads_Max = 1;
    props.numTotalThreads = 1;
    props.numThreadGroups = 0;

    res = Lzma2Enc_SetProps(enc, &props);
    BZMR_LOG("SetProps res=%d\n", (int)res);
    /* every field was range-checked above: PARAM here is an SDK
     * invariant break */
    if (res != SZ_OK) {
        /* every field was range-checked above: PARAM here is an SDK
         * invariant break */
        st = PANDACO_ERROR_INTERNAL;
        goto done;
    }
    prop_byte = Lzma2Enc_WriteProperties(enc);
    (void)prop_byte; /* the LZMA2 chunk carries it; the BZMR header keeps
                        lc/lp/pb separately for R8 validation */
    Lzma2Enc_SetDataSize(enc, (UInt64)src_len);

    hdr = (uint8_t *)dst;
    body = hdr + BZMR_HDR_LEN;
    /* The LZMA2 outBuf encode loop probes one subblock past the last chunk
     * and needs lzHeaderSize (5) bytes of slack beyond the real body, so an
     * exact caller cap cannot double as the encode window. Encode into a
     * scratch buffer of bound size, then place header + body + trailer into
     * the caller's buffer; the body length is deterministic, so the cap
     * check afterwards is exact. */
    scratch_size = pandaco_encode_bound(src_len, opt);
    scratch = (uint8_t *)bzmr_alloc_alloc(&ba.vt, scratch_size);
    if (!scratch) {
        st = ba.limit_hit ? PANDACO_ERROR_MEMLIMIT : PANDACO_ERROR_INTERNAL;
        goto done;
    }
    out_len = scratch_size;

    if (p.cancel) {
        /* one struct: pass &prog.vt (offset 0) so the callback's
         * (BzmrProgress *)pp cast reads the real cancel pointer */
        prog.vt.Progress = Bzmr_Progress;
        prog.cancel = p.cancel;
        prog_ptr = &prog.vt;
    }

    res = Lzma2Enc_Encode2(enc, NULL, scratch, &out_len, NULL,
                           in_data, src_len, prog_ptr);
    BZMR_LOG("Encode2 res=%d out_len=%zu limit_hit=%d peak=%llu live=%llu\n",
             (int)res, out_len, (int)ba.limit_hit,
             (unsigned long long)ba.peak, (unsigned long long)ba.live);
    if (res != SZ_OK) {
        if (res == SZ_ERROR_OUTPUT_EOF)
            st = PANDACO_ERROR_OUTPUTCAP;   /* scratch smaller than bound */
        else if (res == SZ_ERROR_PROGRESS)
            st = PANDACO_ERROR_CANCELLED;
        else if (res == SZ_ERROR_MEM)
            st = ba.limit_hit ? PANDACO_ERROR_MEMLIMIT : PANDACO_ERROR_INTERNAL;
        else
            st = PANDACO_ERROR_INTERNAL;
        goto done;
    }

    total = BZMR_HDR_LEN + out_len + (p.crc64 ? BZMR_TRAILER_LEN : 0);
    if (total > *dst_cap) {
        st = PANDACO_ERROR_OUTPUTCAP;
        goto done;
    }

    /* ---- patch the header ---- */
    hdr[0] = BZMR_MAGIC_0; hdr[1] = BZMR_MAGIC_1;
    hdr[2] = BZMR_MAGIC_2; hdr[3] = BZMR_MAGIC_3;
    hdr[4] = BZMR_VERSION_1;
    hdr[5] = (uint8_t)((p.delta ? 1u : 0u) | (p.crc64 ? 2u : 0u));
    bzmr_put_u16(hdr + 6, BZMR_HDR_LEN);
    bzmr_put_u64(hdr + 8,  (uint64_t)src_len);
    bzmr_put_u64(hdr + 16, (uint64_t)out_len);      /* pack_size = body */
    bzmr_put_u32(hdr + 24, p.dict);
    hdr[28] = (uint8_t)p.lc;
    hdr[29] = (uint8_t)p.lp;
    hdr[30] = (uint8_t)p.pb;
    bzmr_put_u16(hdr + 31, (uint16_t)(p.fb - 5));  /* 0..268, needs u16 */
    hdr[33] = (uint8_t)(p.delta ? p.delta - 1 : 0);
    hdr[34] = bzmr_crc8(hdr, BZMR_HDR_LEN - 1);

    memcpy(body, scratch, out_len);
    if (p.crc64) {
        uint64_t crc = CRC64_GET_DIGEST(
            Crc64Update(CRC64_INIT_VAL, src, src_len));
        bzmr_put_u64(hdr + BZMR_HDR_LEN + out_len, crc);
    }
    *dst_cap = total;
    st = PANDACO_OK;

done:
    if (enc)
        Lzma2Enc_Destroy(enc);
    if (scratch)
        bzmr_alloc_free(&ba.vt, scratch);
    if (work)
        bzmr_alloc_free(&ba.vt, work);
    if (stats) {
        stats->bytes_in  = src_len;
        stats->bytes_out = (st == PANDACO_OK) ? *dst_cap : 0;
        stats->mem_peak  = ba.peak;
        stats->dict_size = p.dict;
        stats->elapsed_ns = 0;
        stats->format = PANDACO_FORMAT_BZMR;
    }
    return st;
}

size_t pandaco_encode_bound(size_t src_len, const pandaco_encode_options *opt)
{
    uint64_t b;
    (void)opt; /* delta/crc64 do not change the bound materially */
    /* generous: LZMA2 chunk headers + range-coder worst case + framing */
    b = (uint64_t)BZMR_HDR_LEN + BZMR_TRAILER_LEN +
        src_len + (src_len >> 3) + 65536 + 4096;
    if (b > (uint64_t)SIZE_MAX)
        return 0;
    return (size_t)b;
}

/* ---------- decode: BZMR ---------- */

static pandaco_status bzmr_decode_bzmr(const uint8_t *src, size_t src_len,
    uint8_t *dst, size_t *dst_cap,
    uint64_t memlimit, uint64_t max_output, volatile int *cancel,
    pandaco_stats *stats)
{
    uint32_t flags, dict, lc, lp, pb, fb_stored, delta_stored;
    uint64_t unpack_size, pack_size;
    BzmrAlloc ba;
    CLzma2Dec d2;
    const uint8_t *body;
    size_t out_pos = 0, in_pos = 0;
    int done = 0;
    SRes r;
    pandaco_status st;

    /* R1 */
    if (src_len < BZMR_HDR_LEN)
        return PANDACO_ERROR_FORMAT;
    /* R2 */
    if (src[0] != BZMR_MAGIC_0 || src[1] != BZMR_MAGIC_1 ||
        src[2] != BZMR_MAGIC_2 || src[3] != BZMR_MAGIC_3)
        return PANDACO_ERROR_FORMAT;
    /* R3 */
    if (src[4] != BZMR_VERSION_1)
        return PANDACO_ERROR_FORMAT;
    /* R4 */
    flags = src[5];
    if (flags & 0xFC)
        return PANDACO_ERROR_FORMAT;
    /* R5 */
    if (bzmr_get_u16(src + 6) != BZMR_HDR_LEN)
        return PANDACO_ERROR_FORMAT;

    unpack_size  = bzmr_get_u64(src + 8);
    pack_size    = bzmr_get_u64(src + 16);
    dict         = bzmr_get_u32(src + 24);
    lc           = src[28];
    lp           = src[29];
    pb           = src[30];
    fb_stored    = bzmr_get_u16(src + 31);
    delta_stored = src[33];

    if (!(flags & 1) && delta_stored != 0)          /* flag clear => must be 0 */
        return PANDACO_ERROR_FORMAT;
    /* R6 */
    if (src[34] != bzmr_crc8(src, BZMR_HDR_LEN - 1))
        return PANDACO_ERROR_FORMAT;
    /* R7 */
    if (dict < (uint32_t)PANDACO_DICT_MIN || dict > (uint32_t)PANDACO_DICT_MAX_DEC ||
        (dict & (dict - 1)) != 0)
        return PANDACO_ERROR_FORMAT;
    /* R8 */
    if (lc > 8 || lp > 4 || pb > 4 || lc + lp > 4 || fb_stored > 268)
        return PANDACO_ERROR_FORMAT;
    /* R9 */
    if (unpack_size > max_output)
        return PANDACO_ERROR_OUTPUTCAP;
    /* R9 caller-capacity guard: the API contract (pandaco.h) makes *dst_cap
     * the destination capacity — a cap hit means OUTPUT_CAP — and the XZ
     * path honours it via out_cap = min(*dst_cap, max_output). The BZMR
     * header knows unpack_size up front, so refuse BEFORE decoding instead
     * of writing past the caller's buffer. Stats and *dst_cap write-back
     * mirror the XZ path on this error: *dst_cap untouched, bytes_out = 0,
     * bytes_in = src_len, no allocation yet (mem_peak = 0). */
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
    /* R10 */
    if ((uint64_t)dict > memlimit)
        return PANDACO_ERROR_MEMLIMIT;
    /* R11 */
    {
        uint64_t need = (uint64_t)BZMR_HDR_LEN + pack_size +
                        ((flags & 2) ? BZMR_TRAILER_LEN : 0);
        if (need > (uint64_t)SIZE_MAX || src_len < need)
            return PANDACO_ERROR_FORMAT;
    }

    if (cancel && *cancel)
        return PANDACO_ERROR_CANCELLED;

    bzmr_alloc_init(&ba, memlimit);
    Lzma2Dec_Construct(&d2);
    {
        /* Lzma2Dec_Allocate takes the DICT-SIZE prop byte, not the R8
         * (lc/lp/pb) byte: prop > 40 is UNSUPPORTED inside the SDK.
         * dict <= 2^30 always yields prop <= 36. */
        uint8_t prop_byte;
        unsigned i;
        for (i = 0; i < 40; i++) {
            uint32_t sz = (2u | (i & 1u)) << (i / 2 + 11);
            if (dict <= sz)
                break;
        }
        prop_byte = (uint8_t)i;
        r = Lzma2Dec_Allocate(&d2, prop_byte, &ba.vt);
        if (r != SZ_OK) {
            Lzma2Dec_Free(&d2, &ba.vt);
            return ba.limit_hit ? PANDACO_ERROR_MEMLIMIT
                                : PANDACO_ERROR_INTERNAL;
        }
    }
    Lzma2Dec_Init(&d2);
    body = src + BZMR_HDR_LEN;

    if (unpack_size == 0) {
        /* empty stream: the body is exactly one 0x00 end-marker chunk */
        if (pack_size != 1 || body[0] != 0x00) {
            Lzma2Dec_Free(&d2, &ba.vt);
            return PANDACO_ERROR_FORMAT;
        }
        done = 1;
        in_pos = 1;
    }

    while (!done) {
        size_t dest_len, src_avail;
        ELzmaFinishMode fm;
        ELzmaStatus lst;

        if (cancel && *cancel) {
            Lzma2Dec_Free(&d2, &ba.vt);
            st = PANDACO_ERROR_CANCELLED;
            goto bzmr_done;
        }
        dest_len = (uint64_t)unpack_size - out_pos;
        if (dest_len > BZMR_DEC_CHUNK)
            dest_len = BZMR_DEC_CHUNK;
        src_avail = (size_t)(pack_size - in_pos);
        fm = (out_pos + dest_len == (size_t)unpack_size)
           ? LZMA_FINISH_END : LZMA_FINISH_ANY;
        {
            size_t dlen = dest_len, slen = src_avail;
            r = Lzma2Dec_DecodeToBuf(&d2, dst + out_pos, &dlen,
                                     body + in_pos, &slen, fm, &lst);
            dest_len = dlen;
            in_pos += slen;
        }
        out_pos += dest_len;
        if (r != SZ_OK) {
            Lzma2Dec_Free(&d2, &ba.vt);
            st = (r == SZ_ERROR_MEM)
               ? (ba.limit_hit ? PANDACO_ERROR_MEMLIMIT
                               : PANDACO_ERROR_INTERNAL)
               : PANDACO_ERROR_FORMAT;
            goto bzmr_done;
        }
        if (lst == LZMA_STATUS_FINISHED_WITH_MARK) {
            done = 1;
        } else if (out_pos == (size_t)unpack_size) {
            /* output complete; the end marker must still follow */
            if (in_pos >= (size_t)pack_size) {
                Lzma2Dec_Free(&d2, &ba.vt);
                st = PANDACO_ERROR_FORMAT;       /* R12: truncated */
                goto bzmr_done;
            }
            {
                /* drain: consume the marker (1-byte dummy dest) */
                uint8_t dummy;
                size_t dlen = 1, slen = (size_t)(pack_size - in_pos);
                r = Lzma2Dec_DecodeToBuf(&d2, &dummy, &dlen,
                                         body + in_pos, &slen,
                                         LZMA_FINISH_END, &lst);
                in_pos += slen;
                if (r != SZ_OK || lst != LZMA_STATUS_FINISHED_WITH_MARK) {
                    Lzma2Dec_Free(&d2, &ba.vt);
                    st = PANDACO_ERROR_FORMAT;
                    goto bzmr_done;
                }
                done = 1;
            }
        }
    }

    /* R12: body consumed exactly; R13: length exact */
    if (in_pos != (size_t)pack_size || out_pos != (size_t)unpack_size) {
        Lzma2Dec_Free(&d2, &ba.vt);
        st = PANDACO_ERROR_FORMAT;
        goto bzmr_done;
    }
    Lzma2Dec_Free(&d2, &ba.vt);

    st = PANDACO_OK;

    /* delta pre-filter (in place, after LZMA2) */
    if (flags & 1) {
        Byte dstate[DELTA_STATE_SIZE];
        Delta_Init(dstate);
        Delta_Decode(dstate, (unsigned)(delta_stored + 1), dst,
                     (size_t)unpack_size);
    }

    /* R14: CRC-64 trailer */
    if (flags & 2) {
        uint64_t want = bzmr_get_u64(src + BZMR_HDR_LEN + (size_t)pack_size);
        uint64_t got = CRC64_GET_DIGEST(
            Crc64Update(CRC64_INIT_VAL, dst, (size_t)unpack_size));
        if (got != want)
            st = PANDACO_ERROR_CHECK;
    }

bzmr_done:
    *dst_cap = out_pos;            /* informational on every path */
    if (stats) {
        stats->bytes_in  = src_len;
        stats->bytes_out = (st == PANDACO_OK) ? (uint64_t)out_pos : 0;
        stats->mem_peak  = ba.peak;
        stats->dict_size = dict;
        stats->elapsed_ns = 0;
        stats->format = PANDACO_FORMAT_BZMR;
    }
    return st;
}

/* ---------- decode: XZ (legacy, decode-only) ---------- */

/* End-of-stream policy: GetExtraSize() returns the unconfirmed bytes at the
 * current unpacker position (0 in a clean position; the pad size in
 * XZ_STATE_STREAM_PADDING; the unconfirmed header bytes in
 * XZ_STATE_STREAM_HEADER after a trailing-garbage NO_ARCHIVE).
 *
 * Cap guard: the XZ path learns the unpacked size only by decoding it, so a
 * cap hit looks like truncation unless the output buffer is exactly full at
 * an unfinished stream - then the cap (not corruption) is the binding
 * constraint and OUTPUTCAP is the honest answer (public header contract). */
static pandaco_status bzmr_xz_finish(const CXzUnpacker *up, uint32_t flags,
    size_t src_pos, size_t src_len, size_t out_cap, uint64_t *confirmed)
{
    uint64_t extra = XzUnpacker_GetExtraSize(up);
    int was_finished = XzUnpacker_IsStreamWasFinished(up);
#if BZMR_XZ_DEBUG
    fprintf(stderr, "[xz_finish] extra=%llu state=%d pad=%llu pos=%llu "
        "written=%llu cap=%zu src=%zu/%zu started=%u finished=%u\n",
        (unsigned long long)extra, (int)up->state,
        (unsigned long long)up->padSize, (unsigned long long)up->pos,
        (unsigned long long)up->outDataWritten, out_cap, src_pos, src_len,
        (unsigned)up->numStartedStreams, (unsigned)up->numFinishedStreams);
#endif
    /* Cap guard. Only meaningful while NO stream has finished yet: once one
     * has, written>=cap reflects that finished stream completing, not a
     * stream being cut off by the cap. */
    if (up->numFinishedStreams == 0 && up->outDataWritten >= out_cap &&
        !was_finished)
        return PANDACO_ERROR_OUTPUTCAP;

    if (extra == 0) {
        if (was_finished) {
            if ((flags & PANDACO_DECODE_STRICT_SINGLE) &&
                up->numStartedStreams > 1)
                return PANDACO_ERROR_FORMAT;  /* concat: stop after the first */
            *confirmed = src_pos;
            return PANDACO_OK;
        }
        if (up->numStartedStreams > up->numFinishedStreams)
            return PANDACO_ERROR_FORMAT;      /* truncated mid-stream */
        if (up->numFinishedStreams > 0) {
            /* trailing garbage: a follow-up stream header that never
             * validated (NO_ARCHIVE fires before numStartedStreams++).
             * Tolerated by default; the garbage is reported through
             * stats.bytes_in. */
            if (flags & (PANDACO_DECODE_STRICT_GARBAGE |
                         PANDACO_DECODE_STRICT_SINGLE))
                return PANDACO_ERROR_FORMAT;
            *confirmed = src_pos;
            return PANDACO_OK;
        }
        return PANDACO_ERROR_FORMAT;          /* truncated first stream */
    }

    /* unconfirmed tail bytes (partially parsed header or leftover padding) */
    if (up->outDataWritten == 0 && extra >= src_len)
        return PANDACO_ERROR_FORMAT;          /* bad header at the very start */
    if (flags & (PANDACO_DECODE_STRICT_GARBAGE | PANDACO_DECODE_STRICT_SINGLE))
        return PANDACO_ERROR_FORMAT;
    *confirmed = src_pos - extra;
    return PANDACO_OK;
}

static pandaco_status bzmr_decode_xz(const uint8_t *src, size_t src_len,
    uint8_t *dst, size_t *dst_cap,
    uint64_t memlimit, uint64_t max_output, volatile int *cancel,
    uint32_t flags, pandaco_stats *stats)
{
    BzmrAlloc ba;
    CXzUnpacker up;
    size_t out_cap, src_pos = 0, written = 0;
    uint64_t confirmed;
    pandaco_status st;

    if (cancel && *cancel)
        return PANDACO_ERROR_CANCELLED;

    out_cap = (*dst_cap < max_output) ? *dst_cap : (size_t)max_output;

    bzmr_alloc_init(&ba, memlimit);
    XzUnpacker_Construct(&up, &ba.vt);
    XzUnpacker_Init(&up);
    /* No XzUnpacker_SetOutBuf: dest is passed per call instead. The unpacker's
     * own outBuf mode would bypass the budgeted allocator for the LZMA2
     * dictionary (XzDec.c XzDecMix_Init takes outBuf+written instead of the
     * allocator), which is exactly the crafted-huge-dict hole the memlimit
     * has to close. */

    st = PANDACO_OK;
    confirmed = 0;
    for (;;) {
        size_t slice, src_avail, dest_room, written_before;
        int fin;
        ECoderStatus cs;
        SRes r;

        if (up.outDataWritten >= out_cap) {
            /* output room exhausted: pending input means pending output */
            st = (src_pos < src_len)
               ? PANDACO_ERROR_OUTPUTCAP
               : bzmr_xz_finish(&up, flags, src_pos, src_len, out_cap, &confirmed);
            break;
        }
        if (cancel && *cancel) {
            st = PANDACO_ERROR_CANCELLED;
            break;
        }
        slice = src_len - src_pos;
        if (slice > BZMR_XZ_SLICE)
            slice = BZMR_XZ_SLICE;
        fin = (src_pos + slice == src_len);
        src_avail = slice;
        dest_room = out_cap - up.outDataWritten;
        written_before = up.outDataWritten;

        r = XzUnpacker_Code(&up, dst + up.outDataWritten, &dest_room,
                            src + src_pos, &src_avail, fin,
                            fin ? CODER_FINISH_END : CODER_FINISH_ANY,
                            &cs);
        src_pos += src_avail;

        if (r != SZ_OK) {
#if BZMR_XZ_DEBUG
            fprintf(stderr, "[xz_loop] r=%d cs=%d src=%zu/%zu written=%llu "
                "state=%d pad=%llu pos=%llu\n", (int)r, (int)cs, src_pos,
                src_len, (unsigned long long)up.outDataWritten,
                (int)up.state, (unsigned long long)up.padSize,
                (unsigned long long)up.pos);
#endif
            if (r == SZ_ERROR_NO_ARCHIVE)
                /* trailing garbage after a confirmed stream, or a bad
                 * header at the very start: policy decides */
                st = bzmr_xz_finish(&up, flags, src_pos, src_len, out_cap,
                    &confirmed);
            else if (r == SZ_ERROR_CRC)
                st = PANDACO_ERROR_CHECK;
            else if (r == SZ_ERROR_MEM)
                st = ba.limit_hit ? PANDACO_ERROR_MEMLIMIT
                                  : PANDACO_ERROR_INTERNAL;
            else if (up.outDataWritten >= out_cap &&
                     !XzUnpacker_IsStreamWasFinished(&up))
                /* dest filled before the stream finished (SZ_ERROR_OUTPUT_EOF
                 * or DATA): the cap, not corruption, is binding */
                st = PANDACO_ERROR_OUTPUTCAP;
            else
                st = PANDACO_ERROR_FORMAT;   /* DATA / UNSUPPORTED / EOF */
            break;
        }

        if (cs == CODER_STATUS_FINISHED_WITH_MARK) {
            st = bzmr_xz_finish(&up, flags, src_pos, src_len, out_cap,
                &confirmed);
            break;
        }
        if (cs == CODER_STATUS_NEEDS_MORE_INPUT) {
            if (!fin)
                continue;                    /* feed the next slice */
            st = bzmr_xz_finish(&up, flags, src_pos, src_len, out_cap,
                &confirmed);
            break;
        }
        /* CODER_STATUS_NOT_FINISHED: keep slicing */
        if (src_avail == 0 && up.outDataWritten == written_before) {
            /* no progress at all: stuck/corrupt */
            st = PANDACO_ERROR_FORMAT;
            break;
        }
    }

    written = up.outDataWritten;
    XzUnpacker_Free(&up);
#if BZMR_XZ_DEBUG
    fprintf(stderr, "[xz_end] st=%s confirmed=%llu written=%llu cap=%zu\n",
        pandaco_status_string(st), (unsigned long long)confirmed,
        (unsigned long long)written, out_cap);
#endif

    if (stats) {
        stats->bytes_in  = (st == PANDACO_OK) ? confirmed : src_len;
        stats->bytes_out = (st == PANDACO_OK) ? written : 0;
        stats->mem_peak  = ba.peak;
        stats->dict_size = 0;               /* per-block, not stream-wide */
        stats->elapsed_ns = 0;
        stats->format = PANDACO_FORMAT_XZ;
    }
    if (st == PANDACO_OK)
        *dst_cap = written;
    return st;
}

/* ---------- decode: dispatcher ---------- */

pandaco_status pandaco_decode(const void *src, size_t src_len,
    void *dst, size_t *dst_cap,
    const pandaco_decode_options *opt, pandaco_stats *stats)
{
    pandaco_decode_options o;
    pandaco_format fmt;

    /* stats is always filled: every early-return path below leaves it
     * zeroed (format defaults to BZMR) and the path functions overwrite
     * what they know */
    if (stats)
        memset(stats, 0, sizeof(*stats));

    if ((!src && src_len != 0) || !dst || !dst_cap)
        return PANDACO_ERROR_ARG;

    if (!opt) {
        memset(&o, 0, sizeof(o));
        o.struct_size = (uint32_t)sizeof(o);
    } else if (opt->struct_size == 0 ||
               opt->struct_size > (uint32_t)sizeof(o)) {
        o = *opt;
    } else {
        memset(&o, 0, sizeof(o));
        memcpy(&o, opt, opt->struct_size);
    }

    o.memlimit   = o.memlimit ? o.memlimit : PANDACO_DEF_MEMLIMIT;
    o.max_output = o.max_output ? o.max_output : PANDACO_DEF_MAX_OUTPUT;
    if (o.memlimit > (uint64_t)SIZE_MAX || o.max_output > (uint64_t)SIZE_MAX)
        return PANDACO_ERROR_ARG;

    bzmr_crc_tables_once();

    fmt = pandaco_detect_format(src, src_len);
    if (fmt == PANDACO_FORMAT_BZMR)
        return bzmr_decode_bzmr((const uint8_t *)src, src_len,
            (uint8_t *)dst, dst_cap, o.memlimit, o.max_output, o.cancel,
            stats);
    if (fmt == PANDACO_FORMAT_XZ)
        return bzmr_decode_xz((const uint8_t *)src, src_len,
            (uint8_t *)dst, dst_cap, o.memlimit, o.max_output, o.cancel,
            o.flags, stats);
    if (stats)
        stats->format = PANDACO_FORMAT_UNKNOWN;
    return PANDACO_ERROR_FORMAT;
}