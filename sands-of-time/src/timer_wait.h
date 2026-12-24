#ifndef SANDS_TIMER_WAIT_H
#define SANDS_TIMER_WAIT_H

#include <linux/futex.h>
#include <stdatomic.h>
#include <stdint.h>
#include <sys/syscall.h>
#include <time.h>
#include <unistd.h>

/* The sleep of the one thread that runs timers, deferred calls and the
 * vertical blank. It used to look every millisecond whether one was due: 900
 * times a second, a twentieth of a core. Now it sleeps until the next of them,
 * and whoever adds one that is due earlier tells it.
 *
 * `told` counts what was added. The sleeper reads it before it looks at its
 * lists and sleeps only while it is the same, so nothing added in between is
 * slept over. `until` is when it means to wake; while it is awake, never. */
typedef struct {
    _Atomic uint32_t told, asleep;
    _Atomic int64_t until;
} SandsTimerWait;
enum { SANDS_TIMER_LEAST = 100000, SANDS_TIMER_MOST = 16000000 };

static inline int64_t sands_timer_now(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec * 1000000000ll + t.tv_nsec;
}
/* Any thread, after it has added something due at `due` (CLOCK_MONOTONIC, ns). */
static inline void sands_timer_tell(SandsTimerWait *w, int64_t due)
{
    if (due >= atomic_load(&w->until)) return;
    atomic_fetch_add(&w->told, 1);
    if (atomic_load(&w->asleep)) syscall(SYS_futex, &w->told, FUTEX_WAKE_PRIVATE, 1, NULL, NULL, 0);
}
/* The thread itself, before it looks at its lists. */
static inline uint32_t sands_timer_awake(SandsTimerWait *w)
{
    atomic_store(&w->until, INT64_MAX);
    return atomic_load(&w->told);
}
/* And after: nothing it saw is due before `left` ns are over. */
static inline void sands_timer_sleep(SandsTimerWait *w, uint32_t seen, int64_t left)
{
    struct timespec t = {0, left < SANDS_TIMER_LEAST ? SANDS_TIMER_LEAST : left > SANDS_TIMER_MOST ? SANDS_TIMER_MOST : left};
    atomic_store(&w->until, sands_timer_now() + t.tv_nsec);
    atomic_store(&w->asleep, 1);
    syscall(SYS_futex, &w->told, FUTEX_WAIT_PRIVATE, seen, &t, NULL, 0);
    atomic_store(&w->asleep, 0);
}
#endif
