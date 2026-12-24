/* pb_state.h: the pieces of a list leave the state as its commands would. */
#include "pb_state.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { EDGE = 509 };

static uint32_t apply(uint32_t *state, const uint32_t *p, uint32_t n)
{
    uint32_t pieces = 0;
    for (const uint32_t *end = p + n; p < end; pieces++) {
        const uint32_t at = *p & 0xFFFFu, count = *p >> 16;
        assert(count && at + count <= SANDS_PB_WORDS && (at >= EDGE || at + count <= EDGE));
        memcpy(state + at, p + 1, count * 4);
        p += 1 + count;
        assert(p <= end);
    }
    return pieces;
}

int main(void)
{
    static uint32_t want[SANDS_PB_WORDS], got[SANDS_PB_WORDS], out[SANDS_PB_WORDS * 2];
    static SandsPbState run, known;
    unsigned written = 0, commands = 0, pieces = 0, empty = 0;
    srand(23);
    for (int list = 0; list < 3000; list++) {
        memset(&known, 0, sizeof known);
        for (int k = 0; k < SANDS_PB_WORDS; k++) want[k] = got[k] = (uint32_t)rand();   /* what was there before */
        for (int part = 0, parts = 1 + rand() % 8; part < parts; part++) {
            memset(&run, 0, sizeof run);
            for (int packet = 0, packets = rand() % 12; packet < packets; packet++) {
                uint32_t at = (uint32_t)rand() % SANDS_PB_WORDS, n = 1 + (uint32_t)rand() % (packet % 3 ? 2 : 48);
                for (uint32_t i = 0; i < n && at + i < SANDS_PB_WORDS; i++) {
                    const uint32_t v = rand() % 3 ? 7 : (uint32_t)rand();
                    want[at + i] = v;
                    sands_pb_set(&run, at + i, v);
                    commands++;
                }
            }
            sands_pb_news(&run, &known);
            const uint32_t n = sands_pb_pieces(&run, EDGE, NULL);
            memset(out, 0xA5, sizeof out);
            assert(n <= SANDS_PB_WORDS * 2 && sands_pb_pieces(&run, EDGE, out) == n);
            for (uint32_t i = n; i < SANDS_PB_WORDS * 2; i++) assert(out[i] == 0xA5A5A5A5u);
            pieces += apply(got, out, n);
            for (int k = 0; k < SANDS_PB_WORDS; k++) written += (unsigned)sands_pb_has(&run, (uint32_t)k);
            empty += !n;
            assert(!memcmp(want, got, sizeof want));
            /* The same part again has nothing new. */
            sands_pb_news(&run, &known);
            assert(!sands_pb_pieces(&run, EDGE, NULL));
        }
    }
    /* Neighbours across the edge are two pieces. */
    memset(&run, 0, sizeof run);
    for (uint32_t k = 0; k < SANDS_PB_WORDS; k++) sands_pb_set(&run, k, k);
    assert(sands_pb_pieces(&run, EDGE, out) == SANDS_PB_WORDS + 2 && out[0] == EDGE << 16 &&
           out[EDGE + 1] == (EDGE | (SANDS_PB_WORDS - EDGE) << 16));
    assert(written < commands && pieces < written && empty);
    puts("pb_state: ok");
    return 0;
}
