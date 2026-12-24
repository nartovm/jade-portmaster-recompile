#define _GNU_SOURCE
#include "timer_wait.h"
#include <assert.h>
#include <pthread.h>
#include <stdio.h>

static SandsTimerWait w;
static _Atomic int64_t due = INT64_MAX;
static _Atomic int ran, stop, wakes;

static void *sleeper(void *arg)
{
    uint32_t seen = 0;
    int64_t left = 0;
    (void)arg;
    while (!atomic_load(&stop)) {
        sands_timer_sleep(&w, seen, left);
        seen = sands_timer_awake(&w);
        atomic_fetch_add(&wakes, 1);
        if (atomic_load(&due) <= sands_timer_now()) {
            atomic_store(&due, INT64_MAX);
            atomic_fetch_add(&ran, 1);
        }
        left = atomic_load(&due) == INT64_MAX ? SANDS_TIMER_MOST : atomic_load(&due) - sands_timer_now();
    }
    return NULL;
}
static void nap(long ns)
{
    struct timespec t = {0, ns};
    nanosleep(&t, NULL);
}

int main(void)
{
    pthread_t t;
    int64_t worst = 0, start;
    int before;

    assert(!pthread_create(&t, NULL, sleeper, NULL));
    nap(50000000);
    before = atomic_load(&wakes);
    nap(200000000);
    assert(atomic_load(&wakes) - before < 25);            /* nothing due: 16 ms at a time */
    for (int i = 0; i < 300; i++) {                       /* told at any moment, never slept over */
        const int n = atomic_load(&ran);
        nap((i * 7919) % 900000);
        start = sands_timer_now();
        atomic_store(&due, start + (i % 3) * 400000);
        sands_timer_tell(&w, start + (i % 3) * 400000);
        while (atomic_load(&ran) == n) nap(20000);
        start = sands_timer_now() - start - (i % 3) * 400000;
        if (start > worst) worst = start;
    }
    assert(worst < SANDS_TIMER_MOST / 2);
    before = atomic_load(&w.told);                        /* later than it means to wake: not told */
    nap(30000000);
    sands_timer_tell(&w, sands_timer_now() + 1000000000);
    assert(atomic_load(&w.told) == (uint32_t)before || atomic_load(&w.until) == INT64_MAX);
    atomic_store(&stop, 1);
    pthread_join(t, NULL);
    printf("timer_wait ok, worst %.2f ms\n", (double)worst / 1e6);
    return 0;
}
