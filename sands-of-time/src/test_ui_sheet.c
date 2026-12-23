// ui_sheet.h: the picture of twice the size must still be the disc's picture.
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include "ui_sheet.h"

enum { W = 96, H = 64 };
static uint32_t src[W * H];
static uint32_t *out;
static int byte(uint32_t p, int k) { return (int)(p >> (8 * k) & 255); }
static uint32_t at(int x, int y) { return out[y * 2 * W + x]; }

static void again(void)
{
    free(out);
    out = sands_sheet_double(src, W, H);
    assert(out);
}
/* The mean difference between the source and the 2x2 averages, premultiplied. */
static double lost(void)
{
    double sum = 0;
    for (int y = 0; y < H; y++) for (int x = 0; x < W; x++) for (int k = 0; k < 4; k++) {
        double m = 0;
        const uint32_t s = src[y * W + x];
        for (int i = 0; i < 4; i++) {
            const uint32_t p = at(2 * x + (i & 1), 2 * y + (i >> 1));
            m += k == 3 ? byte(p, 3) : byte(p, k) * byte(p, 3) / 255.0;
        }
        sum += fabs(m / 4 - (k == 3 ? byte(s, 3) : byte(s, k) * byte(s, 3) / 255.0));
    }
    return sum / (W * H * 4);
}

int main(void)
{
    /* A letter: a ring and a slanted stroke in one colour, soft edges. */
    for (int y = 0; y < H; y++) for (int x = 0; x < W; x++) {
        const double r = hypot(x + 0.5 - 24, y + 0.5 - 32), d = fabs(r - 12) - 2.5, l = fabs((x - 70) + 0.4 * (y - 32)) - 2;
        double a = 0.5 - (d < l ? d : l);
        a = a < 0 ? 0 : a > 1 ? 1 : a;
        src[y * W + x] = (uint32_t)(a * 255 + 0.5) << 24 | 0xD0E0F0;
    }
    again();
    for (int i = 0; i < W * H * 4; i++) assert((out[i] & 0xFFFFFF) == 0xD0E0F0);
    assert(lost() < 1.5);
    /* Edges are shorter than those of a plain enlargement: fewer half-covered texels. */
    {
        int soft = 0, plain = 0;
        for (int i = 0; i < W * H * 4; i++) soft += byte(out[i], 3) > 20 && byte(out[i], 3) < 235;
        for (int i = 0; i < W * H; i++) plain += 4 * (byte(src[i], 3) > 20 && byte(src[i], 3) < 235);
        assert(soft < plain);
    }
    /* A button: a red disc with a white bar on it, clear texels are black as on the disc. */
    for (int y = 0; y < H; y++) for (int x = 0; x < W; x++) {
        double a = 20.5 - hypot(x + 0.5 - 48, y + 0.5 - 32);
        a = a < 0 ? 0 : a > 1 ? 1 : a;
        src[y * W + x] = a > 0 ? (uint32_t)(a * 255 + 0.5) << 24 | (abs(y - 32) < 4 && abs(x - 48) < 10 ? 0xFFFFFF : 0xC02010) : 0;
    }
    again();
    assert(lost() < 1.5);
    for (int y = 0; y < 2 * H; y++) for (int x = 0; x < 2 * W; x++) {
        const uint32_t p = at(x, y);
        for (int k = 0; k < 3; k++) if (byte(p, 3) > 32) {          /* no colour the disc does not have around here */
            int lo = 255, hi = 0;
            for (int j = y / 2 - 2; j <= y / 2 + 2; j++) for (int i = x / 2 - 2; i <= x / 2 + 2; i++)
                if (i >= 0 && j >= 0 && i < W && j < H && byte(src[j * W + i], 3)) {
                    const int v = byte(src[j * W + i], k);
                    lo = v < lo ? v : lo; hi = v > hi ? v : hi;
                }
            assert(byte(p, k) >= lo - 12 && byte(p, k) <= hi + 12);
        }
        if (!byte(p, 3) && x && y && x < 2 * W - 1 && y < 2 * H - 1 && (byte(at(x + 1, y), 3) > 64 || byte(at(x - 1, y), 3) > 64))
            assert(byte(p, 2) > 100);                               /* the filter finds the edge's colour, not black */
    }
    /* Flat parts stay what they are, to the last bit. */
    for (int i = 0; i < W * H; i++) src[i] = i % W < W / 2 ? 0xFF336699u : 0xFF99CC00u;
    again();
    for (int y = 0; y < 2 * H; y++) for (int x = 0; x < 2 * W; x++)
        if (x < W - 24) assert(at(x, y) == 0xFF336699u);
        else if (x >= W + 24) assert(at(x, y) == 0xFF99CC00u);
    free(out);
    return 0;
}
