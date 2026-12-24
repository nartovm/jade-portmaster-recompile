/* A kept list (lists.h) beside the corners found anew in every draw: what the
 * graphics chip reads for each corner of each triangle is the same to the last
 * bit, for lists that use a whole range of the array and for those that do not. */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include "compact.h"
#include "lists.h"

static uint32_t rnd(void)
{
    static uint64_t s = 0x9E3779B97F4A7C15ull;
    s ^= s << 13; s ^= s >> 7; s ^= s << 17;
    return (uint32_t)(s >> 16);
}
enum { MOST = 3000, ARRAY = 2000 };
static uint8_t guest[(ARRAY + 70) * 64];
static uint16_t idx[MOST * 3], corner[MOST * 3], place[MOST * 3];

int main(void)
{
    static uint8_t want[MOST * 3 * 128 + 64], got[MOST * 3 * 128 + 64];
    uint32_t whole = 0, sparse = 0;
    for (uint32_t i = 0; i < sizeof guest; i++) guest[i] = (uint8_t)rnd();
    for (uint32_t round = 0; round < 3000; round++) {
        static const struct { uint32_t type, kind; } FIELD[4] = {{2, FETCH_FLOAT}, {0, FETCH_COLOR}, {5, FETCH_SHORT}, {4, FETCH_UBYTE}};
        const uint32_t lo = rnd() % 300, range = 1 + rnd() % (round % 3 ? 60 : ARRAY - 301), tris = 1 + rnd() % (round % 5 ? 300 : MOST);
        const uint32_t ninputs = 1 + rnd() % 4, step = 24 + 4 * (rnd() % 8);
        FetchPlan plan[4] = {{0}};
        uint32_t layout = SANDS_VL_MARK, unique = 0, n = tris * 3, places = 0, pitch, hi = 0;
        SandsList *l;
        for (uint32_t a = 0; a < ninputs; a++) {
            const uint32_t f = a ? rnd() % 4 : 0, size = f == 1 ? 4 : f == 3 ? 4 : 1 + rnd() % (a ? 2 : 3);
            plan[a] = (FetchPlan){.base = guest, .offset = a * 4, .stride = step, .kind = FIELD[f].kind, .size = size, .value = {1, 2, 3, 4}};
            if (a && !(rnd() % 6)) plan[a].kind = FETCH_VALUE;
            layout |= sands_vl_input(FIELD[f].type, size, plan[a].kind != FETCH_VALUE) << (3 * a);
        }
        for (uint32_t i = 0; i < n; i++) idx[i] = (uint16_t)(lo + (i < range && round % 2 ? i : rnd() % range));
        for (uint32_t i = 0; i < n; i++) {                      /* as ng_draw_program_batch finds them */
            uint32_t k = 0;
            while (k < unique && corner[k] != idx[i]) k++;
            if (k == unique) corner[unique++] = idx[i];
            if (idx[i] > hi) hi = idx[i];
            place[i] = (uint16_t)k;
        }
        for (uint32_t i = 0; i < n; i += 3) {                   /* and leaves out what shows nothing */
            const uint16_t a = place[i], b = place[i + 1], c = place[i + 2];
            if (a == b || b == c || a == c) continue;
            place[places] = a; place[places + 1] = b; place[places + 2] = c; places += 3;
        }
        pitch = sands_vl_stride(layout);
        sands_vl_bulk(want, corner, unique, hi, ninputs, plan, layout);
        l = sands_list_begin(corner, unique, n);
        assert(l);
        l = sands_list_end(l, place, places);
        assert(l->unique == unique && l->places == places && l->hi == hi);
        for (uint32_t i = 0; i < unique; i++) assert(!l->whole || l->at[i] == l->lo + i);
        whole += l->whole; sparse += !l->whole;
        memset(got + (size_t)unique * pitch, 0xA5, 64);
        sands_list_fill(got, l, ninputs, plan, layout);
        for (uint32_t i = 0; i < 64; i++) assert(got[(size_t)unique * pitch + i] == 0xA5);
        for (uint32_t i = 0; i < places; i++) {
            const uint32_t k = sands_list_places(l)[i];
            assert(k < unique && !memcmp(got + (size_t)k * pitch, want + (size_t)place[i] * pitch, pitch));
        }
        free(l);
    }
    assert(whole > 500 && sparse > 500);
    printf("lists: %u whole ranges and %u others, every corner the same\n", whole, sparse);
    return 0;
}
