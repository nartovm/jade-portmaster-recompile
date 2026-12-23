/* Copies of the whole picture as the one-stage program they are.
 *
 * To blur or ripple the screen (the flight over the water of map 3301, slow
 * motion, a hit) the title copies its 640x480 picture, tints it, moves it by a
 * pixel or draws it back in ten rippled strips. It says "texture times vertex
 * colour" in two combiner stages, the colour in the first and alpha in the
 * second, or it writes the texture as it is with the vertices' alpha. Neither
 * is a state that ps_simple knows. Each such draw ran the general program,
 * with the border mixed in by hand: 3.5 ms for 640x480 on the Mali-G31, where
 * a plain copy takes less than one, and up to four of them in a frame
 * (23 December).
 *
 * sands_copy_kind names the two states; sands_copy_words says the same in the
 * words of ps_simple, so that the one-stage programs (fast_ps.h), ready or
 * not, draw the same pixels. */
#ifndef SANDS_SCREEN_COPY_H
#define SANDS_SCREEN_COPY_H
#include <stdint.h>
#include <string.h>

enum { SANDS_COPY_NONE, SANDS_COPY_TINTED, SANDS_COPY_PLAIN };

static inline int sands_copy_kind(const HwPsConst *p)
{
    static const uint32_t tint_colour[4] = {0xC8C40000u, 0, 0x000000C0u, 0},    /* R0 = T0 * V0 */
                          tint_alpha[4] = {0, 0xD4301010u, 0, 0x000000C0u},     /* R0.a = V0.a */
                          plain[4] = {0x08200000u, 0x14200000u, 0xC00u, 0xC00u}; /* R0 = T0, R0.a = V0.a */
    if (p->atest[0] || !p->misc[0] || p->misc[3] || (p->misc[1] & 1) ||
        p->ctl[1] != 1 || p->ctl[2] != 12 || p->ctl[3] != 0x1C80 ||
        p->tscale[0][2] <= 0.5f || p->tscale[0][3] > 0.5f) return SANDS_COPY_NONE;
    if ((p->ctl[0] & 255) == 2 && !memcmp(p->cw[0], tint_colour, 16) && !memcmp(p->cw[1], tint_alpha, 16))
        return SANDS_COPY_TINTED;
    return (p->ctl[0] & 255) == 1 && !memcmp(p->cw[0], plain, 16) ? SANDS_COPY_PLAIN : SANDS_COPY_NONE;
}

/* The same draw for ps_simple: texture times vertex colour, a texture whose
 * alpha is one. The border is the sampler's by now. */
static inline void sands_copy_words(HwPsConst *p)
{
    const float x = p->tscale[0][0], y = p->tscale[0][1];
    memset(p, 0, sizeof *p);
    p->cw[0][0] = 0x08040000u; p->cw[0][1] = 0x18140000u; p->cw[0][2] = 0x00000C00u;
    p->ctl[1] = 1; p->ctl[2] = 12;
    p->tscale[0][0] = x; p->tscale[0][1] = y; p->tscale[0][2] = 1.0f;
    p->misc[2] = 1;
}

/* The draw's own copy of the vertices: a plain copy ignores their colour, and
 * coordinates in units of the image spare the program a product. */
static inline void sands_copy_vertices(HwVertex *v, uint32_t count, int kind, float x, float y)
{
    for (uint32_t i = 0; i < count; i++) {
        if (kind == SANDS_COPY_PLAIN) v[i].d0[0] = v[i].d0[1] = v[i].d0[2] = 1.0f;
        v[i].tex[0][0] *= x; v[i].tex[0][1] *= y;
    }
}
#endif
