/* The last step of the sound's way out: from the game's queue to the sound
 * server, which plays it.
 *
 * SDL asked the server for 1024 samples and got a reserve of 16 ms, refilled
 * every 5.33 ms by a thread of libpulse's own (PulseMainloop) at the priority
 * of everything else. With all four cores busy that thread waits for one a
 * quarter of its time. The server then played silence, the game's queue grew
 * by as much, and at 181 ms the whole queue was thrown away: that is what
 * "dropped" and "starved" in the [APU] line count, one with the other. Speech
 * stuttered (22 December). In room 1301 the server went without sound for
 * 11 ms of every second; in the room's cut scene the queue was thrown away
 * three to five times in ten seconds.
 *
 * 4096 samples get a reserve of 63 ms, refilled every 20 ms. Nothing is lost,
 * and the threads that carry the sound take 5% of a core instead of 16. The
 * sound comes 47 ms later than before; the picture is about three frames
 * behind the game itself, so they stay together.
 *
 * SDL_AUDIO_DEVICE_SAMPLE_FRAMES in the environment replaces the 4096. */
#pragma once
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/resource.h>

#define SANDS_AUDIO_RESERVE "4096"

int sands_audio_nice(void);   /* audio_thread.h */

/* The id of this process's thread `name`, or 0. */
static int sands_thread_named(const char *name)
{
    DIR *d = opendir("/proc/self/task");
    int found = 0;
    for (struct dirent *e; d && !found && (e = readdir(d));) {
        char path[64], comm[32] = "";
        int tid = atoi(e->d_name);
        FILE *f;
        if (tid <= 0) continue;
        snprintf(path, sizeof path, "/proc/self/task/%d/comm", tid);
        if (!(f = fopen(path, "r"))) continue;
        if (fgets(comm, sizeof comm, f)) comm[strcspn(comm, "\n")] = 0;
        fclose(f);
        if (!strcmp(comm, name)) found = tid;
    }
    if (d) closedir(d);
    return found;
}

/* Once the device is open: the thread that carries the sound to the server is
 * as urgent as the ones that make it. */
static void sands_audio_carrier_first(void)
{
    int tid = sands_thread_named("PulseMainloop"), nice = sands_audio_nice();
    if (tid && nice && !setpriority(PRIO_PROCESS, (id_t)tid, nice))
        fprintf(stderr, "[AUDIO] sound server thread %d: nice %d\n", tid, nice);
}
