// faint.h: no sample of a texture may exceed the bounds, and a draw that is left
// out must not change any 8-bit pixel, whatever stands there already.
#include "faint.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

typedef struct { uint32_t w, h; float v[4][64 * 64]; } Level;
static uint32_t seed = 1;
static uint32_t rnd(uint32_t n) { seed = seed * 1664525 + 1013904223; return (uint32_t)((uint64_t)(seed >> 4) * n >> 28); }

static int levels(const uint32_t *px, uint32_t w, uint32_t h, Level *l)
{
    int n = 0;
    l[0].w = w; l[0].h = h;
    for (uint32_t i = 0; i < w * h; i++) for (int k = 0; k < 4; k++) l[0].v[k][i] = (float)(px[i] >> k * 8 & 255);
    while (l[n].w > 1 || l[n].h > 1) {
        const Level *a = &l[n]; Level *b = &l[++n];
        b->w = a->w > 1 ? a->w / 2 : 1; b->h = a->h > 1 ? a->h / 2 : 1;
        for (int k = 0; k < 4; k++) for (uint32_t y = 0; y < b->h; y++) for (uint32_t x = 0; x < b->w; x++) {
            uint32_t x0 = a->w > 1 ? x * 2 : 0, y0 = a->h > 1 ? y * 2 : 0, x1 = a->w > 1 ? x0 + 1 : 0, y1 = a->h > 1 ? y0 + 1 : 0;
            b->v[k][y * b->w + x] = floorf((a->v[k][y0 * a->w + x0] + a->v[k][y0 * a->w + x1] + a->v[k][y1 * a->w + x0] + a->v[k][y1 * a->w + x1]) / 4 + .5f);
        }
    }
    return n + 1;
}
static void sample(const Level *l, float u, float v, float out[4])
{
    float x = u * l->w - .5f, y = v * l->h - .5f, fx = x - floorf(x), fy = y - floorf(y);
    uint32_t x0 = (uint32_t)((int)floorf(x) + (int)l->w) % l->w, y0 = (uint32_t)((int)floorf(y) + (int)l->h) % l->h, x1 = (x0 + 1) % l->w, y1 = (y0 + 1) % l->h;
    for (int k = 0; k < 4; k++)
        out[k] = (l->v[k][y0 * l->w + x0] * (1 - fx) + l->v[k][y0 * l->w + x1] * fx) * (1 - fy) + (l->v[k][y1 * l->w + x0] * (1 - fx) + l->v[k][y1 * l->w + x1] * fx) * fy;
}
/* The blend unit: the pixel holds eight bits before and after. */
static int blended(int dst, float src, float alpha, const SandsFaint *s)
{
    float d = dst / 255.0f, r = s->dst == 1 ? d + (s->src == 1 ? src : src * alpha) : src * alpha + d * (1 - alpha);
    return (int)floorf((r > 1 ? 1 : r) * 255 + .5f);
}

int main(void)
{
    static uint32_t px[64 * 64];
    static Level l[8];
    static const uint32_t in[2] = {0x08010000, 0x08040000}, ain[2] = {0x18110000, 0x18140000}, out[2] = {0x00010C00, 0x00000C00};
    uint32_t left = 0, drawn = 0;
    for (int t = 0; t < 60000; t++) {
        uint32_t w = 1u << rnd(6), h = 1u << rnd(6), kind = rnd(3), top = 1 + rnd(255);
        for (uint32_t i = 0; i < w * h; i++) {
            float dx = (float)(i % w) + .5f - w * .5f, dy = (float)(i / w) + .5f - h * .5f, r = sqrtf(dx * dx / (w * w) + dy * dy / (h * h)) * 2;
            uint32_t a = kind == 0 ? rnd(256) : (uint32_t)(r < 1 ? top * (1 - r) : 0), c = kind == 1 ? a : rnd(256);
            px[i] = a << 24 | (kind == 2 ? 255 - a : c) << 16 | c << 8 | (kind ? a : rnd(256));
        }
        SandsFaint s = {.src = rnd(4) ? 0x302 : 1, .dst = rnd(4) ? 1 : 0x303, .equation = 0x8006, .mask = 7, .color_in = in[rnd(4) == 0], .alpha_in = ain[rnd(4) == 0],
                        .color_out = out[rnd(2)], .final0 = 0xC, .factor = rnd(1u << (1 + rnd(8))) << 24 | rnd(1u << (1 + rnd(5))) << 16 | rnd(16) << 8 | rnd(8)};
        sands_glow_of(&s.glow, px, w, h);
        const int n = levels(px, w, h, l), faint = sands_faint(&s);
        left += (uint32_t)faint; drawn += !faint;
        for (int i = 0; i < 40; i++) {
            const int k = (int)rnd((uint32_t)n);
            float v[4];
            sample(&l[k], rnd(4096) / 4096.0f, rnd(4096) / 4096.0f, v);
            for (int c = 0; c < 3; c++) {
                assert(v[c] <= s.glow.peak[c] && v[3] <= s.glow.peak[3]);
                assert(v[c] * v[3] <= s.glow.lit[c] + 1.0f);
                if (!faint) continue;
                /* the largest vertex colour there is */
                float a = v[3] / 255 * (s.alpha_in == ain[0] ? (s.factor >> 24) / 255.0f : 1);
                float x = v[c] / 255 * (s.color_in == in[0] ? (s.factor >> c * 8 & 255) / 255.0f : 1) * (s.color_out == out[0] ? 2 : 1);
                for (int dst = 0; dst < 256; dst += 1 + (int)rnd(8)) assert(blended(dst, x > 1 ? 1 : x, a, &s) == dst);
            }
        }
    }
    /* The haze itself: a blob whose brightest texel reaches 0.46 of a step at alpha 0x20, 0.69 at 0x30. */
    for (int i = 0; i < 32 * 32; i++) {
        float dx = i % 32 - 15.5f, dy = i / 32 - 15.5f, r = sqrtf(dx * dx + dy * dy) / 9;
        uint32_t a = r < 1 ? (uint32_t)(66 * (1 - r * r) + .5f) : 0, c = r < 1 ? (uint32_t)(219 * (1 - r * r) + .5f) : 0;
        px[i] = a << 24 | c << 16 | c * 208 / 219 << 8 | c * 171 / 219;
    }
    SandsFaint s = {.src = 0x302, .dst = 1, .equation = 0x8006, .mask = 7, .color_in = in[0], .alpha_in = ain[0], .color_out = out[0], .final0 = 0xC, .factor = 0x20080503};
    sands_glow_of(&s.glow, px, 32, 32);
    assert(sands_faint(&s));
    s.factor = 0x30080503; assert(!sands_faint(&s)); s.factor = 0x20080503;
    s.mask = 15; assert(!sands_faint(&s)); s.mask = 7;
    s.final0 = 0x130C0300; assert(!sands_faint(&s)); s.final0 = 0xC;
    s.dst = 0x303; assert(!sands_faint(&s)); s.factor = 0x01FFFFFF; assert(sands_faint(&s)); s.dst = 1; s.factor = 0x20080503;
    s.equation = 0x800B; assert(!sands_faint(&s)); s.equation = 0x8006;
    s.glow.known = 0; assert(!sands_faint(&s) && sands_faint_likely(s));
    s.factor = 0xFFFFFFFF; assert(!sands_faint_likely(s));
    sands_glow_of(&s.glow, px, 256, 256); assert(s.glow.known == 2 && !sands_faint(&s));   /* too large: not read */
    printf("faint: ok, %u draws left out, %u kept\n", left, drawn);
    return 0;
}
