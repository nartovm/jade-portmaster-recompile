#ifndef SANDS_UI_SHEET_H
#define SANDS_UI_SHEET_H
/* Sharp letters and button pictures, rebuilt from the disc's own sheets.
 *
 * The game keeps all its letters in one 512x128 picture and its buttons in one
 * 512x256 picture, about one texel for each pixel of a 640x480 screen. They
 * are never drawn at exactly that size, so the filter smears every edge over
 * two pixels, and larger letters would only smear further.
 *
 * sands_sheet_double returns the same picture at twice the size. It works on
 * a picture four times as large and looks for the one that has short, smooth
 * edges and that gives back the disc's picture when each 4x4 block is
 * averaged. That is a loop of three small steps:
 *   - what the average still lacks is added, spread smoothly;
 *   - edges move by their curvature, which removes the stair steps;
 *   - letters: the coverage is made steeper around one half; colours stay
 *     between the smallest and the largest neighbour, so nothing rings.
 * No other font and no other picture is involved.
 *
 * Cost: the work goes tile by tile and leaves out empty tiles. It runs on a
 * thread of its own (sands_sheet_ask); the plain sheet is drawn until then. */
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

enum { SHEET_T = 32, SHEET_M = 6, SHEET_S = SHEET_T + 2 * SHEET_M, SHEET_F = SHEET_S * 4 };
typedef struct {
    float src[SHEET_S][SHEET_S], low[SHEET_S][SHEET_S], high[SHEET_S][SHEET_S], miss[SHEET_S][SHEET_S];
    float f[SHEET_F][SHEET_F], g[SHEET_F][SHEET_F];
} SandsSheetTile;

static inline float sands_clamp(float x, float a, float b) { return x < a ? a : x > b ? b : x; }

/* Four samples for one, straight lines between the texel centres. */
static void sands_sheet_wide(const float *restrict a, const float *restrict b, float t, float *restrict out)
{
    float row[SHEET_S + 2];
    for (int x = 0; x < SHEET_S; x++) row[x + 1] = a[x] + (b[x] - a[x]) * t;
    row[0] = row[1]; row[SHEET_S + 1] = row[SHEET_S];
    for (int x = 0; x < SHEET_S; x++) {
        const float l = row[x], m = row[x + 1], r = row[x + 2];
        out[4 * x]     = m + (l - m) * 0.375f;
        out[4 * x + 1] = m + (l - m) * 0.125f;
        out[4 * x + 2] = m + (r - m) * 0.125f;
        out[4 * x + 3] = m + (r - m) * 0.375f;
    }
}
static void sands_sheet_spread(float (*restrict in)[SHEET_S], int y, float *restrict out)
{
    static const float at[4] = {-0.375f, -0.125f, 0.125f, 0.375f};
    const int s = y >> 2, up = at[y & 3] < 0;
    const int o = up ? (s ? s - 1 : 0) : (s + 1 < SHEET_S ? s + 1 : s);
    sands_sheet_wide(in[s], in[o], up ? -at[y & 3] : at[y & 3], out);
}
/* One round. gain > 1: letters; otherwise colours between low and high. */
static void sands_sheet_round(SandsSheetTile *restrict t, float gain, float alpha, float curve)
{
    const float off = 0.5f - 0.5f * gain;
    for (int y = 0; y < SHEET_S; y++) {
        float sum[SHEET_F];
        const float *restrict r0 = t->f[4 * y], *restrict r1 = t->f[4 * y + 1], *restrict r2 = t->f[4 * y + 2], *restrict r3 = t->f[4 * y + 3];
        for (int x = 0; x < SHEET_F; x++)
            sum[x] = sands_clamp(r0[x] * gain + off, 0, 1) + sands_clamp(r1[x] * gain + off, 0, 1) +
                     sands_clamp(r2[x] * gain + off, 0, 1) + sands_clamp(r3[x] * gain + off, 0, 1);
        for (int x = 0; x < SHEET_S; x++)
            t->miss[y][x] = t->src[y][x] - (sum[4 * x] + sum[4 * x + 1] + sum[4 * x + 2] + sum[4 * x + 3]) * 0.0625f;
    }
    for (int y = 0; y < SHEET_F; y++) {
        float add[SHEET_F];
        const float *restrict u = t->f[y ? y - 1 : 0], *restrict c = t->f[y], *restrict d = t->f[y + 1 < SHEET_F ? y + 1 : y];
        float *restrict o = t->g[y];
        sands_sheet_spread(t->miss, y, add);
        o[0] = c[0] + alpha * add[0]; o[SHEET_F - 1] = c[SHEET_F - 1] + alpha * add[SHEET_F - 1];
        for (int x = 1; x < SHEET_F - 1; x++) {
            const float gx = (c[x + 1] - c[x - 1]) * 0.5f, gy = (d[x] - u[x]) * 0.5f;
            const float xx = c[x + 1] - 2 * c[x] + c[x - 1], yy = d[x] - 2 * c[x] + u[x];
            const float xy = (d[x + 1] - d[x - 1] - u[x + 1] + u[x - 1]) * 0.25f;
            o[x] = c[x] + alpha * add[x] + curve * (xx * gy * gy - 2 * gx * gy * xy + yy * gx * gx) / (gx * gx + gy * gy + 1e-5f);
        }
        if (gain > 1) {
            for (int x = 0; x < SHEET_F; x++) o[x] = sands_clamp(o[x], -0.5f, 1.5f);
        } else {
            const float *restrict lo = t->low[y >> 2], *restrict hi = t->high[y >> 2];
            for (int x = 0; x < SHEET_F; x++) o[x] = sands_clamp(o[x], lo[x >> 2], hi[x >> 2]);
        }
    }
    memcpy(t->f, t->g, sizeof t->f);
}
/* src: w*h samples 0..1; out: 2w*2h. */
static void sands_sheet_plane(SandsSheetTile *t, const float *src, float *out, int w, int h, int letters)
{
    const float gain = letters ? 2.0f : 1.0f, off = 0.5f - 0.5f * gain;
    const float alpha = letters ? 0.7f : 0.8f, curve = letters ? 0.12f : 0.2f;
    const int rounds = letters ? 40 : 16;
    for (int ty = 0; ty < h; ty += SHEET_T) for (int tx = 0; tx < w; tx += SHEET_T) {
        float lo = 2, hi = -1;
        for (int y = 0; y < SHEET_S; y++) for (int x = 0; x < SHEET_S; x++) {
            int sy = ty + y - SHEET_M, sx = tx + x - SHEET_M;
            sy = sy < 0 ? 0 : sy >= h ? h - 1 : sy; sx = sx < 0 ? 0 : sx >= w ? w - 1 : sx;
            const float v = t->src[y][x] = src[sy * w + sx];
            if (v < lo) lo = v;
            if (v > hi) hi = v;
        }
        if (hi - lo < 1.5f / 255) {                     /* nothing to draw here */
            for (int y = 0; y < 2 * SHEET_T && 2 * ty + y < 2 * h; y++)
                for (int x = 0; x < 2 * SHEET_T && 2 * tx + x < 2 * w; x++)
                    out[(size_t)(2 * ty + y) * 2 * w + 2 * tx + x] = t->src[SHEET_M + y / 2][SHEET_M + x / 2];
            continue;
        }
        if (!letters)
            for (int y = 0; y < SHEET_S; y++) for (int x = 0; x < SHEET_S; x++) {
                float a = 2, b = -1;
                for (int j = y ? y - 1 : 0; j <= y + 1 && j < SHEET_S; j++)
                    for (int i = x ? x - 1 : 0; i <= x + 1 && i < SHEET_S; i++) {
                        const float v = t->src[j][i];
                        if (v < a) a = v;
                        if (v > b) b = v;
                    }
                t->low[y][x] = a; t->high[y][x] = b;
            }
        for (int y = 0; y < SHEET_F; y++) sands_sheet_spread(t->src, y, t->f[y]);
        for (int r = 0; r < rounds; r++) sands_sheet_round(t, gain, alpha, curve);
        for (int y = 0; y < 2 * SHEET_T && 2 * ty + y < 2 * h; y++) {
            const float *a = t->f[4 * SHEET_M + 2 * y] + 4 * SHEET_M, *b = t->f[4 * SHEET_M + 2 * y + 1] + 4 * SHEET_M;
            for (int x = 0; x < 2 * SHEET_T && 2 * tx + x < 2 * w; x++)
                out[(size_t)(2 * ty + y) * 2 * w + 2 * tx + x] = 0.25f *
                    (sands_clamp(a[2 * x] * gain + off, 0, 1) + sands_clamp(a[2 * x + 1] * gain + off, 0, 1) +
                     sands_clamp(b[2 * x] * gain + off, 0, 1) + sands_clamp(b[2 * x + 1] * gain + off, 0, 1));
        }
    }
}
/* px: w*h pixels, alpha in the top byte. Returns 2w*2h pixels or NULL. */
static uint32_t *sands_sheet_double(const uint32_t *px, uint32_t w, uint32_t h)
{
    const size_t n = (size_t)w * h, m = n * 4;
    uint32_t *out = (uint32_t *)malloc(m * 4);
    float *in = (float *)malloc(n * 4), *big = (float *)malloc(m * 4 * 4);
    SandsSheetTile *t = (SandsSheetTile *)malloc(sizeof *t);
    int letters = 1;
    if (!out || !in || !big || !t) { free(out); free(in); free(big); free(t); return NULL; }
    for (size_t i = 1; i < n && letters; i++) letters = !((px[i] ^ px[0]) & 0xFFFFFFu);
    for (int k = letters ? 3 : 0; k < 4; k++) {
        for (size_t i = 0; i < n; i++) {
            const float a = (float)(px[i] >> 24) * (1.0f / 255);
            in[i] = k == 3 ? a : (float)(px[i] >> (8 * k) & 255) * (1.0f / 255) * a;
        }
        sands_sheet_plane(t, in, big + m * k, (int)w, (int)h, letters);
    }
    for (size_t i = 0; i < m; i++) {
        const float a = big[m * 3 + i];
        uint32_t v = (uint32_t)(a * 255 + 0.5f) << 24;
        if (letters) v |= px[0] & 0xFFFFFFu;
        else if (v) for (int k = 0; k < 3; k++) v |= (uint32_t)(sands_clamp(big[m * k + i] / a, 0, 1) * 255 + 0.5f) << (8 * k);
        out[i] = v;
    }
    /* The filter also reads the invisible texels beside an edge: they get the
     * colour of their visible neighbours, or the edge would turn dark. */
    if (!letters) {
        const int W = (int)w * 2, H = (int)h * 2;
        for (int y = 0; y < H; y++) for (int x = 0; x < W; x++) {
            uint32_t sum[3] = {0}, seen = 0;
            if (out[(size_t)y * W + x]) continue;
            for (int j = y ? y - 1 : 0; j <= y + 1 && j < H; j++) for (int i = x ? x - 1 : 0; i <= x + 1 && i < W; i++) {
                const uint32_t v = out[(size_t)j * W + i];
                if (!(v >> 24)) continue;
                for (int k = 0; k < 3; k++) sum[k] += v >> (8 * k) & 255;
                seen++;
            }
            if (seen) out[(size_t)y * W + x] = sum[0] / seen | sum[1] / seen << 8 | sum[2] / seen << 16;
        }
    }
    free(in); free(big); free(t);
    return out;
}
#endif
