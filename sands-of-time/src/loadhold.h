/* The loading picture stays until the loaded scene has been drawn.
 *
 * The game closes its looping loading movie before the first frame of the
 * new world. That frame still has the camera where the last world left it:
 * the Prince in the dark with a piece of a room. On the Xbox it lasted one
 * 30 Hz frame; here it takes 110-170 ms, and before it the last menu frame
 * came back for a quarter of a second. So the first `frames` frames flipped
 * after the close keep the movie's last picture over them. Nothing in the
 * game waits for this. Without a flip the hold ends after a second.
 * One frame is wrong after loading the save 02_112, two after 01_111 (the
 * hall without its lamps, from another place): three are covered. */
#ifndef SANDS_LOADHOLD_H
#define SANDS_LOADHOLD_H
#include <stdint.h>

enum { SANDS_HOLD_MS = 1000, SANDS_HOLD_FRAMES = 3 };
typedef struct { volatile int on; int frames; uint32_t flips, tick; } SandsHold;

static void sands_hold_begin(SandsHold *h, int frames, uint32_t flips, uint32_t tick)
{
    h->frames = frames; h->flips = flips; h->tick = tick;
    h->on = frames > 0;
}

/* Asked while composing a frame that flips already counts. 1: keep the picture. */
static int sands_hold_keep(const SandsHold *h, uint32_t flips, uint32_t tick)
{
    return h->on && flips - h->flips <= (uint32_t)h->frames && tick - h->tick < SANDS_HOLD_MS;
}

/* "loading0.int" and its kin, not the films. */
static int sands_hold_movie(const char *name)
{
    static const char want[] = "loading";
    int i;
    for (i = 0; want[i]; i++) if ((name[i] | 32) != want[i]) return 0;
    return 1;
}
#endif
