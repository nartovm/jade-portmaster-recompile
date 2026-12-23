/* The slots in which the title hands small records to the executor.
 *
 * They used to come from a queue of 65536: each of some 3,800 records a frame
 * was written to the 272 bytes that had rested the longest, 18 MB in a circle
 * through a 256 KB L2 that four cores share. Here the slot returned last goes
 * out first, and a slot never used is touched only when none is free.
 *
 * Any thread may take: the upper half of `top` counts, so that a slot taken
 * and returned meanwhile is noticed. One thread returns (the executor); it
 * gathers a few first, so that the line with `top` does not change hands with
 * every record. The free slot's first word leads to the next one. */
#ifndef SANDS_SLOTS_H
#define SANDS_SLOTS_H
#include <stdint.h>

enum { SANDS_SLOTS_BATCH = 16 };
#define SANDS_SLOTS_NONE 0xFFFFFFFFu

typedef struct {
    _Alignas(64) uint64_t top;                  /* low: slot + 1, 0 = none; high: count */
    uint32_t fresh;                             /* slots never taken start here */
    _Alignas(64) uint32_t first, last, held;    /* the executor's own, not yet returned */
} SandsSlots;

static inline uint32_t *sands_slot_link(void *base, uint32_t stride, uint32_t slot)
{
    return (uint32_t *)((char *)base + (uintptr_t)slot * stride);
}

static inline uint32_t sands_slot_take(SandsSlots *s, void *base, uint32_t stride, uint32_t count)
{
    uint64_t top = __atomic_load_n(&s->top, __ATOMIC_ACQUIRE);
    while ((uint32_t)top) {
        uint32_t slot = (uint32_t)top - 1;
        uint32_t next = __atomic_load_n(sands_slot_link(base, stride, slot), __ATOMIC_RELAXED);
        if (__atomic_compare_exchange_n(&s->top, &top, (((top >> 32) + 1) << 32) | next, 1,
                                        __ATOMIC_ACQUIRE, __ATOMIC_ACQUIRE)) {
            /* The next one, most likely: its link is read before anything else. */
            if (next) {
                __builtin_prefetch(sands_slot_link(base, stride, next - 1), 1);
                if (stride > 64) __builtin_prefetch(sands_slot_link(base, stride, next - 1) + 16, 1);
            }
            return slot;
        }
    }
    if (__atomic_load_n(&s->fresh, __ATOMIC_RELAXED) >= count) return SANDS_SLOTS_NONE;
    {
        uint32_t slot = __atomic_fetch_add(&s->fresh, 1, __ATOMIC_RELAXED);
        return slot < count ? slot : SANDS_SLOTS_NONE;
    }
}

/* The slot's contents have been used; its first word is overwritten. */
static inline void sands_slot_give(SandsSlots *s, void *base, uint32_t stride, uint32_t slot)
{
    __atomic_store_n(sands_slot_link(base, stride, slot), s->first, __ATOMIC_RELAXED);
    if (!s->held) s->last = slot;
    s->first = slot + 1;
    if (++s->held >= SANDS_SLOTS_BATCH) {
        uint64_t top = __atomic_load_n(&s->top, __ATOMIC_RELAXED);
        uint32_t *link = sands_slot_link(base, stride, s->last);
        do __atomic_store_n(link, (uint32_t)top, __ATOMIC_RELAXED);
        while (!__atomic_compare_exchange_n(&s->top, &top, (((top >> 32) + 1) << 32) | s->first, 1,
                                            __ATOMIC_RELEASE, __ATOMIC_RELAXED));
        s->first = s->held = 0;
    }
}
#endif
