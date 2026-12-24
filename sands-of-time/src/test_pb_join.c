/* pb_join.h: joined strips are the renderer's own triangles, one after another. */
#include "pb_join.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* The renderer's switch (ng_draw_program_batch), as places in the primitive. */
static uint32_t renderer(uint32_t *out, uint32_t prim, uint32_t n)
{
    uint32_t ni = 0, i;
#define T(x, y, z) (out[ni] = (x), out[ni + 1] = (y), out[ni + 2] = (z), ni += 3)
    switch (prim) {
    case 5: for (i = 0; i + 2 < n; i += 3) T(i, i + 1, i + 2); break;
    case 6: for (i = 0; i + 2 < n; i++) { if (i & 1) T(i + 1, i, i + 2); else T(i, i + 1, i + 2); } break;
    case 7: case 10: for (i = 1; i + 1 < n; i++) T(0, i, i + 1); break;
    case 8: for (i = 0; i + 3 < n; i += 4) { T(i, i + 1, i + 2); T(i, i + 2, i + 3); } break;
    default: for (i = 0; i + 3 < n; i += 2) { T(i, i + 1, i + 3); T(i, i + 3, i + 2); } break;
    }
#undef T
    return ni;
}

int main(void)
{
    static uint16_t v[4096], got[4096 * 3];
    static uint32_t want[4096 * 3];
    unsigned dropped = 0, kept = 0;
    srand(23);
    for (int round = 0; round < 20000; round++) {
        static const uint32_t prims[] = {5, 6, 6, 6, 7, 8, 9, 10};
        const uint32_t prim = prims[rand() % 8], n = (uint32_t)rand() % (round % 50 ? 40 : 4096);
        const uint32_t names = round & 1 ? 6 : 5000;                /* often or rarely the same vertex twice */
        for (uint32_t i = 0; i < n; i++) v[i] = (uint16_t)(rand() % names);
        memset(got, 0xA5, sizeof got);
        const uint32_t most = sands_join_count(prim, n), k = sands_join_fill(got, prim, v, n), all = renderer(want, prim, n);
        uint32_t at = 0;
        assert(most == all && k <= most && k % 3 == 0);
        for (uint32_t i = 0; i < all; i += 3) {
            const uint16_t a = v[want[i]], b = v[want[i + 1]], c = v[want[i + 2]];
            if (a == b || b == c || a == c) { dropped++; continue; }
            assert(got[at] == a && got[at + 1] == b && got[at + 2] == c);
            at += 3; kept++;
        }
        assert(at == k);
        for (uint32_t i = k; i < k + 8 && i < 4096 * 3; i++) assert(got[i] == 0xA5A5);
    }
    for (uint32_t prim = 0; prim < 12; prim++)
        for (uint32_t n = 0; n < 5; n++)
            assert((sands_join_count(prim, n) != 0) == (((prim == 5 || prim == 6 || prim == 7 || prim == 10) && n >= 3) ||
                                                        ((prim == 8 || prim == 9) && n >= 4)));
    assert(dropped > 10000 && kept > 10000);
    puts("pb_join: ok");
    return 0;
}
