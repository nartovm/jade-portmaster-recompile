/* The port's own page of settings, drawn over the picture of any title.
 *
 * Both sticks held down (L3 + R3) for 0.7 s open it and close it, B closes it
 * too. Up and Down choose a line, Left and Right change it at once, so the
 * difference can be seen beside the page. While it is open the title sees no
 * button and its clock takes its smallest step (sands_settings_open), so nothing
 * happens to the player. A shorter press of both sticks shows or hides the
 * frame counter, as before.
 *
 * The pad is read on the title's thread, the page is painted on the one that
 * presents: what they share is atomic. */
#ifndef SANDS_PAGE_H
#define SANDS_PAGE_H
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "page_font.h"

enum { PAGE_W = 292, PAGE_ROW = 25, PAGE_TOP = 40, PAGE_ROWS = 12, PAGE_H = PAGE_TOP + PAGE_ROWS * PAGE_ROW + 32,
       PAGE_HOLD_MS = 700, PAGE_FIRST_MS = 420, PAGE_NEXT_MS = 140 };

typedef struct {
    _Atomic int open, row;
    _Atomic uint32_t changes;                /* what is painted is out of date */
    uint32_t both_since, dir_since;          /* the title's thread only */
    int both_done, dir, repeats, drain;
} SandsPage;

/* The report of a pad: 2 the digital buttons, 4.. the analog ones (A, B), 12 and 14 the left stick. */
enum { PAGE_UP = 1, PAGE_DOWN = 2, PAGE_LEFT = 4, PAGE_RIGHT = 8, PAGE_STICKS = 0xC0 };

static inline int sands_page_direction(const uint8_t *rep)
{
    int16_t x, y;
    memcpy(&x, rep + 12, 2);
    memcpy(&y, rep + 14, 2);
    if (rep[2] & 15) return rep[2] & PAGE_UP ? PAGE_UP : rep[2] & PAGE_DOWN ? PAGE_DOWN : rep[2] & PAGE_LEFT ? PAGE_LEFT : PAGE_RIGHT;
    if (y > 20000) return PAGE_UP;
    if (y < -20000) return PAGE_DOWN;
    return x < -20000 ? PAGE_LEFT : x > 20000 ? PAGE_RIGHT : 0;
}

/* Every report on its way to the title. 1 or -1: the chosen line changes by a step. */
static inline int sands_page_pad(SandsPage *p, uint8_t *rep, uint32_t ms, int rows)
{
    int open = atomic_load_explicit(&p->open, memory_order_relaxed), step = 0, dir, row;
    int both = (rep[2] & PAGE_STICKS) == PAGE_STICKS;

    if (!both) p->both_since = 0, p->both_done = 0;
    else if (!p->both_since) p->both_since = ms | 1;
    else if (!p->both_done && ms - p->both_since >= PAGE_HOLD_MS) {
        p->both_done = 1;
        open = !open;
        p->drain = 1; p->dir = 0;
        atomic_store_explicit(&p->open, open, memory_order_relaxed);
        atomic_fetch_add_explicit(&p->changes, 1, memory_order_relaxed);
    }
    dir = sands_page_direction(rep);
    if (!open && !p->drain) return 0;
    if (p->drain) {                          /* what opened or closed it is let go first */
        int held = rep[2] || dir;
        for (int i = 4; i < 12; i++) held |= rep[i] > 30;
        if (!held) p->drain = 0;
    } else if (rep[5] > 30) {
        p->drain = 1;
        atomic_store_explicit(&p->open, 0, memory_order_relaxed);
    } else if (dir != p->dir || !dir) {
        p->dir = dir; p->dir_since = ms; p->repeats = 0;
        step = dir != 0;
    } else if (ms - p->dir_since >= (uint32_t)(PAGE_FIRST_MS + p->repeats * PAGE_NEXT_MS)) {
        p->repeats++;
        step = 1;
    }
    rep[2] = 0; rep[3] = 0;                  /* the title sees an untouched pad */
    memset(rep + 4, 0, 16);
    if (!step) return 0;
    atomic_fetch_add_explicit(&p->changes, 1, memory_order_relaxed);
    if (dir == PAGE_LEFT) return -1;
    if (dir == PAGE_RIGHT) return 1;
    row = atomic_load_explicit(&p->row, memory_order_relaxed) + (dir == PAGE_DOWN ? 1 : rows - 1);
    atomic_store_explicit(&p->row, row % rows, memory_order_relaxed);
    return 0;
}

static inline int sands_page_width(const char *s)
{
    int w = 0;
    for (; *s; s++) if (*s >= 32 && *s < 127) w += page_font[*s - 32].w;
    return w;
}

static inline void sands_page_text(uint32_t *px, int x, int y, const char *s, uint32_t color)
{
    for (; *s; s++) {
        int g = *s - 32, w;
        if (g < 0 || g >= 95) continue;
        w = page_font[g].w;
        for (int i = 0; i < w * PAGE_FONT_H; i++) {
            uint32_t at = page_font[g].at + (uint32_t)i, a = page_font_bits[at / 2] >> (at & 1 ? 4 : 0) & 15u, out = 0xFF000000u;
            int u = x + i % w, v = y + i / w;
            if (!a || u < 0 || v < 0 || u >= PAGE_W || v >= PAGE_H) continue;
            for (int c = 0; c < 24; c += 8) {
                uint32_t under = px[v * PAGE_W + u] >> c & 255, over = color >> c & 255;
                out |= (under * (15 - a) + over * a) / 15 << c;
            }
            px[v * PAGE_W + u] = out;
        }
        x += w;
    }
}

/* `label` writes "Name: value" of a line. */
static inline void sands_page_paint(uint32_t *px, int chosen, int rows, void (*label)(int row, char *out, size_t size))
{
    static const char hint[] = "Left, Right: change    B: close";
    for (int i = 0; i < PAGE_W * PAGE_H; i++) px[i] = i % PAGE_W < 3 ? 0xFF63E6CBu : 0xFF101820u;
    sands_page_text(px, 16, 10, "Graphics", 0xFF63E6CBu);
    for (int r = 0; r < rows && r < PAGE_ROWS; r++) {
        int y = PAGE_TOP + r * PAGE_ROW, here = r == chosen;
        char line[96], *value;
        if (here) for (int v = y - 1; v < y + PAGE_ROW - 1; v++) for (int u = 8; u < PAGE_W - 8; u++) px[v * PAGE_W + u] = 0xFF26384Au;
        label(r, line, sizeof line);
        value = strstr(line, ": ");
        if (value) { *value = 0; value += 2; }
        sands_page_text(px, 16, y + 2, line, here ? 0xFFFFFFFFu : 0xFFB6C4D2u);
        if (!value) continue;
        if (here) {
            char wide[104];
            snprintf(wide, sizeof wide, "< %s >", value);
            sands_page_text(px, PAGE_W - 16 - sands_page_width(wide), y + 2, wide, 0xFF83FFE0u);
        } else sands_page_text(px, PAGE_W - 16 - sands_page_width(value) - sands_page_width(" >"), y + 2, value, 0xFFF0F5FFu);
    }
    sands_page_text(px, 16, PAGE_TOP + rows * PAGE_ROW + 7, hint, 0xFF8296A8u);
}

/* The page is as high as its lines need. */
static inline int sands_page_height(int rows) { return PAGE_TOP + (rows < PAGE_ROWS ? rows : PAGE_ROWS) * PAGE_ROW + 32; }
#endif
