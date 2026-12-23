/* The film overlay picks fresh pictures only (fb_present.c, overlay_latch).
 *
 * The film that plays while 0101_Entree loads alternates UpdateOverlay
 * between two YUY2 surfaces, but under the load one of them is often not
 * rewritten in time: it still holds the picture it had when it was last
 * shown, older than the other surface's. Showing it stepped the film back
 * and forth several times a second (16 December 2026, surfaces dumped at
 * 0x005B4040 and 0x00620240). A surface that has not changed since the
 * overlay last left it is not shown again; the overlay stays on the
 * picture it has. A sampled sum tells changed from unchanged, which also
 * spares converting an unchanged picture on every window frame. */
#ifndef SANDS_OVERLAY_H
#define SANDS_OVERLAY_H

#include <stdint.h>
#include <stddef.h>

enum { SANDS_OVL_SEEN = 4 };

typedef struct {
    uint32_t addr, sum;
} SandsOvlSeen;

typedef struct {
    uint32_t shown, shown_sum;          /* the latched surface, 0 for none */
    SandsOvlSeen seen[SANDS_OVL_SEEN];  /* surfaces left, with their sum then */
    unsigned next;
} SandsOvl;

/* Every 8th row, every 16th byte of the w x h YUY2 picture at src. */
static inline uint32_t sands_ovl_sum(const uint8_t *src, uint32_t w, uint32_t h, uint32_t pitch)
{
    uint32_t sum = 0, x, y;
    for (y = 0; y < h; y += 8)
        for (x = 0; x + 4 <= w * 2; x += 16)
            sum = sum * 31u + *(const uint32_t *)(src + (size_t)y * pitch + x);
    return sum;
}

/* 1: keep the picture already latched. can_keep: one is latched and has
 * this size. Otherwise addr becomes the latched surface. */
static inline int sands_ovl_keep(SandsOvl *o, uint32_t addr, uint32_t sum, int can_keep)
{
    unsigned i;
    if (can_keep && o->shown) {
        if (addr == o->shown && sum == o->shown_sum) return 1;
        if (addr != o->shown) {
            for (i = 0; i < SANDS_OVL_SEEN && o->seen[i].addr != addr; i++) {}
            if (i < SANDS_OVL_SEEN && o->seen[i].sum == sum) return 1;
        }
    }
    if (o->shown && addr != o->shown) {
        for (i = 0; i < SANDS_OVL_SEEN && o->seen[i].addr != o->shown; i++) {}
        if (i == SANDS_OVL_SEEN) i = o->next++ % SANDS_OVL_SEEN;
        o->seen[i].addr = o->shown;
        o->seen[i].sum = o->shown_sum;
    }
    o->shown = addr;
    o->shown_sum = sum;
    return 0;
}

/* The overlay went off: the next film starts from nothing. */
static inline void sands_ovl_forget(SandsOvl *o)
{
    *o = (SandsOvl){0};
}

#endif
