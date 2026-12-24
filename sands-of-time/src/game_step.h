/* The shortest step of the game: 1/60 s. The Xbox always stepped by 1/30 s;
 * the port steps by the measured time of a frame, so the speed is right at any
 * rate, but the physics were never meant for very small steps: the PC version
 * is known to break above 60 FPS (palms and ladders the Prince sticks to,
 * crates that fly off, floors he falls through). Even a room that averages 35
 * FPS had 6-15 % of its steps shorter than 1/60 s, because the game thread
 * runs ahead of the picture. It now sleeps the rest, which also leaves the
 * core to the threads the picture waits for.
 * SANDS_MIN_STEP_US sets another length, 0 none. */
#include <stdint.h>
#include <stdlib.h>
#include <time.h>

static uint64_t sands_step_now(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint64_t)t.tv_sec * 1000000u + (uint64_t)t.tv_nsec / 1000u;
}

/* `elapsed` us of the step are over. Returns the us slept, by which the
 * caller moves the game's clock, so no time is lost between two steps. */
static uint64_t sands_step_wait(uint64_t elapsed, uint64_t least)
{
    uint64_t start, end, now;
    if (elapsed >= least) return 0;
    start = now = sands_step_now();
    end = start + least - elapsed;
    while (now < end) {
        struct timespec rest = { (time_t)((end - now) / 1000000u), (long)((end - now) % 1000000u) * 1000 };
        nanosleep(&rest, NULL);      /* a signal ends it early */
        now = sands_step_now();
    }
    return now - start;
}

static uint64_t sands_step_least(void)
{
    static uint64_t least = UINT64_MAX;
    if (least == UINT64_MAX) {
        const char *e = getenv("SANDS_MIN_STEP_US");
        least = e && *e >= '0' && *e <= '9' ? strtoull(e, NULL, 10) : 16667;
        if (least > 100000) least = 16667;
    }
    return least;
}

/* The step of this frame, us: the time since the last one, but not less than
 * the least. `now` is the title's clock and moves by what was slept here.
 * While the settings page is open (page.h) the step is the title's own
 * smallest, 1 ms, so nothing moves. While the console's screen is off the game
 * sleeps, and that time is no part of a step. */
extern int sands_settings_open(void);
extern uint64_t sands_dark_wait(void);
static uint64_t sands_step_take(uint64_t *now, uint64_t before)
{
    uint64_t elapsed = *now >= before ? *now - before : 0, slept = sands_step_wait(elapsed, sands_step_least());
    *now += slept;
    elapsed = sands_settings_open() ? 1000 : elapsed + slept;
    *now += sands_dark_wait();
    return elapsed;
}
