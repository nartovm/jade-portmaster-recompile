/* records.h: a writer and a reader two flips behind. Every record arrives as
 * it was written, whatever its size; none is overwritten before its flip. */
#include <assert.h>
#include <pthread.h>
#include <sched.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "records.h"

enum { QUEUE = 1 << 16, FLIP = -1, AHEAD = 2 };
static _Alignas(64) uint8_t memory[SANDS_RECORDS_BYTES];
static SandsRecords ring;
static struct { int64_t token; uint32_t *other; uint32_t seed; } queue[QUEUE];
static uint32_t put, got, done, flips_wanted = 3000;
static uint32_t next(uint32_t *s) { *s ^= *s << 13; *s ^= *s >> 17; *s ^= *s << 5; return *s; }

static void *reader(void *arg)
{
    uint32_t read = 0;
    (void)arg;
    for (;;) {
        while (__atomic_load_n(&put, __ATOMIC_ACQUIRE) == read) sched_yield();
        uint32_t at = read % QUEUE;
        if (queue[at].token == FLIP) {
            uint32_t n = __atomic_add_fetch(&done, 1, __ATOMIC_ACQ_REL);
            if (n == flips_wanted) return NULL;
        } else {
            uint32_t s = queue[at].seed, words = queue[at].other ? 0 : sands_records_at(&ring, (uint32_t)queue[at].token)->words;
            const uint32_t *data = queue[at].other ? queue[at].other : sands_records_at(&ring, (uint32_t)queue[at].token)->data;
            if (!queue[at].other) assert(sands_records_at(&ring, (uint32_t)queue[at].token)->prim == (s & 15));
            else words = data[0], data++;
            for (uint32_t i = 0; i < words; i++) assert(data[i] == next(&s));
            free(queue[at].other);
        }
        __atomic_store_n(&got, ++read, __ATOMIC_RELEASE);
    }
}

int main(void)
{
    pthread_t t;
    uint32_t seed = 11, issued = 0, records = 0, others = 0;
    uint64_t bytes = 0;
    ring.base = memory;
    /* Tokens and data stay apart from slots, whose tokens are below 65536. */
    assert(!pthread_create(&t, NULL, reader, NULL));
    while (issued < flips_wanted) {
        /* Now and then a frame larger than the whole ring. */
        uint32_t count = next(&seed) % (issued % 97 == 5 ? 60000 : 5000);
        for (uint32_t i = 0; i < count; i++) {
            uint32_t r = next(&seed), words = r & 0xF000 ? (r & 63) + 1 : (r & 1023) + 1, token = 0, s = r | 1, at = put % QUEUE;
            uint32_t *to = sands_records_take(&ring, s & 15, words, &done, &token);
            while (put - __atomic_load_n(&got, __ATOMIC_ACQUIRE) >= QUEUE - 1) sched_yield();
            queue[at].seed = s; queue[at].other = NULL; queue[at].token = token;
            if (to) { assert(token & SANDS_RECORDS_TOKEN); records++; bytes += words * 4; }
            else { queue[at].other = to = malloc(4 + words * 4); assert(to); *to++ = words; others++; }
            for (uint32_t k = 0; k < words; k++) to[k] = next(&s);
            __atomic_store_n(&put, put + 1, __ATOMIC_RELEASE);
        }
        while (issued - __atomic_load_n(&done, __ATOMIC_ACQUIRE) >= AHEAD) sched_yield();
        sands_records_mark(&ring, ++issued, __atomic_load_n(&done, __ATOMIC_ACQUIRE));
        while (put - __atomic_load_n(&got, __ATOMIC_ACQUIRE) >= QUEUE - 1) sched_yield();
        queue[put % QUEUE].token = FLIP; queue[put % QUEUE].other = NULL;
        __atomic_store_n(&put, put + 1, __ATOMIC_RELEASE);
    }
    pthread_join(t, NULL);
    assert(others && others < records / 4 && ring.full == others);
    /* Longer than a record may be, and no room before the first flip. */
    {
        SandsRecords r = {.base = memory};
        uint32_t zero = 0, token, n = 0;
        assert(!sands_records_take(&r, 0, SANDS_RECORDS_LONGEST + 1, &zero, &token));
        while (sands_records_take(&r, 0, 1000, &zero, &token)) n++;
        assert(n == SANDS_RECORDS_BYTES / 4008 && r.full == 1);
        for (uint32_t f = 1; f <= 40; f++) sands_records_mark(&r, f, 0);      /* the table is full after 16 */
        assert(!sands_records_take(&r, 0, 1000, &zero, &token));
        zero = 16;
        assert(sands_records_take(&r, 0, 1000, &zero, &token) && r.first == r.last);
    }
    printf("records in a ring: %u in order, %llu MB, %u that found no room\n", records, (unsigned long long)(bytes >> 20), others);
    return 0;
}
