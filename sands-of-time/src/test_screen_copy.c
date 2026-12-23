/* screen_copy.h: both states give ps_simple's result of the general program. */
#include <assert.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
typedef struct { float pos[4], d0[4], d1[4], fog[4], tex[4][4]; } HwVertex;
typedef struct {
    uint32_t cw[8][4]; float fac0[8][4], fac1[8][4]; uint32_t ctl[4], atest[4];
    float finc0[4], finc1[4], fogc[4], tscale[4][4]; uint32_t misc[4]; float border[4][4], border_info[4][4];
} HwPsConst;
#include "screen_copy.h"

/* The register combiners as ps_main runs them, for the few inputs in use. */
static float map_in(float x, uint32_t m)
{
    switch (m) {
    case 0: return fmaxf(x, 0);
    case 1: return 1 - fminf(fmaxf(x, 0), 1);
    case 2: return 2 * fmaxf(x, 0) - 1;
    case 6: return x;
    default: assert(0); return 0;
    }
}
static float unit(float x) { return fminf(fmaxf(x, 0), 1); }
static float both(float x) { return fminf(fmaxf(x, -1), 1); }
static void general(const HwPsConst *p, const float *t, const float *d, float *out)
{
    float r[16][4] = {{0}};
    memcpy(r[8], t, 16); memcpy(r[4], d, 16); r[12][3] = r[8][3];
    for (uint32_t s = 0; s < (p->ctl[0] & 255); s++) {
        const uint32_t *w = p->cw[s];
        float ab[4], cd[4];
        assert(!(w[2] >> 12) && !(w[3] >> 12));
        for (int c = 0; c < 4; c++) {
            const uint32_t in = c == 3 ? w[1] : w[0];
            float x[4];
            for (int k = 0; k < 4; k++) {
                const uint32_t b = in >> (24 - 8 * k) & 255;
                /* An alpha input reads blue where the word does not say alpha. */
                x[k] = map_in(r[b & 15][b & 16 ? 3 : c == 3 ? 2 : c], b >> 5);
            }
            ab[c] = x[0] * x[1]; cd[c] = x[2] * x[3];
        }
        for (int c = 0; c < 4; c++) {
            const uint32_t o = c == 3 ? w[3] : w[2];
            if (o >> 4 & 15) r[o >> 4 & 15][c] = both(ab[c]);
            if (o & 15) r[o & 15][c] = both(cd[c]);
            if (o >> 8 & 15) r[o >> 8 & 15][c] = both(ab[c] + cd[c]);
        }
    }
    assert(p->ctl[2] == 12 && p->ctl[3] == 0x1C80);
    for (int c = 0; c < 4; c++) out[c] = unit(r[12][c]);
}
static void simple(const HwPsConst *p, const float *t, const float *d, float *out)
{
    assert(p->cw[0][0] == 0x08040000 && p->cw[0][1] == 0x18140000 && p->cw[0][2] == 0xC00 && p->ctl[2] == 12);
    for (int c = 0; c < 3; c++) out[c] = unit(t[c] * d[c]);
    out[3] = unit((p->misc[2] & 1 ? 1 : t[3]) * d[3]);
}

int main(void)
{
    HwPsConst tinted = {.cw = {{0xC8C40000, 0, 0xC0, 0}, {0, 0xD4301010, 0, 0xC0}}, .ctl = {0x11102, 1, 12, 0x1C80},
                        .tscale = {{1.0f / 640, 1.0f / 480, 1, 0}}, .misc = {1}};
    HwPsConst plain = {.cw = {{0x08200000, 0x14200000, 0xC00, 0xC00}}, .fac0 = {{.5f, .4f, .3f, .2f}}, .ctl = {1, 1, 12, 0x1C80},
                       .tscale = {{1.0f / 640, 1.0f / 480, 1, 0}}, .misc = {1}};
    HwPsConst *both_kinds[2] = {&tinted, &plain};
    unsigned cases = 0;
    assert(sands_copy_kind(&tinted) == SANDS_COPY_TINTED && sands_copy_kind(&plain) == SANDS_COPY_PLAIN);
    for (int k = 0; k < 2; k++) {
        const int kind = sands_copy_kind(both_kinds[k]);
        HwPsConst words = *both_kinds[k];
        words.border_info[0][2] = 1;
        sands_copy_words(&words);
        assert(words.tscale[0][0] == 1.0f / 640 && words.tscale[0][2] == 1 && words.border_info[0][2] == 0);
        for (int t = 0; t < 256; t += 5) for (int d = 0; d < 256; d += 3) for (int a = 0; a < 256; a += 51) {
            float tex[4] = {t / 255.0f, (255 - t) / 255.0f, (t ^ 85) / 255.0f, a / 255.0f}, want[4], got[4];
            HwVertex v = {.d0 = {d / 255.0f, (d ^ 255) / 255.0f, (d ^ 85) / 255.0f, (a ^ 51) / 255.0f}, .tex = {{320, 120, 0, 1}}};
            general(both_kinds[k], tex, v.d0, want);
            sands_copy_vertices(&v, 1, kind, words.tscale[0][0], words.tscale[0][1]);
            assert(v.tex[0][0] == 0.5f && v.tex[0][1] == 0.25f && v.tex[0][3] == 1);
            simple(&words, tex, v.d0, got);
            assert(!memcmp(want, got, sizeof want)); cases++;
        }
        /* Anything else keeps its program: a word, a stage, a test, a second texture, a cube, a shadow. */
        for (uint32_t w = 0; w < 8; w++) for (uint32_t bit = 0; bit < 32; bit++) {
            HwPsConst p = *both_kinds[k];
            if (w >= 4 * (p.ctl[0] & 255)) break;
            p.cw[w / 4][w % 4] ^= 1u << bit;
            assert(!sands_copy_kind(&p));
        }
#define REFUSED(change) do { HwPsConst p = *both_kinds[k]; change; assert(!sands_copy_kind(&p)); } while (0)
        REFUSED(p.ctl[0]++); REFUSED(p.ctl[1] = 0x21); REFUSED(p.ctl[1] = 0); REFUSED(p.ctl[2] = 0x130C0300); REFUSED(p.ctl[3] = 0);
        REFUSED(p.atest[0] = 1); REFUSED(p.misc[0] = 0); REFUSED(p.misc[1] = 1); REFUSED(p.misc[3] = 1);
        REFUSED(p.tscale[0][2] = 0); REFUSED(p.tscale[0][3] = 1);
    }
    printf("screen copies: %u colours, the same in one stage\n", cases);
    return 0;
}
