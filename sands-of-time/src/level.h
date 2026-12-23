#ifndef SANDS_LEVEL_H
#define SANDS_LEVEL_H
/* A bloom level and its blur in one pass (level.inc draws it).
 *
 * The title makes its bloom of six pictures. The first, 320x240, is the frame
 * times its own alpha. Each of the others, 160x120 down to 10x7, is the one
 * before it at half the size, blurred across and then down over three texels:
 *
 *     blur(a, b, c) = (min(1, 2k(a + b)) - e) / 2 + (2kc - e) / 2
 *
 * That is ten passes a frame for the blur alone: on the R36S a frame of room
 * 1301 takes 35 ms with them and 30 ms without. The Fast setting left them out:
 * the wide levels then show their own texels, and the light crawls over a lamp
 * or a window whenever the camera moves.
 *
 * A texel of the halved level is the mean of 2x2 texels of the level before
 * it, which is one bilinear sample. So the halved and blurred level is nine
 * samples of the level before it: ps_level takes the three rows, then the
 * column, with the title's own limits. Three passes become one and the
 * picture stays the title's, within 2 of 255 (test_level.c).
 *
 * The first level at half its size (Bloom scale 50%) was one sample of 2x2
 * pixels out of every 4x4: thin bright lines came and went. ps_bright takes
 * all four, each colour times its own alpha as the title's level has it.
 *
 * SANDS_ONE_PASS_BLUR=0 keeps the title's passes and the old Fast. */
#include <stdint.h>
#include <stdlib.h>

enum { SANDS_COMPOSITE_LEVEL = 8, SANDS_COMPOSITE_BRIGHT = 9 };   /* NgPipelineKey.composite; 2 and 4 are the sums */

/* NgDraw.sands_level. The executor names what a quad does, then what the
 * queue shows; the encoder draws it. */
enum {
    SANDS_LEVEL_HALF = 1,    /* two texels of its source for each of its own */
    SANDS_LEVEL_ACROSS,      /* the texel, its left and its right neighbour */
    SANDS_LEVEL_DOWN,        /* the same, above and below */
    SANDS_LEVEL_FIRST,       /* the frame times its alpha, at a quarter of its size */
    SANDS_LEVEL_BLURRED,     /* halves; the next two draws are its blur */
    SANDS_LEVEL_GONE         /* one of those two, drawn by the first */
};

/* The samplers a composite program reads. */
static inline uint32_t sands_composite_samplers(uint32_t composite)
{
    return composite < SANDS_COMPOSITE_LEVEL ? composite : 1;
}

static inline int sands_level_on(void)
{
    static int on = -1;
    if (on < 0) {
        const char *e = getenv("SANDS_ONE_PASS_BLUR");
        on = !(e && e[0] == '0');
    }
    return on;
}

/* The small levels cost little and carry the wide, slow part of the light:
 * they keep the title's size. The setting scales the first one, down to half. */
static inline unsigned sands_level_percent(unsigned percent, uint32_t w, uint32_t h)
{
    if (w > 320 || w < 10 || h != w * 3 / 4) return percent;
    return w < 320 ? 100 : percent < 50 ? 50 : percent;
}

static inline int sands_level_near(float a, float b)
{
    float d = a - b;
    return d <= 1.0f / 64 && d >= -1.0f / 64;
}

/* What a quad reads, from its transformed corners. left and top are its
 * smallest coordinates; the title's offset cancels out. */
static inline int sands_level_kind(const Nv2aVshOutput *v, float left, float top)
{
    int half = 1, across = 1, down = 1;
    for (unsigned i = 0; i < 4; i++) {
        float x = v[i].pos[0] - left, y = v[i].pos[1] - top;
        const float (*t)[4] = v[i].tex;
        half &= sands_level_near(t[0][0], 2 * x) && sands_level_near(t[0][1], 2 * y) && t[0][3] == 1;
        for (unsigned k = 0; k < 3; k++) {
            float o = (float)k - 1;
            across &= sands_level_near(t[k][0], x + o) && sands_level_near(t[k][1], y) && t[k][3] == 1;
            down &= sands_level_near(t[k][0], x) && sands_level_near(t[k][1], y + o) && t[k][3] == 1;
        }
    }
    return half ? SANDS_LEVEL_HALF : across ? SANDS_LEVEL_ACROSS : down ? SANDS_LEVEL_DOWN : 0;
}

/* The combiners of the title's copy: colour 2 * texture * d0, alpha texture * d0.
 * A one-stage draw (ng_simple_combiner) carries only the words its program
 * reads; the words left out are zero. */
static inline int sands_level_copies(const HwPsConst *p)
{
    return p->ctl[0] <= 1 && p->ctl[1] == 1 && p->ctl[2] == 12 && (!p->ctl[3] || p->ctl[3] == 0x1c80) && !p->atest[0] &&
        p->cw[0][0] == 0x08040000 && p->cw[0][1] == 0x18140000 && p->cw[0][2] == 0x10c00 && (!p->cw[0][3] || p->cw[0][3] == 0xc00) &&
        p->tscale[0][2] > 0.5f && !(p->misc[1] & 1) && !(p->misc[2] & 1);
}

/* The combiners of its blur, with k and e. */
static inline int sands_level_blurs(const HwPsConst *p, float *k, float *e)
{
    static const uint32_t word[5][4] = {
        {0xc1c8c2c9, 0xd1d8d2d9, 0x10c00, 0x10c00}, {0xc1ca00cb, 0xd1da10db, 0x10d00, 0x10d00},
        {0xcc20c140, 0xdc30d150, 0xc00, 0xc00}, {0xcd20c140, 0xdd30d150, 0xd00, 0xd00},
        {0x0c200d20, 0x1c301d30, 0x30c00, 0x30c00}};
    if (p->ctl[0] != 0x11105 || p->ctl[1] != 0x421 || p->ctl[2] != 12 || p->ctl[3] != 0x1c80 ||
        p->atest[0] || !p->misc[0] || p->misc[3] || ((p->misc[1] | p->misc[2]) & 7)) return 0;
    for (unsigned i = 0; i < 5; i++)
        for (unsigned j = 0; j < 4; j++)
            if (p->cw[i][j] != word[i][j]) return 0;
    *k = p->fac0[0][0]; *e = p->fac0[2][0];
    for (unsigned c = 0; c < 4; c++)
        if (p->fac0[0][c] != *k || p->fac1[0][c] != *k || p->fac0[1][c] != *k ||
            p->fac0[2][c] != *e || p->fac0[3][c] != *e) return 0;
    for (unsigned i = 0; i < 3; i++)
        if (p->tscale[i][2] <= 0.5f || p->tscale[i][3] > 0.5f ||
            p->border_info[i][2] != p->border_info[0][2] || p->border_info[i][3] != p->border_info[0][3]) return 0;
    return *k > 0 && *k < 1 && *e >= 0 && *e < 0.1f;
}
#endif
