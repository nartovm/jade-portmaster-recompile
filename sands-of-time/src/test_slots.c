#define _GNU_SOURCE
#include <assert.h>
#include <pthread.h>
#include <stdio.h>
#include <string.h>
#include "slots.h"

/* The title's side takes slots and hands them over in order; the executor
 * checks and returns them. A slot given out twice shows in its owner. */
enum { COUNT = 512, WORDS = 16, QUEUE = 4096, ROUNDS = 3000000 };
static SandsSlots s;
static _Alignas(64) uint32_t slot[COUNT][WORDS];
static uint32_t owner[COUNT];
static struct { _Alignas(64) uint32_t at[QUEUE]; _Alignas(64) uint32_t put, get; } queue[2];
static uint32_t refused[2];

static uint32_t take(void) { return sands_slot_take(&s, slot, sizeof slot[0], COUNT); }
static void give(uint32_t t) { sands_slot_give(&s, slot, sizeof slot[0], t); }

static void *title(void *arg)
{
    uint32_t me = (uint32_t)(uintptr_t)arg, n = 0;
    while (n < ROUNDS) {
        uint32_t t = take(), was = 0;
        if (t == SANDS_SLOTS_NONE) { refused[me]++; sched_yield(); continue; }
        assert(t < COUNT && __atomic_compare_exchange_n(&owner[t], &was, me + 1, 0, __ATOMIC_RELAXED, __ATOMIC_RELAXED));
        for (unsigned i = 0; i < WORDS; i++) slot[t][i] = n + i + me;
        while (queue[me].put - __atomic_load_n(&queue[me].get, __ATOMIC_ACQUIRE) == QUEUE) sched_yield();
        queue[me].at[queue[me].put % QUEUE] = t;
        __atomic_store_n(&queue[me].put, queue[me].put + 1, __ATOMIC_RELEASE);
        n++;
    }
    return NULL;
}

static void basic(void)
{
    uint32_t t, seen[COUNT] = {0};
    memset(&s, 0, sizeof s);
    for (unsigned i = 0; i < COUNT; i++) { t = take(); assert(t == i); }
    assert(take() == SANDS_SLOTS_NONE && take() == SANDS_SLOTS_NONE);
    /* Returned in batches, the last one first. */
    for (unsigned i = 0; i < SANDS_SLOTS_BATCH - 1; i++) give(i);
    assert(take() == SANDS_SLOTS_NONE);
    give(SANDS_SLOTS_BATCH - 1);
    for (unsigned i = SANDS_SLOTS_BATCH; i--;) { t = take(); assert(t == i); }
    assert(take() == SANDS_SLOTS_NONE);
    for (unsigned i = 0; i < COUNT; i++) give(COUNT - 1 - i);
    for (unsigned i = 0; i < COUNT; i++) { t = take(); assert(t < COUNT && !seen[t]++); }
    assert(take() == SANDS_SLOTS_NONE);
    /* A small number in use stays among the same few slots. */
    memset(&s, 0, sizeof s);
    for (unsigned i = 0; i < 100000; i++) { t = take(); assert(t < 2 * SANDS_SLOTS_BATCH); give(t); }
}

static void race(uint32_t titles)
{
    pthread_t p[2];
    uint32_t n[2] = {0, 0};
    memset(&s, 0, sizeof s); memset(owner, 0, sizeof owner); memset(queue, 0, sizeof queue);
    refused[0] = refused[1] = 0;
    for (uint32_t i = 0; i < titles; i++) pthread_create(&p[i], NULL, title, (void *)(uintptr_t)i);
    while (n[0] + n[1] < titles * ROUNDS)
        for (uint32_t me = 0; me < titles; me++) {
            uint32_t t;
            if (n[me] == __atomic_load_n(&queue[me].put, __ATOMIC_ACQUIRE)) continue;
            t = queue[me].at[n[me] % QUEUE];
            assert(owner[t] == me + 1);
            for (unsigned i = 0; i < WORDS; i++) assert(slot[t][i] == n[me] + i + me);
            __atomic_store_n(&owner[t], 0, __ATOMIC_RELAXED);
            give(t);
            __atomic_store_n(&queue[me].get, ++n[me], __ATOMIC_RELEASE);
        }
    for (uint32_t i = 0; i < titles; i++) pthread_join(p[i], NULL);
    printf("%u taking: %u records, %u slots used, none free %u times\n", titles, titles * ROUNDS,
           s.fresh < COUNT ? s.fresh : COUNT, refused[0] + refused[1]);
}

int main(void)
{
    basic();
    race(1);
    race(2);
    puts("PASS: record slots");
    return 0;
}
