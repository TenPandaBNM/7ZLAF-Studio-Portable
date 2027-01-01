/* bzmr_alloc.c - budgeted ISzAlloc for libbamboozmr.
 *
 * Every SDK allocation on the encode/decode paths is routed through one of
 * these so a per-call memlimit is enforceable and observable (live/peak),
 * and a budget refusal is distinguishable from OS-level OOM (limit_hit).
 * See docs/FULL-USABILITY-CHECKLIST.md section 4 and BZMR-STREAM.md section 12.
 *
 * Copyright (c) 2026 Benjamin Nicholas Miller (PandaCo). MIT licence.
 */
#include "bzmr_internal.h"
#include <stdlib.h>

void bzmr_alloc_init(BzmrAlloc *a, uint64_t limit)
{
    a->vt.Alloc = bzmr_alloc_alloc;
    a->vt.Free  = bzmr_alloc_free;
    a->limit = limit;
    a->live  = 0;
    a->peak  = 0;
    a->limit_hit = 0;
}

void *bzmr_alloc_alloc(const ISzAlloc *pp, size_t size)
{
    BzmrAlloc *a = (BzmrAlloc *)pp;
    unsigned char *base;
    if (size > a->limit - a->live) {   /* overflow-safe: live <= limit always */
        a->limit_hit = 1;
        return NULL;
    }
    base = (unsigned char *)malloc(size + 16);
    if (!base)
        return NULL;                   /* genuine OOM: limit_hit stays clear */
    a->live += size;
    if (a->live > a->peak)
        a->peak = a->live;
    ((uint64_t *)base)[0] = (uint64_t)size;
    ((uint64_t *)base)[1] = 0;
    return base + 16;                  /* 16-byte aligned on every target */
}

void bzmr_alloc_free(const ISzAlloc *pp, void *address)
{
    BzmrAlloc *a = (BzmrAlloc *)pp;
    unsigned char *base;
    uint64_t size;
    if (!address)
        return;
    base = (unsigned char *)address - 16;
    size = ((uint64_t *)base)[0];
    if (size <= a->live)
        a->live -= size;
    free(base);
}