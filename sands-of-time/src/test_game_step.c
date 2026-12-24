/* The shortest game step: nothing for a long frame, the rest of a short one,
 * the clock moved by exactly what was slept, a signal does not cut it short. */
#define _GNU_SOURCE
#include <assert.h>
#include <signal.h>
#include <stdio.h>
#include <sys/time.h>
#include "game_step.h"

static void nothing(int s) { (void)s; }
static int page;                 /* the settings page is open (page.h) */
static uint64_t dark;            /* the screen was off for so long (linux.c) */
int sands_settings_open(void) { return page; }
uint64_t sands_dark_wait(void) { return dark; }

int main(void)
{
    struct itimerval tick = { { 0, 1000 }, { 0, 1000 } };
    uint64_t from, slept, clock = 0, real;
    assert(sands_step_wait(16667, 16667) == 0 && sands_step_wait(40000, 16667) == 0);
    assert(sands_step_wait(0, 0) == 0);
    for (int i = 0; i < 2; i++) {
        from = sands_step_now();
        slept = sands_step_wait(6667, 16667);
        real = sands_step_now() - from;
        assert(slept >= 10000 && slept <= real && real < 200000);
        signal(SIGALRM, nothing);
        setitimer(ITIMER_REAL, &tick, NULL);     /* the second time under a stream of signals */
    }
    /* Ten steps of a game that needs no time: its clock agrees with the wall. */
    from = sands_step_now();
    for (int i = 0; i < 10; i++) {
        uint64_t elapsed = sands_step_now() - from - clock;
        slept = sands_step_wait(elapsed, 5000);
        assert(elapsed + slept >= 5000);
        clock += elapsed + slept;
    }
    real = sands_step_now() - from;
    assert(clock >= 50000 && clock <= real && real - clock < 5000);
    assert(sands_step_least() == 16667);
    /* A whole step: the clock takes the waits, the step not the dark, and with the page open it is 1 ms. */
    clock = 1040000;
    assert(sands_step_take(&clock, 1000000) == 40000 && clock == 1040000);
    clock = 1000000;
    slept = sands_step_take(&clock, 1000000);
    assert(slept >= 16667 && clock == 1000000 + slept);
    dark = 3600000000u;
    clock = 1040000;
    assert(sands_step_take(&clock, 1000000) == 40000 && clock == 1040000 + dark);
    dark = 0; page = 1;
    clock = 1040000;
    assert(sands_step_take(&clock, 1000000) == 1000 && clock == 1040000);
    puts("shortest game step OK");
    return 0;
}
