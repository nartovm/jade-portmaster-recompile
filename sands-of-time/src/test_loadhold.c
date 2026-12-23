#include <assert.h>
#include "loadhold.h"

int main(void)
{
    SandsHold h = {0};
    assert(!sands_hold_keep(&h, 5, 100));
    sands_hold_begin(&h, 1, 10, 1000);
    assert(sands_hold_keep(&h, 10, 1000));      /* repaints before any flip */
    assert(sands_hold_keep(&h, 11, 1150));      /* the first frame of the scene */
    assert(!sands_hold_keep(&h, 12, 1200));     /* the second one is shown */
    assert(!sands_hold_keep(&h, 10, 2000));     /* no flip at all: a second at most */
    sands_hold_begin(&h, 2, 0xFFFFFFFFu, 0xFFFFFFF0u);      /* both counters wrap */
    assert(sands_hold_keep(&h, 1, 100) && !sands_hold_keep(&h, 2, 100) && !sands_hold_keep(&h, 1, 1000));
    sands_hold_begin(&h, SANDS_HOLD_FRAMES, 10, 1000);      /* the save 01_111: two wrong frames */
    assert(sands_hold_keep(&h, 12, 1300) && !sands_hold_keep(&h, 14, 1400));
    sands_hold_begin(&h, 0, 10, 1000);          /* switched off */
    assert(!sands_hold_keep(&h, 10, 1000));
    assert(sands_hold_movie("Loading0.int") && sands_hold_movie("loading3.int"));
    assert(!sands_hold_movie("intro.int") && !sands_hold_movie("load") && !sands_hold_movie(""));
    return 0;
}
