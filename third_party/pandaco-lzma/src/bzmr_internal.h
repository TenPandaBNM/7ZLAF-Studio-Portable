/* bzmr_internal.h - libbamboozmr internal shared definitions.
 *
 * Budgeted ISzAlloc (bzmr_alloc.c) and small helpers used by bamboo.c.
 * Not part of the public API.
 *
 * Copyright (c) 2026 Benjamin Nicholas Miller (PandaCo). MIT licence.
 */
#ifndef BZMR_INTERNAL_H
#define BZMR_INTERNAL_H

#include <stddef.h>
#include <stdint.h>
#include "7zTypes.h"

/* ---- BZMR stream constants (docs/BZMR-STREAM.md) ----
 * Header v1: 35 bytes. fb occupies bytes 31..32 (u16, fb-5, max 268),
 * delta_dist-1 byte 33, hdr_crc byte 34 over bytes [0,34). */
#define BZMR_HDR_LEN      35
#define BZMR_TRAILER_LEN   8
#define BZMR_MAGIC_0      'B'
#define BZMR_MAGIC_1      'Z'
#define BZMR_MAGIC_2      'M'
#define BZMR_MAGIC_3      'R'
#define BZMR_VERSION_1     1
#define BZMR_DEC_CHUNK  (64 << 10)   /* decode output chunk */
#define BZMR_XZ_SLICE   (1 << 20)    /* XZ path input slice (cancel cadence) */

/* ---- budgeted allocator ----
 * ISzAlloc wrapper counting user bytes against a limit. Allocation layout:
 *   [ uint64 user_size ][ uint64 pad ][ user data ... ]
 * The 16-byte overhead is NOT counted against the budget; peak tracks the
 * high-water mark of counted bytes. A refusal (size > limit - live) sets
 * limit_hit and returns NULL, letting the caller map SZ_ERROR_MEM to
 * PANDACO_ERROR_MEMLIMIT instead of INTERNAL.
 */
typedef struct {
    ISzAlloc vt;
    uint64_t limit;
    uint64_t live;
    uint64_t peak;
    int      limit_hit;
} BzmrAlloc;

void bzmr_alloc_init(BzmrAlloc *a, uint64_t limit);
void *bzmr_alloc_alloc(const ISzAlloc *pp, size_t size);
void  bzmr_alloc_free(const ISzAlloc *pp, void *address);

/* ---- CRC-8 (poly 0x07, init 0x00, MSB-first, no reflect, xorout 0) ---- */
uint8_t bzmr_crc8(const uint8_t *p, size_t n);

/* ---- big-endian field helpers (BZMR header/trailer are BE) ---- */
void     bzmr_put_u16(uint8_t *p, uint16_t v);
uint16_t bzmr_get_u16(const uint8_t *p);
void     bzmr_put_u32(uint8_t *p, uint32_t v);
uint32_t bzmr_get_u32(const uint8_t *p);
void     bzmr_put_u64(uint8_t *p, uint64_t v);
uint64_t bzmr_get_u64(const uint8_t *p);

#endif /* BZMR_INTERNAL_H */