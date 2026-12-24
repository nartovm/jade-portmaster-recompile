/* One draw for the strips of a recorded mesh.
 *
 * The title keeps its fixed meshes as recorded pushbuffers, with a Begin/End
 * pair for every triangle strip: on map 3101 209 such lists gave 1041 of the
 * 1472 draws of a frame, on 2601 154 gave 743 of 1160 (23 December). Nothing
 * stands between the strips of a mesh: state, textures and matrices are the
 * same, and still each cost the executor and the encoder a whole draw.
 *
 * The renderer turns every primitive into a list of triangles anyway
 * (ng_draw_program_batch). Here the lists of neighbours become one, with the
 * same triangles, winding and order, so every pixel is written as before; a
 * vertex that several strips share is kept and transformed once. Triangles
 * that name a vertex twice cover nothing and are left out. */
#ifndef SANDS_PB_JOIN_H
#define SANDS_PB_JOIN_H
#include <stdint.h>

enum { SANDS_JOIN_INDICES = 65535 };        /* of one draw: NV_MAX_INDICES, in threes */

/* Indices of the triangle list of a primitive (BEGIN_END's numbers), at most.
 * 0: points and lines, or too short for a triangle. */
static inline uint32_t sands_join_count(uint32_t prim, uint32_t n)
{
    switch (prim) {
    case 5: return n / 3 * 3;                               /* triangles */
    case 6: case 7: case 10: return n < 3 ? 0 : (n - 2) * 3; /* strip, fan, polygon */
    case 8: return n / 4 * 6;                               /* quads */
    case 9: return n < 4 ? 0 : (n / 2 - 1) * 6;             /* quad strip */
    default: return 0;
    }
}

/* Writes the list and returns its length. */
static inline uint32_t sands_join_fill(uint16_t *out, uint32_t prim, const uint16_t *v, uint32_t n)
{
    uint32_t k = 0, i;
#define SANDS_JOIN(x, y, z) do { const uint16_t a = v[x], b = v[y], c = v[z]; \
        if (a != b && b != c && a != c) { out[k] = a; out[k + 1] = b; out[k + 2] = c; k += 3; } } while (0)
    switch (prim) {
    case 5: for (i = 0; i + 2 < n; i += 3) SANDS_JOIN(i, i + 1, i + 2); break;
    case 6:
        for (i = 0; i + 2 < n; i++)
            if (i & 1) SANDS_JOIN(i + 1, i, i + 2);          /* keep the winding */
            else SANDS_JOIN(i, i + 1, i + 2);
        break;
    case 7: case 10: for (i = 1; i + 1 < n; i++) SANDS_JOIN(0, i, i + 1); break;
    case 8: for (i = 0; i + 3 < n; i += 4) { SANDS_JOIN(i, i + 1, i + 2); SANDS_JOIN(i, i + 2, i + 3); } break;
    case 9: for (i = 0; i + 3 < n; i += 2) { SANDS_JOIN(i, i + 1, i + 3); SANDS_JOIN(i, i + 3, i + 2); } break;
    }
#undef SANDS_JOIN
    return k;
}
#endif
