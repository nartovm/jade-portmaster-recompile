#include <assert.h>
#include "counter.h"

int main(void)
{
    SandsCounter c = {0};
    uint32_t pixels[COUNTER_W * COUNTER_H];
    assert(sands_tick(&c, 5000000000ull));
    assert(!c.ms);
    sands_paint(&c, pixels);
    for (unsigned i = 1; i <= 16; ++i)
        assert(sands_tick(&c, 5000000000ull + 62500000ull*i) == (i % 4 == 0));
    assert(c.fps10 == 160 && c.ms == 63);
    assert(!sands_tick(&c, 6090000000ull));
    assert(sands_tick(&c, 6250000000ull));
    assert(c.fps10 == 140 && c.ms == 71);
    // One long interval replaces one of the four 250 ms windows.
    assert(sands_tick(&c, 7500000000ull));
    assert(c.fps10 == 55 && c.ms == 182);
    c = (SandsCounter){0};
    assert(sands_tick(&c, 8000000000ull));
    assert(sands_tick(&c, 11000000000ull));
    assert(c.fps10 == 3 && c.ms == 3000);
    sands_paint(&c, pixels);
    assert(pixels[0] == 0xff63e6cb);
    assert(pixels[COUNTER_W * 5 + 61] == 0xfff0f5ff);
}
