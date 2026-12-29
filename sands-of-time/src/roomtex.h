/* Only the executor reserves space. Both threads can return it. */
#ifndef SANDS_ROOMTEX_H
#define SANDS_ROOMTEX_H
#include <stdatomic.h>
#include <stdint.h>

enum { SANDS_ROOM_BYTES = 4u << 20 };

/* Delaying a release keeps the old image and the pixels that would have
 * been drained with it. Count the latter back to the previous release.
 * Allow a page per level and leave half the budget for driver padding. */
static inline uint32_t sands_room_charge(const NgTexture *c, const SandsUpload *u, uint32_t n)
{
    uint64_t bytes = 0;
    uint32_t w = c->up_w, h = c->up_h;
    for (uint32_t i = 0; i < c->up_levels; i++) {
        bytes += (uint64_t)w * h * (c->packed ? 2 : 4) + 4096;
        if (w > 1) w >>= 1;
        if (h > 1) h >>= 1;
    }
    if (c->guest.cube) bytes *= 6;
    while (n && u[n-1].pixels) {
        const SandsUpload *p = &u[--n];
        /* Small packed images still own their original BGRA allocation. */
        bytes += (uint64_t)p->w * p->h * p->layers * 4 + 4096;
    }
    return bytes <= SANDS_ROOM_BYTES ? (uint32_t)bytes : 0;
}

static inline int sands_room_take(_Atomic uint32_t *used, uint32_t charge)
{
    if (!charge || charge > SANDS_ROOM_BYTES - atomic_load_explicit(used, memory_order_relaxed)) return 0;
    atomic_fetch_add_explicit(used, charge, memory_order_relaxed);
    return 1;
}
#endif
