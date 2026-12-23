#define _GNU_SOURCE
#include <assert.h>
#include <sys/syscall.h>
#include <time.h>
#include <pthread.h>
#include "audio_thread.h"
#include "audio_reserve.h"

static int64_t now_us(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec * 1000000LL + t.tv_nsec / 1000;
}
static int nice_now(void)
{
    errno = 0;
    return getpriority(PRIO_PROCESS, 0);
}

static _Atomic int s_named, s_done;
static void *carrier(void *arg)
{
    (void)arg;
    pthread_setname_np(pthread_self(), "PulseMainloop");
    s_named = (int)syscall(SYS_gettid);
    while (!s_done) sched_yield();
    return NULL;
}

int main(void)
{
    int64_t cpu = 0, queue = 0, t;
    int tid = (int)syscall(SYS_gettid), before;
    struct timespec rest = { 0, 30000000 };

    assert(sands_parse_schedstat("123456789 5000000 42\n", &cpu, &queue) && cpu == 123456 && queue == 5000);
    assert(!sands_parse_schedstat("", &cpu, &queue) && !sands_parse_schedstat("12", &cpu, &queue));

    /* The range, the default, the switch. */
    unsetenv("SANDS_AUDIO_NICE"); assert(sands_audio_nice() == -15);
    setenv("SANDS_AUDIO_NICE", "0", 1); assert(sands_audio_nice() == 0);
    setenv("SANDS_AUDIO_NICE", "7", 1); assert(sands_audio_nice() == 0);
    setenv("SANDS_AUDIO_NICE", "-99", 1); assert(sands_audio_nice() == -20);

    /* Off, a normal and a lowered priority change nothing, whoever runs this. */
    before = nice_now();
    setenv("SANDS_AUDIO_NICE", "0", 1);
    sands_thread_priority(tid, 1); sands_audio_thread_start();
    setenv("SANDS_AUDIO_NICE", "-3", 1);
    sands_thread_priority(tid, 0); sands_thread_priority(tid, -2); sands_thread_priority(0, 1);
    assert(nice_now() == before);
    /* A raised one is applied, or refused without harm (no privilege). */
    sands_thread_priority(tid, 1);
    assert(nice_now() == -3 || nice_now() == before);

    /* The thread that carries the sound to the server is found by its name. */
    {
        pthread_t thread;
        assert(!sands_thread_named("PulseMainloop"));
        assert(!pthread_create(&thread, NULL, carrier, NULL));
        while (!s_named) sched_yield();
        assert(sands_thread_named("PulseMainloop") == s_named && !sands_thread_named("Pulse"));
        errno = 0;
        const int was = getpriority(PRIO_PROCESS, (id_t)s_named);
        sands_audio_carrier_first();
        const int is = getpriority(PRIO_PROCESS, (id_t)s_named);
        assert(!errno || errno == EACCES || errno == EPERM);
        assert(is == -3 || is == was);
        s_done = 1; pthread_join(thread, NULL);
    }

    /* A block that slept was blocked; one that worked was on a core. */
    sands_audio_block_begin(); t = now_us(); nanosleep(&rest, NULL); sands_audio_block_end(now_us() - t);
    assert(s_audio_time.slow == 1 && s_audio_time.worst_us >= 30000);
    assert(s_audio_time.worst_us - s_audio_time.worst.cpu - s_audio_time.worst.queue > 20000);
    sands_audio_block_begin(); t = now_us(); sands_audio_block_end(200);
    assert(s_audio_time.slow == 1);                         /* in time: not counted */
    sands_audio_report();
    assert(!s_audio_time.slow && !s_audio_time.worst_us && !s_audio_time.worst.cpu);
    sands_audio_block_begin();
    for (t = now_us(); now_us() - t < 40000;) {}
    sands_audio_block_end(now_us() - t);
    assert(s_audio_time.slow == 1 && s_audio_time.worst.cpu + s_audio_time.worst.queue > 30000);
    sands_audio_report();

    /* The front end is stopped: wait up to 20 ms, and as long the next time. */
    unsetenv("SANDS_AUDIO_HOLD");
    assert(!sands_audio_hold(0, 0));
    assert(sands_audio_hold(1, 1000) && sands_audio_hold(1, 20999));
    assert(!sands_audio_hold(1, 21000) && !sands_audio_hold(1, 900000));
    assert(!sands_audio_hold(0, 0) && sands_audio_hold(1, 900001) && !sands_audio_hold(1, 920001));
    /* The chip is offered once a block, and whenever somebody waits. */
    unsetenv("SANDS_AUDIO_YIELD");
    for (unsigned part = 1, offered = 0; part <= 64; part++) {
        offered += (unsigned)sands_audio_hand_over(0, part);
        assert(offered == part / 8 && sands_audio_hand_over(1, part));
    }
    puts("audio thread: priorities, the carrier, time accounting, the wait for the front end, the chip's turns");
    return 0;
}
