/* The table of a queue's images (queued.h) beside a walk of the queue: the
 * same answers after every draw, over handovers and when it is full. */
#include <assert.h>
#include <stdio.h>
#include "queued.h"

typedef struct { const void *image[10]; } Draw;
static Draw queue[1024];
static SandsQueued q;
static uint32_t rnd(void)
{
    static uint64_t s = 0x9E3779B97F4A7C15ull;
    s ^= s << 13; s ^= s >> 7; s ^= s << 17;
    return (uint32_t)(s >> 16);
}
static const void *image(uint32_t of) { return rnd() % 5 ? (const void *)(uintptr_t)(0x7F0000001000ull + 0x90ull * (rnd() % of)) : NULL; }

int main(void)
{
    uint32_t known = 0, full = 0;
    for (uint32_t round = 0; round < 400; round++) {
        const uint32_t of = round % 4 ? 1 + rnd() % 300 : 2000, draws = rnd() % 900;
        uint32_t n = 0;
        while (n < draws) {
            for (uint32_t more = rnd() % 40; more-- && n < draws; n++)
                for (uint32_t k = 0; k < 10; k++) queue[n].image[k] = n && rnd() % 3 ? queue[n - 1].image[k] : image(of);
            int room = 1;
            for (; room && q.draws < n; q.draws += (uint32_t)room)
                for (uint32_t k = 0; k < 10; k++) room &= sands_queued_image(&q, k, queue[q.draws].image[k]);
            if (!room) { full++; continue; }
            for (uint32_t t = 0; t < 8; t++) {
                const void *a = image(of);
                uint32_t use = 0;
                for (uint32_t i = 0; a && i < n; i++) for (uint32_t k = 0; k < 10; k++)
                    if (queue[i].image[k] == a) use |= k ? SANDS_QUEUED_OTHER : SANDS_QUEUED_COLOR;
                assert(sands_queued_use(&q, a) == use);
                known++;
            }
        }
        sands_queued_reset(&q);
        for (uint32_t i = 0; i < SANDS_QUEUED_SLOTS; i++) assert(!q.image[i] && !q.use[i]);
    }
    assert(known > 10000 && full > 100);
    printf("queued images: %u answers as by a walk, %u times too many\n", known, full);
    return 0;
}
