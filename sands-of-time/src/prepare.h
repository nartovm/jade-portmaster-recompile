/* The screen shown while pipelines are prepared before the first frame: only
 * when the driver's cache does not have them (a first start, new firmware),
 * since otherwise all of them take about a second (prewarm.inc). */
#ifndef SANDS_PREPARE_SCREEN
#define SANDS_PREPARE_SCREEN
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "prepare_font.h"

enum { SANDS_PREPARE_W = 640, SANDS_PREPARE_H = 480, SANDS_PREPARE_AFTER_MS = 1500 };

static int sands_glyph(char c)
{
    for (int i = 0; i < SANDS_FONT_GLYPHS; i++) if (sands_font[i].c == c) return i;
    return -1;
}

static int sands_prepare_width(const char *s)
{
    int w = 0;
    for (; *s; s++) { int g = sands_glyph(*s); if (g >= 0) w += sands_font[g].w; }
    return w;
}

/* `level` 0..255 of white, over black. */
static void sands_prepare_text(uint32_t *px, int x, int y, const char *s, uint32_t level)
{
    for (; *s; s++) {
        int g = sands_glyph(*s), w;
        if (g < 0) continue;
        w = sands_font[g].w;
        for (int i = 0; i < w * SANDS_FONT_H; i++) {
            uint32_t at = sands_font[g].at + (uint32_t)i, a = sands_font_bits[at / 2] >> (at & 1 ? 4 : 0) & 15u;
            int u = x + i % w, v = y + i / w;
            if (!a || u < 0 || v < 0 || u >= SANDS_PREPARE_W || v >= SANDS_PREPARE_H) continue;
            a = a * level / 15;
            px[v * SANDS_PREPARE_W + u] = 0xFF000000u | a << 16 | a << 8 | a;
        }
        x += w;
    }
}

static void sands_prepare_picture(uint32_t *px, unsigned done, unsigned total)
{
    enum { X = 140, Y = 250, W = 360, H = 6 };
    char line[48];
    unsigned filled = total ? (unsigned)((uint64_t)W * (done < total ? done : total) / total) : W;
    for (int i = 0; i < SANDS_PREPARE_W * SANDS_PREPARE_H; i++) px[i] = 0xFF000000u;
    snprintf(line, sizeof line, "Preparing shaders %u / %u", done, total);
    /* Centred as for the last count, so that the words do not move. */
    char last[48];
    snprintf(last, sizeof last, "Preparing shaders %u / %u", total, total);
    sands_prepare_text(px, (SANDS_PREPARE_W - sands_prepare_width(last)) / 2, 205, line, 235);
    for (int y = Y; y < Y + H; y++)
        for (int x = X; x < X + W; x++)
            px[y * SANDS_PREPARE_W + x] = (unsigned)(x - X) < filled ? 0xFFEBEBEBu : 0xFF404040u;
    sands_prepare_text(px, (SANDS_PREPARE_W - sands_prepare_width("B: skip")) / 2, 420, "B: skip", 150);
}
#endif
