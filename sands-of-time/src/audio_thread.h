// The two sound threads: the APU frame thread, which computes 5.33 ms of sound
// at a time, and the game's own mixer thread, which feeds it speech and music.
//
// On the console both ran at the priority of everything else. While pipelines
// were built in the background the frame thread fell 85 ms behind about eight
// times a minute, and speech stuttered (22 December). The original kernel
// honours the mixer's request for a raised priority; now this one does too.
//
// SANDS_AUDIO_NICE=0 keeps the old priorities, any other value replaces -15.
// SANDS_AUDIO_RT=1..99 gives the frame thread that real-time priority instead.
#pragma once
#include <errno.h>
#include <fcntl.h>
#include <sched.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/resource.h>
#include <unistd.h>

int sands_audio_nice(void)
{
    const char *e = getenv("SANDS_AUDIO_NICE");
    int nice = e && *e ? atoi(e) : -15;
    return nice < -20 ? -20 : nice > 0 ? 0 : nice;
}

// The game set the priority of its thread `tid`. Only a raised one is applied:
// it asks for that once, for its mixer.
void sands_thread_priority(int tid, int priority)
{
    int nice = sands_audio_nice();
    if (priority <= 0 || tid <= 0 || nice == 0) return;
    if (setpriority(PRIO_PROCESS, (id_t)tid, nice) != 0)
        fprintf(stderr, "[AUDIO] mixer thread %d stays at normal priority: %s\n", tid, strerror(errno));
    else
        fprintf(stderr, "[AUDIO] mixer thread %d: nice %d\n", tid, nice);
}

// On the frame thread, before its first block.
void sands_audio_thread_start(void)
{
    const char *e = getenv("SANDS_AUDIO_RT");
    int rt = e ? atoi(e) : 0, nice = sands_audio_nice();
    struct sched_param p = { .sched_priority = rt };
    if (rt > 0 && rt < 100 && sched_setscheduler(0, SCHED_RR | SCHED_RESET_ON_FORK, &p) == 0) {
        fprintf(stderr, "[AUDIO] frame thread: real-time priority %d\n", rt);
        return;
    }
    if (nice && setpriority(PRIO_PROCESS, 0, nice) != 0)
        fprintf(stderr, "[AUDIO] frame thread stays at normal priority: %s\n", strerror(errno));
    else
        fprintf(stderr, "[AUDIO] frame thread: nice %d\n", nice);
}

// The game stops the sound chip's front end for a moment each time it edits a
// list of voices, and the chip stops it when a voice ends, until the game has
// answered the interrupt. A block that met such a moment went out as 5.33 ms of
// silence, seven times in half a minute of walking (22 December): the sound
// broke off and went on where it had stopped. `stopped`: it is stopped now.
// 1: wait for it, the block comes a little later from the queue's reserve. If
// it stays stopped for 20 ms the blocks go out silent, as before.
// SANDS_AUDIO_HOLD=0 never waits.
int sands_audio_hold(int stopped, int64_t now_us)
{
    static int on = -1;
    static int64_t since = -1;
    if (on < 0) {
        const char *e = getenv("SANDS_AUDIO_HOLD");
        on = !(e && *e == '0');
    }
    if (!stopped) since = -1;
    if (!stopped || !on) return 0;
    if (since < 0) since = now_us;
    return now_us - since < 20000;
}

// The frame thread owns the sound chip while it works and lets the game's
// threads at it in between. It did so after each of a block's eight parts, by
// giving its core away: 1500 times a second, nearly always for nobody. With
// all four cores busy it got one back up to 3 ms later, so 1 ms of work took
// 20 (22 December). `waiting`: threads that want the chip now, `part`: the
// parts done so far. Once a block it is always offered, as before.
// SANDS_AUDIO_YIELD=1 offers it after every part.
int sands_audio_hand_over(int waiting, unsigned part)
{
    static int always = -1;
    if (always < 0) {
        const char *e = getenv("SANDS_AUDIO_YIELD");
        always = e && *e == '1';
    }
    return always || waiting > 0 || part % 8 == 0;
}

// Where the frame thread's time went: on a core, waiting for one, or blocked
// (a lock, or memory read back from the card or from compressed swap).
typedef struct { int64_t cpu, queue; long disk, memory; } SandsThreadTime;

static int sands_parse_schedstat(const char *s, int64_t *cpu_us, int64_t *queue_us)
{
    unsigned long long cpu, queue;
    if (sscanf(s, "%llu %llu", &cpu, &queue) != 2) return 0;
    *cpu_us = (int64_t)(cpu / 1000);
    *queue_us = (int64_t)(queue / 1000);
    return 1;
}

static void sands_thread_time(SandsThreadTime *t)
{
    static _Thread_local int fd = -2;
    char buf[96];
    struct rusage u;
    memset(t, 0, sizeof *t);
    if (fd == -2) fd = open("/proc/thread-self/schedstat", O_RDONLY | O_CLOEXEC);
    ssize_t n = fd >= 0 ? pread(fd, buf, sizeof buf - 1, 0) : 0;
    if (n > 0) {
        buf[n] = 0;
        sands_parse_schedstat(buf, &t->cpu, &t->queue);
    }
    if (getrusage(RUSAGE_THREAD, &u) == 0) {
        t->disk = u.ru_majflt;
        t->memory = u.ru_minflt;
    }
}

static struct {
    SandsThreadTime start, window;   // at the block's start; at the last report
    SandsThreadTime worst;           // spent during the longest block
    int64_t worst_us;
    int slow;                        // blocks that took longer than they last
} s_audio_time;

// The wait for real time is over, the next block's work begins.
void sands_audio_block_begin(void) { sands_thread_time(&s_audio_time.start); }

void sands_audio_block_end(int64_t us)
{
    SandsThreadTime now;
    if (us <= 5333) return;
    s_audio_time.slow++;
    if (us <= s_audio_time.worst_us) return;
    sands_thread_time(&now);
    s_audio_time.worst_us = us;
    s_audio_time.worst.cpu = now.cpu - s_audio_time.start.cpu;
    s_audio_time.worst.queue = now.queue - s_audio_time.start.queue;
    s_audio_time.worst.disk = now.disk - s_audio_time.start.disk;
    s_audio_time.worst.memory = now.memory - s_audio_time.start.memory;
}

// With the ten-second [APU] line.
void sands_audio_report(void)
{
    SandsThreadTime now;
    const SandsThreadTime *w = &s_audio_time.worst;
    sands_thread_time(&now);
    int64_t blocked = s_audio_time.worst_us - w->cpu - w->queue;
    fprintf(stderr, "[APU] frame thread: %.0f ms on a core, %.1f ms waiting for one, %ld disk and %ld memory faults;"
                    " %d slow blocks, the longest %.1f ms: %.1f on a core, %.1f waiting, %.1f blocked, %ld+%ld faults\n",
            (now.cpu - s_audio_time.window.cpu) / 1000.0, (now.queue - s_audio_time.window.queue) / 1000.0,
            now.disk - s_audio_time.window.disk, now.memory - s_audio_time.window.memory, s_audio_time.slow,
            s_audio_time.worst_us / 1000.0, w->cpu / 1000.0, w->queue / 1000.0,
            (blocked > 0 ? blocked : 0) / 1000.0, w->disk, w->memory);
    s_audio_time.window = now;
    s_audio_time.worst_us = 0;
    s_audio_time.slow = 0;
    memset(&s_audio_time.worst, 0, sizeof s_audio_time.worst);
}
