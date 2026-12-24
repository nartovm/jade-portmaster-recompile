/* Draws too faint to be seen. Every pixel would change by less than half a step of
 * the 8-bit picture and round back to what was there. The title keeps such a haze of
 * particles around the camera in most rooms: near the lens one of them covered the
 * screen ten times over, a third of the GPU's frame, and showed nothing.
 *
 * Only for one-stage programs (nv2a_native_simple.h): a texel times the constant or
 * the vertex colour, once or twice. The bounds hold for every place a filter can
 * sample; a vertex colour counts as 1. */
#ifndef SANDS_FAINT_H
#define SANDS_FAINT_H
#include <stdint.h>
#include <stdlib.h>

typedef struct {
    uint32_t known;     /* 0: not looked at yet, 1: yes, 2: never will be */
    uint8_t peak[4];    /* the largest blue, green, red and alpha */
    uint16_t lit[3];    /* the largest colour * alpha at one place, of 255 * 255 */
} SandsGlow;

typedef struct {
    uint32_t src, dst, equation, mask;                /* blending, channels written (8: alpha) */
    uint32_t color_in, alpha_in, color_out, final0;   /* combiner words */
    uint32_t factor;                                  /* constant 0, A8R8G8B8 */
    SandsGlow glow;
} SandsFaint;

enum { SANDS_GLOW_TEXELS = 16384 };   /* larger textures are not looked at */

/* Bilinear filtering mixes the texels of a 2x2 cell. A mixed colour times a mixed alpha
 * is at most the mix of their products plus a quarter of the product of their ranges. */
static uint32_t sands_glow_level(const uint8_t *c, const uint8_t *a, uint32_t w, uint32_t h)
{
    uint32_t most = 0;
    for (uint32_t y = 0; y < h; y++) {
        const uint8_t *c0 = c + y * w, *c1 = c + (y + 1 == h ? 0 : y + 1) * w;
        const uint8_t *a0 = a + y * w, *a1 = a + (y + 1 == h ? 0 : y + 1) * w;
#define SANDS_MAX(p, q) ((p) > (q) ? (p) : (q))
#define SANDS_MIN(p, q) ((p) < (q) ? (p) : (q))
#define SANDS_GLOW_CELL(x, n) do { \
        uint32_t p = SANDS_MAX(SANDS_MAX((uint32_t)c0[x] * a0[x], (uint32_t)c0[n] * a0[n]), SANDS_MAX((uint32_t)c1[x] * a1[x], (uint32_t)c1[n] * a1[n])); \
        uint32_t cr = SANDS_MAX(SANDS_MAX(c0[x], c0[n]), SANDS_MAX(c1[x], c1[n])) - SANDS_MIN(SANDS_MIN(c0[x], c0[n]), SANDS_MIN(c1[x], c1[n])); \
        uint32_t ar = SANDS_MAX(SANDS_MAX(a0[x], a0[n]), SANDS_MAX(a1[x], a1[n])) - SANDS_MIN(SANDS_MIN(a0[x], a0[n]), SANDS_MIN(a1[x], a1[n])); \
        p += (cr * ar + 3) / 4; \
        most = SANDS_MAX(most, p); } while (0)
        for (uint32_t x = 0; x + 1 < w; x++) SANDS_GLOW_CELL(x, x + 1);
        SANDS_GLOW_CELL(w - 1, 0);
#undef SANDS_GLOW_CELL
    }
    return most;
}

/* Of w x h A8R8G8B8 texels and of the smaller levels made from them. */
static void sands_glow_of(SandsGlow *g, const uint32_t *px, uint32_t w, uint32_t h)
{
    const size_t n = (size_t)w * h;
    uint8_t *plane[4];
    g->known = 2;
    if (!n || n > SANDS_GLOW_TEXELS || !(plane[0] = (uint8_t *)malloc(n * 4))) return;
    for (unsigned k = 0; k < 4; k++) {
        uint32_t top = 0;
        plane[k] = plane[0] + n * k;
        for (size_t i = 0; i < n; i++) { plane[k][i] = (uint8_t)(px[i] >> k * 8); top = SANDS_MAX(top, plane[k][i]); }
        g->peak[k] = (uint8_t)top;
    }
    uint32_t lit[3] = {0};
    for (;;) {
        for (unsigned k = 0; k < 3; k++) { uint32_t v = sands_glow_level(plane[k], plane[3], w, h); lit[k] = SANDS_MAX(lit[k], v); }
        if (w == 1 && h == 1) break;
        const uint32_t nw = w > 1 ? w / 2 : 1, nh = h > 1 ? h / 2 : 1, dx = w > 1, dy = h > 1 ? w : 0;
        for (unsigned k = 0; k < 4; k++)
            for (uint32_t y = 0; y < nh; y++)
                for (uint32_t x = 0; x < nw; x++) {
                    const uint8_t *t = plane[k] + (h > 1 ? y * 2 : 0) * w + (w > 1 ? x * 2 : 0);
                    plane[k][y * nw + x] = (uint8_t)((t[0] + t[dx] + t[dy] + t[dy + dx] + 2) / 4);
                }
        w = nw; h = nh;
    }
    for (unsigned k = 0; k < 3; k++) { uint32_t most = (uint32_t)g->peak[k] * g->peak[3]; g->lit[k] = (uint16_t)SANDS_MIN(lit[k], most); }
    g->known = 1;
    free(plane[0]);
}

/* The most any pixel can change, in steps of the 8-bit picture. */
static inline float sands_faint_most(const SandsFaint *s)
{
    const float alpha = s->alpha_in == 0x18110000u ? (s->factor >> 24) / 255.0f : 1.0f;
    float most = 0;
    if (s->glow.known != 1 || s->mask & 8 || (s->src != 0x302 && s->src != 1)) return 255;
    if (s->equation == 0x8007 || s->equation == 0x8008 || s->equation == 0x800A || s->equation == 0x800B) return 255;
    if (s->alpha_in != 0x18110000u && s->alpha_in != 0x18140000u) return 255;
    /* dst + alpha * (src - dst): no channel moves further than alpha. */
    if (s->src == 0x302 && s->dst == 0x303) return s->glow.peak[3] * alpha;
    if (s->dst != 1 || s->final0 == 0x130C0300u) return 255;   /* fog would add its own colour */
    for (unsigned k = 0; k < 3; k++) {
        float c = s->src == 1 ? s->glow.peak[k] : s->glow.lit[k] / 255.0f * alpha;
        if (s->color_in == 0x08010000u) c *= (s->factor >> k * 8 & 255) / 255.0f;
        else if (s->color_in != 0x08040000u) return 255;
        if (s->color_out == 0x00010C00u) c *= 2;
        else if (s->color_out != 0x00000C00u) return 255;
        most = SANDS_MAX(most, c);
    }
    return most;
}

/* A little under half a step, for the GPU's own rounding: 64 layers of up to 0.492
 * over every shade left a Mali-G31 target as it was. */
static inline int sands_faint(const SandsFaint *s) { return sands_faint_most(s) < 0.49f; }

/* Worth looking at the texture: even a white one would add no more than 16 steps. */
static inline int sands_faint_likely(SandsFaint s)
{
    s.glow = (SandsGlow){1, {255, 255, 255, 255}, {65025, 65025, 65025}};
    return sands_faint_most(&s) <= 16;
}
#endif
