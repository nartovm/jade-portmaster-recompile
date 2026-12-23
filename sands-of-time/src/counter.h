#ifndef SANDS_COUNTER_H
#define SANDS_COUNTER_H

#include <stdint.h>
#include <stdio.h>

enum { COUNTER_W = 178, COUNTER_H = 24 };
typedef struct {
    uint64_t start_ns, elapsed[4];
    uint32_t intervals, frames[4], next, fps10, ms;
    int started;
} SandsCounter;

// Refresh on the first presented frame after 250 ms. Divide total frames
// by total time over the last four windows, including any long frames.
static inline int sands_tick(SandsCounter *c, uint64_t now)
{
    if (!c->started) {
        c->started = 1;
        c->start_ns = now;
        return 1;
    }
    uint64_t ns = now - c->start_ns;
    c->intervals++;
    if (ns < 250000000ull) return 0;
    c->elapsed[c->next] = ns;
    c->frames[c->next] = c->intervals;
    c->next = (c->next + 1) % 4;
    uint64_t total = 0, frames = 0;
    for (unsigned i = 0; i < 4; ++i) {
        total += c->elapsed[i];
        frames += c->frames[i];
    }
    c->fps10 = (10000000000ull * frames + total / 2) / total;
    c->ms = (uint32_t)((total / frames + 500000) / 1000000);
    c->intervals = 0;
    c->start_ns = now;
    return 1;
}

// Five-column pixel font at 2x, independent of Android fonts and game assets.
static inline void sands_text(uint32_t *pixels, unsigned x, const char *s, uint32_t color)
{
    static const char alphabet[] = "0123456789.FPSms-";
    static const uint8_t rows[][7] = {
        {14,17,19,21,25,17,14}, {4,12,4,4,4,4,14}, {14,17,1,2,4,8,31},
        {30,1,1,14,1,1,30}, {2,6,10,18,31,2,2}, {31,16,16,30,1,1,30},
        {14,16,16,30,17,17,14}, {31,1,2,4,8,8,8}, {14,17,17,14,17,17,14},
        {14,17,17,15,1,1,14}, {0,0,0,0,0,6,6}, {31,16,16,30,16,16,16},
        {30,17,17,30,16,16,16}, {15,16,16,14,1,1,30},
        {0,0,26,21,21,21,21}, {0,0,15,16,14,1,30}, {0,0,0,31,0,0,0}
    };
    for (; *s && x + 10 <= COUNTER_W; s++, x += 12) {
        unsigned n = 0;
        while (alphabet[n] && alphabet[n] != *s) n++;
        if (!alphabet[n]) continue;
        for (unsigned y = 0; y < 14; y++)
            for (unsigned dx = 0; dx < 10; dx++)
                if (rows[n][y / 2] & (16u >> (dx / 2)))
                    pixels[(y + 5) * COUNTER_W + x + dx] = color;
    }
}

static inline void sands_paint(const SandsCounter *c, uint32_t *pixels)
{
    char rate[12] = "  --", time[12] = " --";
    if (c->ms) {
        unsigned f = c->fps10 < 1000 ? c->fps10 : 999;
        snprintf(rate, sizeof rate, "%2u.%u", f / 10, f % 10);
        snprintf(time, sizeof time, "%3u", c->ms < 1000 ? c->ms : 999);
    }
    for (unsigned y = 0; y < COUNTER_H; y++)
        for (unsigned x = 0; x < COUNTER_W; x++)
            pixels[y * COUNTER_W + x] = x < 3 ? 0xff63e6cb : x == 99 ? 0xff425263 : 0xff101924;
    sands_text(pixels, 9, rate, 0xff83ffe0);
    sands_text(pixels, 61, "FPS", 0xfff0f5ff);
    sands_text(pixels, 108, time, 0xfff0f5ff);
    sands_text(pixels, 149, "ms", 0xffb5c6db);
}
#endif
