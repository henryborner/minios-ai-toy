#ifndef MINIOS_MEMMAP_NORMALIZE_H
#define MINIOS_MEMMAP_NORMALIZE_H

#include <stdint.h>

typedef struct {
    uint32_t base_lo, base_hi;
    uint32_t len_lo, len_hi;
    uint32_t type;
} memmap_entry;

static inline void mm_set_range(uint32_t *bm, uint32_t total,
                                uint32_t first, uint32_t end, int used) {
    if (first >= total) return;
    if (end > total) end = total;
    for (uint32_t p = first; p < end; p++) {
        if (used) bm[p / 32] |= (1u << (p % 32));
        else bm[p / 32] &= ~(1u << (p % 32));
    }
}

/* Build a page bitmap where 1=unavailable.  Available ranges are copied in,
   then all non-type-1 ranges are marked reserved.  Overlaps count once.
   Uses 64-bit physical addresses (PAE) with bit-shifts only (no 64-bit div). */
static inline uint32_t memmap_build(uint32_t *bm, uint32_t total_pages,
                                    uint32_t pool_start_page,
                                    const memmap_entry *e, int n) {
    uint64_t max_bytes = (uint64_t)total_pages << 12;
    uint64_t pool_bytes = (uint64_t)pool_start_page << 12;

    for (uint32_t i = 0; i < (total_pages + 31) / 32; i++)
        bm[i] = 0xFFFFFFFFu;

    for (int k = 0; k < n; k++) {
        if (e[k].type != 1)
            continue;
        uint64_t base = ((uint64_t)e[k].base_hi << 32) | e[k].base_lo;
        uint64_t len  = ((uint64_t)e[k].len_hi  << 32) | e[k].len_lo;
        if (len == 0 || base >= max_bytes)
            continue;
        uint64_t end = base + len;
        if (end < base || end > max_bytes)
            end = max_bytes;
        uint64_t pbase = base < pool_bytes ? pool_bytes : base;
        if (pbase >= end)
            continue;
        uint32_t first = (uint32_t)((pbase + 0xFFFULL) >> 12);
        uint32_t last  = (uint32_t)(end >> 12);
        if (first < last)
            mm_set_range(bm, total_pages, first, last, 0);
    }

    for (int k = 0; k < n; k++) {
        if (e[k].type == 1)
            continue;
        uint64_t base = ((uint64_t)e[k].base_hi << 32) | e[k].base_lo;
        uint64_t len  = ((uint64_t)e[k].len_hi  << 32) | e[k].len_lo;
        if (len == 0 || base >= max_bytes)
            continue;
        uint64_t end = base + len;
        if (end < base || end > max_bytes)
            end = max_bytes;
        uint32_t first = (uint32_t)(base >> 12);
        uint32_t last  = (uint32_t)((end + 0xFFFULL) >> 12);
        mm_set_range(bm, total_pages, first, last, 1);
    }

    uint32_t count = 0;
    for (uint32_t p = 0; p < total_pages; p++)
        if (!(bm[p / 32] & (1u << (p % 32))))
            count++;
    return count;
}

#endif
