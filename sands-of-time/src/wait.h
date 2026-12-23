#ifndef SANDS_WAIT_H
#define SANDS_WAIT_H

#include <limits.h>
#include <linux/futex.h>
#include <stdint.h>
#include <sys/syscall.h>
#include <time.h>
#include <unistd.h>

/* Retail BlockOnTime keeps both the wrap-aware comparison and its reload.
 * FUTEX_WAIT compares the observed word again as it queues the sleeper.
 * Always retry the guest load, even for EINTR, an alias of the semaphore
 * page, or a store from outside the instrumented publishers. */
extern unsigned sands_fence_waiters;

static inline void sands_wait_word(const volatile uint32_t *word, uint32_t seen)
{
    const struct timespec limit = {0, 1000000};
    __atomic_add_fetch(&sands_fence_waiters, 1, __ATOMIC_SEQ_CST);
    if (__atomic_load_n(word, __ATOMIC_SEQ_CST) == seen)
        syscall(SYS_futex, word, FUTEX_WAIT_PRIVATE, seen, &limit, NULL, 0);
    __atomic_sub_fetch(&sands_fence_waiters, 1, __ATOMIC_SEQ_CST);
}

static inline void sands_publish_word(volatile uint32_t *word, uint32_t value)
{
    /* Order the publication and waiter check against registration/recheck.
     * Idle scans often publish the same value again. */
    uint32_t before = __atomic_load_n(word, __ATOMIC_RELAXED);
    __atomic_store_n(word, value, __ATOMIC_SEQ_CST);
    if (before != value && __atomic_load_n(&sands_fence_waiters, __ATOMIC_SEQ_CST))
        syscall(SYS_futex, word, FUTEX_WAKE_PRIVATE, INT_MAX, NULL, NULL, 0);
}
#endif
