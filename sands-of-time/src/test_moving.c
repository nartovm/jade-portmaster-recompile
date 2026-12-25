/* moving.h: forty lists that change every frame, drawn from memory that three
 * frames may still read. No place is written while a frame of the last four
 * could read it, none overlaps another, and the buffer stops filling. */
#include <assert.h>
#include <stdio.h>
#include "moving.h"

enum { LISTS = 40, UNITS = 16 << 20 >> 4 };
static uint32_t read_in[UNITS];         /* the last frame + 1 that reads these 16 bytes */
static int owner[UNITS];

int main(void)
{
    static SandsPlaces p[LISTS];
    uint32_t used = 0, index_used = 0, generation = 1, filled = 0, resets = 0;
    srand(3);
    for (uint32_t frame = 0xFFFFFF00u, n = 0; n < 4000; n++, frame++) {
        for (int k = 0; k < LISTS; k++) {
            const uint32_t stride = k & 1 ? 32 : 16, vertices = (uint32_t)(200 + k * 11) * stride, indices = (uint32_t)(600 + k * 3) * 2;
            if (rand() % 8 == 0) { p[k].now.frame = frame; goto draw; }             /* unchanged: only read */
            if (!sands_place_pick(&p[k], generation, frame, vertices, indices, stride)) {
                used = (used + stride - 1) / stride * stride;
                if (used + vertices > UNITS * 16) { generation++; used = index_used = 0; resets++; memset(read_in, 0, sizeof read_in); memset(owner, 0, sizeof owner); }
            }
            const int fresh = !p[k].pick;
            const SandsPlace at = sands_place_move(&p[k], generation, frame, (SandsPlace){used, vertices, index_used, indices, 0});
            if (fresh) { used += vertices; index_used += indices; if (n >= 100) filled += vertices; }
            assert(!(at.vertex_at % stride) && at.vertex_room >= vertices && at.index_room >= indices);
            for (uint32_t u = at.vertex_at / 16; u < (at.vertex_at + vertices) / 16; u++) {
                assert(!read_in[u] || n + 1 - read_in[u] >= SANDS_PLACE_AGE);
                assert(!owner[u] || owner[u] == k + 1);
                owner[u] = k + 1;
            }
        draw:
            if (p[k].generation == generation) for (uint32_t u = p[k].now.vertex_at / 16; u < (p[k].now.vertex_at + vertices) / 16; u++) read_in[u] = n + 1;
        }
    }
    assert(!resets && filled < 1 << 20);
    printf("moving: a place is never written while a frame may read it; %u KB of new ones in 3900 frames\n", filled >> 10);
    return 0;
}
