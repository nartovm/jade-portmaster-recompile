#define _GNU_SOURCE
#include "wait.h"
#include <assert.h>
#include <pthread.h>
#include <stdio.h>

unsigned sands_fence_waiters;
static uint32_t fence;
static unsigned waits;

static uint32_t block_on_time(uint32_t issued, uint32_t target)
{
    uint32_t seen;
    while (issued - target < issued - (seen = __atomic_load_n(&fence, __ATOMIC_ACQUIRE))) {
        sands_wait_word(&fence, seen);
        ++waits;
    }
    return seen;
}

static void *release(void *unused)
{
    (void)unused;
    while (!__atomic_load_n(&sands_fence_waiters, __ATOMIC_SEQ_CST)) sched_yield();
    sands_publish_word(&fence, UINT32_MAX);
    usleep(3000);
    sands_publish_word(&fence, 1);
    return NULL;
}

int main(void)
{
    alarm(5);
    sands_publish_word(&fence, 9);
    assert(block_on_time(12, 9) == 9 && block_on_time(12, 8) == 9 && !waits);
    sands_wait_word(&fence, 7); /* changed before wait */
    sands_wait_word(&fence, 9); /* no publisher, must time out */
    sands_publish_word(&fence, UINT32_MAX - 1);
    pthread_t writer;
    assert(!pthread_create(&writer, NULL, release, NULL));
    assert(block_on_time(3, 0) == 1);
    assert(!pthread_join(writer, NULL));
    assert(waits && !sands_fence_waiters);
    puts("BlockOnTime equality, wrap, wake and timeout OK");
}
