/* Places of its own for geometry that keeps changing. What a draw list shows is
 * kept converted in one buffer of 16 MB that is only ever filled further, and
 * starts again from nothing when it is full. A character drawn in several
 * passes is found unchanged in the later ones, so it never counted as moving
 * and took a new place each frame: in Warrior Within the buffer was full every
 * 25 frames, and then the whole scene was converted again in one frame of 100
 * ms. A list now goes back to a place it had, once no frame in flight can
 * still read it. Offset 0 is never handed out again: writing there tells the
 * uploads that the buffer starts anew. */
#ifndef SANDS_MOVING_H
#define SANDS_MOVING_H
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

enum { SANDS_PLACES = 8, SANDS_PLACE_AGE = 5 }; /* two frames in flight, one being recorded, one held back, one spare */
typedef struct { uint32_t vertex_at, vertex_room, index_at, index_room, frame; } SandsPlace;
typedef struct {
    SandsPlace now;                     /* where it is; `frame`: when it was last drawn from there */
    SandsPlace old[SANDS_PLACES];
    uint32_t generation;                /* of the buffer, 0: nothing noted */
    int pick;                           /* old[pick - 1] is to be used, 0: none */
} SandsPlaces;

/* A place left long enough ago that holds this much. */
static inline int sands_place_pick(SandsPlaces *p, uint32_t generation, uint32_t frame, uint32_t vertices, uint32_t indices, uint32_t stride)
{
    p->pick = 0;
    if (p->generation != generation) return 0;
    for (int i = 0; i < SANDS_PLACES && !p->pick; i++) {
        const SandsPlace *o = &p->old[i];
        if (o->vertex_at && o->index_at && o->vertex_room >= vertices && o->index_room >= indices &&
            !(o->vertex_at % stride) && frame - o->frame >= SANDS_PLACE_AGE) p->pick = i + 1;
    }
    return p->pick;
}

/* The list moves: to the picked place, or to `fresh`, the end of the buffer. */
static inline SandsPlace sands_place_move(SandsPlaces *p, uint32_t generation, uint32_t frame, SandsPlace fresh)
{
    SandsPlace left = p->now;
    int to = p->pick - 1;
    p->pick = 0;
    if (p->generation != generation) {              /* the buffer began anew: no place is left of it */
        memset(p, 0, sizeof *p);
        p->generation = generation;
        left.vertex_room = 0;
        to = -1;
    }
    p->now = to >= 0 ? p->old[to] : fresh;
    if (to >= 0) p->old[to].vertex_room = 0;
    if (left.vertex_room) {
        int at = -1;                                /* a free entry, or the one left first */
        for (int i = 0; i < SANDS_PLACES; i++) {
            if (!p->old[i].vertex_room) { at = i; break; }
            if (at < 0 || frame - p->old[i].frame > frame - p->old[at].frame) at = i;
        }
        p->old[at] = left;
    }
    p->now.frame = frame;
    return p->now;
}
#endif
