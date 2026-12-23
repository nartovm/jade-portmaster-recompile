#include <assert.h>
#include <string.h>
#include "overlay.h"

/* The 0101_Entree pattern: the film alternates surfaces A and B, and B
 * is sometimes offered again before its decoder rewrote it. */
int main(void)
{
    enum { A = 0x005B4040, B = 0x00620240 };
    SandsOvl o = {0};
    uint8_t pic[64 * 16 * 2];
    assert(!sands_ovl_keep(&o, A, 1, 0));   /* first picture */
    assert(sands_ovl_keep(&o, A, 1, 1));    /* unchanged: no conversion */
    assert(!sands_ovl_keep(&o, B, 10, 1));  /* new surface */
    assert(!sands_ovl_keep(&o, A, 2, 1));   /* A rewritten */
    assert(sands_ovl_keep(&o, B, 10, 1));   /* B as it was: an older picture */
    assert(sands_ovl_keep(&o, B, 10, 1));
    assert(!sands_ovl_keep(&o, B, 11, 1));  /* B rewritten at last */
    assert(sands_ovl_keep(&o, A, 2, 1));    /* now A is the old one */
    assert(!sands_ovl_keep(&o, B, 12, 1));  /* B rewritten while shown */
    assert(!sands_ovl_keep(&o, A, 3, 1));
    assert(!sands_ovl_keep(&o, A, 3, 0));   /* nothing latched: convert */
    sands_ovl_forget(&o);
    assert(!sands_ovl_keep(&o, B, 12, 1));  /* a new film starts afresh */
    memset(pic, 0x10, sizeof pic);
    uint32_t s = sands_ovl_sum(pic, 64, 16, 128);
    pic[8 * 128 + 16] = 0x11;               /* a sampled byte */
    assert(sands_ovl_sum(pic, 64, 16, 128) != s);
    return 0;
}
