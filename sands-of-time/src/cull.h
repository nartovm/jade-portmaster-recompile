/* Single draws that cannot change a pixel (cull.inc, cull.py).
 *
 * The title tests whole objects against the edges of the screen, hidden.h
 * tests them against the walls. But an object is a dozen meshes, one for each
 * material: of the draws that still reached the GPU 37% changed no pixel in
 * map 3301, 47% in 1401 and 55% in 5102 (24 December), a third of them beyond
 * the edges, the rest behind something. Each costs the executor and the
 * encoder some 35,000 cycles apiece and the GPU its vertices.
 *
 * The box of a mesh in its own coordinates is known once its vertices are in
 * the GPU's store. A vertex program that begins with "m4x4 oPos, v0, c[k]"
 * says where the box lies on the screen: without running it, from four rows
 * of constants. This file has no access to the renderer: test_cull.c runs it. */
#ifndef SANDS_CULL_H
#define SANDS_CULL_H
#include <math.h>
#include <stdint.h>
#include <string.h>

typedef struct { float x[4], y[4], w[4]; } SandsCullRows;     /* pixels times w, and w, from (x y z 1) */

/* The direct record fixes the primitive and indices. Only an all-back
 * result costs a complete walk. A visible mesh already remembers a front. */
typedef struct {
    uint32_t offset, stride, stamp;
    int front;                          /* zero until all triangles showed their backs */
    SandsCullRows rows;
} SandsCullBack;

/* The rows of a program: the first of four constants, and what the assembler
 * ends each program with, oPos.xyz = r12 * c[scale] and r12 / w + c[offset].
 * 0 when it is not made like that. The words are the chip's, the last
 * instruction has its final bit.
 *
 * The Two Thrones first moves the vertex along its normal, r = v2 * c[lift].w
 * + v0, and turns r instead of v0. The number is nearly always 0: the rows
 * hold while it is. lift: which constant that is, -1 for none. */
typedef struct { int16_t row, scale, offset, lift; } SandsCullPlaces;
static inline uint32_t sands_cull_bits(uint32_t word, uint32_t at, uint32_t count) { return word >> at & ((1u << count) - 1); }
static inline int sands_cull_program(const uint32_t (*p)[4], uint32_t count, SandsCullPlaces *to)
{
    int row[4] = {-1, -1, -1, -1}, scale = -1, offset = -1;
    int moved = -1, by = -1, base = -1, lift = -1, turned = 0;      /* r[moved] = v * c[by].w; r[base] = that + v0; the rows turn r[base] */
    for (uint32_t i = 0; i < count; i++) {
        const uint32_t *w = p[i];
        const uint32_t mac = sands_cull_bits(w[1], 21, 4), out_mask = sands_cull_bits(w[3], 12, 4);
        const uint32_t temp = sands_cull_bits(w[3], 20, 4), temp_mask = sands_cull_bits(w[3], 24, 4);
        uint32_t mask = 0;
        /* A write to the position: output 0, or register 12, which is the same. */
        if (sands_cull_bits(w[3], 11, 1) && !sands_cull_bits(w[3], 3, 8) && out_mask) {
            if (sands_cull_bits(w[3], 2, 1)) return 0;        /* from the other unit */
            mask |= out_mask;
        }
        if (temp == 12) mask |= temp_mask;
        {
            const uint32_t ilu = sands_cull_bits(w[1], 25, 3), plain = !sands_cull_bits(w[1], 8, 1) && sands_cull_bits(w[1], 0, 8) == 0x1B;
            const uint32_t reg_c = sands_cull_bits(w[2], 0, 2) << 2 | sands_cull_bits(w[3], 30, 2), plain_c = !sands_cull_bits(w[2], 10, 1) && sands_cull_bits(w[2], 2, 8) == 0x1B;
            const int to = mac && mac != 13 && temp_mask ? (int)temp : -1;
            int sum = -1, times = -1;
            if (mac == 2 && temp_mask == 15 && temp < 12 && plain && sands_cull_bits(w[2], 26, 2) == 2 && sands_cull_bits(w[1], 9, 4) && sands_cull_bits(w[2], 11, 2) == 3 &&
                sands_cull_bits(w[2], 17, 8) == 0xFF && !sands_cull_bits(w[2], 25, 1) && !sands_cull_bits(w[3], 1, 1)) times = (int)sands_cull_bits(w[1], 13, 8);
            if (mac == 3 && temp_mask == 15 && temp < 12 && moved >= 0 && plain && plain_c && !sands_cull_bits(w[1], 9, 4)) {
                const uint32_t mux_a = sands_cull_bits(w[2], 26, 2), mux_c = sands_cull_bits(w[3], 28, 2);
                if ((mux_a == 1 && (int)sands_cull_bits(w[2], 28, 4) == moved && mux_c == 2) || (mux_a == 2 && mux_c == 1 && (int)reg_c == moved)) sum = by;
            }
            if (ilu && sands_cull_bits(w[3], 16, 4)) {             /* the second unit writes a register as well */
                const int also = mac ? 1 : (int)temp;
                if (also == moved) moved = -1;
                if (also == base) base = -1;
            }
            if (to >= 0 && to == moved) moved = -1;
            if (to >= 0 && to == base) base = -1;
            if (times >= 0) { moved = to; by = times; }
            if (sum >= 0) { base = to; lift = sum; }
        }
        if (mask && mac == 7) {                                /* DP4 */
            const uint32_t mux_a = sands_cull_bits(w[2], 26, 2), mux_b = sands_cull_bits(w[2], 11, 2);
            const uint32_t swz_a = w[1] & 0xFF, swz_b = sands_cull_bits(w[2], 17, 8);
            const uint32_t minus = sands_cull_bits(w[1], 8, 1) | sands_cull_bits(w[2], 25, 1);
            const int at = mask == 8 ? 0 : mask == 4 ? 1 : mask == 2 ? 2 : mask == 1 ? 3 : -1;
            const int straight = ((mux_a == 2 && mux_b == 3) || (mux_a == 3 && mux_b == 2)) && !sands_cull_bits(w[1], 9, 4);
            const int through = base >= 0 && ((mux_a == 1 && (int)sands_cull_bits(w[2], 28, 4) == base && mux_b == 3) || (mux_a == 3 && mux_b == 1 && (int)sands_cull_bits(w[2], 13, 4) == base));
            if (at < 0 || minus || swz_a != 0x1B || swz_b != 0x1B || !(straight || through) || sands_cull_bits(w[3], 1, 1) || row[at] >= 0) return 0;
            turned |= through ? 2 : 1;
            row[at] = (int)sands_cull_bits(w[1], 13, 8);
        } else if (mask & 13) {                                /* z may be anything */
            const uint32_t c = sands_cull_bits(w[1], 13, 8), relative = sands_cull_bits(w[3], 1, 1);
            if (row[0] < 0 || row[1] < 0 || row[3] < 0 || (mask & 1) || relative || offset >= 0 || (mask & 12) != 12) return 0;
            if (mac == 2 && scale < 0 && sands_cull_bits(w[2], 26, 2) == 1 && sands_cull_bits(w[2], 28, 4) == 12 && sands_cull_bits(w[2], 11, 2) == 3) scale = (int)c;
            else if (mac == 4 && scale >= 0 && sands_cull_bits(w[2], 26, 2) == 1 && sands_cull_bits(w[2], 28, 4) == 12 && sands_cull_bits(w[3], 28, 2) == 3) offset = (int)c;
            else return 0;
        }
        if (w[3] & 1) break;
    }
    if (offset < 0 || row[1] != row[0] + 1 || row[3] != row[0] + 3 || turned == 3) return 0;
    *to = (SandsCullPlaces){(int16_t)row[0], (int16_t)scale, (int16_t)offset, (int16_t)(turned == 2 ? lift : -1)};
    return 1;
}

static inline void sands_cull_rows(SandsCullRows *r, const float (*c)[4], const SandsCullPlaces *at)
{
    const float *scale = c[at->scale], *offset = c[at->offset];
    const int k = at->row;
    for (int i = 0; i < 4; i++) {
        r->w[i] = c[k + 3][i];
        r->x[i] = c[k][i] * scale[0] + c[k + 3][i] * offset[0];
        r->y[i] = c[k + 1][i] * scale[1] + c[k + 3][i] * offset[1];
    }
}

/* Rows for a program that is not made as sands_cull_program expects, from
 * where it puts six points around `at`: each {x, y, -, w} of at, at + size in
 * x, in y, in z, in all three, and at - size in x and z. 0: these are not the
 * places a matrix puts them. */
static inline void sands_cull_probe(float to[6][3], const float *at, float size)
{
    for (int k = 0; k < 6; k++)
        for (int i = 0; i < 3; i++) to[k][i] = at[i] + size * (k == 5 ? (float)(i == 1) - 1 : (float)(k == 4 || k == i + 1));
}
static inline int sands_cull_fit(SandsCullRows *r, const float *at, float size, const float pos[6][4])
{
    float v[6][3];
    for (int k = 0; k < 6; k++) {
        const float w = pos[k][3];
        if (!(fabsf(w) > 1e-3f && fabsf(w) < 1e6f) || !(fabsf(pos[k][0]) < 1e7f) || !(fabsf(pos[k][1]) < 1e7f)) return 0;
        v[k][0] = pos[k][0] * w; v[k][1] = pos[k][1] * w; v[k][2] = w;
    }
    float *row[3] = {r->x, r->y, r->w};
    for (int c = 0; c < 3; c++) {
        for (int i = 0; i < 3; i++) row[c][i] = (v[i + 1][c] - v[0][c]) / size;
        row[c][3] = v[0][c] - row[c][0] * at[0] - row[c][1] * at[1] - row[c][2] * at[2];
    }
    for (int k = 4; k < 6; k++) {
        float p[3], to[6][3];
        sands_cull_probe(to, at, size);
        memcpy(p, to[k], 12);
        const float w = r->w[0] * p[0] + r->w[1] * p[1] + r->w[2] * p[2] + r->w[3];
        const float x = r->x[0] * p[0] + r->x[1] * p[1] + r->x[2] * p[2] + r->x[3], y = r->y[0] * p[0] + r->y[1] * p[1] + r->y[2] * p[2] + r->y[3];
        if (!(fabsf(w - v[k][2]) <= 1e-3f * (fabsf(w) + size)) || !(fabsf(x - v[k][0]) <= 0.5f * (fabsf(w) + 1)) || !(fabsf(y - v[k][1]) <= 0.5f * (fabsf(w) + 1))) return 0;
    }
    return 1;
}

/* How a mesh fared: the last frame in which the map hid it, and in which it
 * did not. One list may be drawn at several places in a frame: it is left out
 * only where hidden, and only when nothing of it was seen the frame before. */
#ifndef SANDS_CULL_PAST
#define SANDS_CULL_PAST
typedef struct { uint32_t hidden, seen, run; } SandsCullPast;
#endif
/* frame: goes up by one from view to view. */
static inline uint32_t sands_cull_again(SandsCullPast *at, uint32_t frame)
{
    if (at->hidden != frame) {
        at->run = at->hidden + 1 == frame && at->seen != at->hidden ? at->run + 1 : 1;
        at->hidden = frame;
    }
    return at->seen == frame ? 0 : at->run;
}

/* Whether to look behind what a draw stands at all. That costs the executor
 * some 3 us, a tenth of what the draw costs, and most draws are seen for long:
 * those are asked about in every fourth view, the hidden ones in each. */
static inline int sands_cull_due(const SandsCullPast *at, uint32_t frame, uint32_t spread)
{
    return at->hidden == frame || at->hidden + 1 == frame || !((frame + spread) & 3);
}

typedef struct { float left, top, right, bottom; } SandsCullEdges;
/* 1: the whole box lies on the outer side of one edge, or behind the eye. A
 * point can be seen only where x >= left * w and so on, and w > 0. */
static inline int sands_cull_beyond(const SandsCullRows *r, const float *box, const SandsCullEdges *e)
{
    float c[3], h[3];
    for (int i = 0; i < 3; i++) { c[i] = 0.5f * (box[i] + box[i + 3]); h[i] = 0.5f * (box[i + 3] - box[i]); }
#define SANDS_CULL_MOST(a0, a1, a2, a3) \
    ((a0) * c[0] + (a1) * c[1] + (a2) * c[2] + (a3) + fabsf(a0) * h[0] + fabsf(a1) * h[1] + fabsf(a2) * h[2])
#define SANDS_CULL_EDGE(s, v, at) \
    SANDS_CULL_MOST(s (r->v[0] - (at) * r->w[0]), s (r->v[1] - (at) * r->w[1]), s (r->v[2] - (at) * r->w[2]), s (r->v[3] - (at) * r->w[3]))
    return SANDS_CULL_EDGE(+, x, e->left) < 0 || SANDS_CULL_EDGE(-, x, e->right) < 0 ||
           SANDS_CULL_EDGE(+, y, e->top) < 0 || SANDS_CULL_EDGE(-, y, e->bottom) < 0 ||
           SANDS_CULL_MOST(r->w[0], r->w[1], r->w[2], r->w[3]) < 0;
#undef SANDS_CULL_EDGE
#undef SANDS_CULL_MOST
}

/* 1: every cell under the box, and one more around it, shows something nearer
 * than the whole box. now: distances by cells of 8 pixels, 80x60, as hidden.h
 * has them for this camera; not above 0: not known. */
static inline int sands_cull_behind(const SandsCullRows *r, const float *box, const float *now)
{
    enum { CELL = 8, W = 80, H = 60 };
    float lx = INFINITY, ly = INFINITY, hx = -INFINITY, hy = -INFINITY, near = INFINITY;
    int x0, y0, x1, y1;
    for (int k = 0; k < 8; k++) {
        const float x = box[k & 1 ? 3 : 0], y = box[k & 2 ? 4 : 1], z = box[k & 4 ? 5 : 2];
        const float w = r->w[0] * x + r->w[1] * y + r->w[2] * z + r->w[3];
        if (!(w > 0.25f)) return 0;
        const float q = 1.0f / w, px = (r->x[0] * x + r->x[1] * y + r->x[2] * z + r->x[3]) * q,
                    py = (r->y[0] * x + r->y[1] * y + r->y[2] * z + r->y[3]) * q;
        lx = fminf(lx, px); hx = fmaxf(hx, px); ly = fminf(ly, py); hy = fmaxf(hy, py);
        near = fminf(near, w);
    }
    if (!(lx > -1e6f && ly > -1e6f && hx < 1e6f && hy < 1e6f)) return 0;
    x0 = (int)floorf(lx / CELL) - 1; x1 = (int)floorf(hx / CELL) + 1;
    y0 = (int)floorf(ly / CELL) - 1; y1 = (int)floorf(hy / CELL) + 1;
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > W - 1) x1 = W - 1;
    if (y1 > H - 1) y1 = H - 1;
    if (x0 > x1 || y0 > y1) return 0;               /* beyond the edges: not this one's to say */
    near = near * 0.995f - 0.02f;
    for (int y = y0; y <= y1; y++)
        for (int x = x0; x <= x1; x++) {
            const float d = now[y * W + x];
            if (!(d > 0 && d < near)) return 0;
        }
    return 1;
}

/* 1: every triangle of a mesh shows its back, and the chip draws only fronts.
 * On the screen a triangle turns the way the determinant of its corners' x, y
 * and w says: the rows' own determinant times the volume that it spans with
 * the eye. front: 1 when fronts are clockwise on the screen (y down), or -1.
 * first: a triangle that showed its front before, tried first: for a mesh that
 * is seen the answer costs one triangle. */
static inline int sands_cull_turned(const SandsCullRows *r, const uint8_t *from, uint32_t stride, const uint16_t *index,
                                    uint32_t n, int strip, int front, uint16_t *first)
{
    const float *a = r->x, *b = r->y, *c = r->w;
    const float bc[3] = {b[1] * c[2] - b[2] * c[1], b[2] * c[0] - b[0] * c[2], b[0] * c[1] - b[1] * c[0]};
    const float ca[3] = {c[1] * a[2] - c[2] * a[1], c[2] * a[0] - c[0] * a[2], c[0] * a[1] - c[1] * a[0]};
    const float ab[3] = {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]};
    const float d = a[0] * bc[0] + a[1] * bc[1] + a[2] * bc[2];
    const uint32_t step = strip ? 1 : 3, count = n < 3 ? 0 : (n - 3) / step + 1;
    float eye[3], sign;
    if (!count || !(fabsf(d) > 1e-12f)) return 0;
    for (int i = 0; i < 3; i++) eye[i] = -(a[3] * bc[i] + b[3] * ca[i] + c[3] * ab[i]) / d;
    sign = (d > 0) == (front > 0) ? 1.0f : -1.0f;
    for (uint32_t k = 0, t = *first < count ? *first : 0; k < count; k++, t = t + 1 == count ? 0 : t + 1) {
        const uint16_t *v = index + (size_t)t * step;
        float p[3], q[3], s[3];
        if (v[0] == v[1] || v[1] == v[2] || v[0] == v[2]) continue;
        memcpy(p, from + (size_t)v[0] * stride, 12); memcpy(q, from + (size_t)v[1] * stride, 12); memcpy(s, from + (size_t)v[2] * stride, 12);
        for (int i = 0; i < 3; i++) { q[i] -= p[i]; s[i] -= p[i]; p[i] -= eye[i]; }
        const float volume = p[0] * (q[1] * s[2] - q[2] * s[1]) + p[1] * (q[2] * s[0] - q[0] * s[2]) + p[2] * (q[0] * s[1] - q[1] * s[0]);
        const float size = (fabsf(p[0]) + fabsf(p[1]) + fabsf(p[2])) * (fabsf(q[0]) + fabsf(q[1]) + fabsf(q[2])) * (fabsf(s[0]) + fabsf(s[1]) + fabsf(s[2]));
        /* edge on counts as seen, and so does what is no number */
        if (!((strip && t & 1 ? -volume : volume) * sign < -2e-5f * size)) { *first = t < 65535 ? (uint16_t)t : 0; return 0; }
    }
    return 1;
}

/* The cells of 8 pixels under a box, one more on each side, and the least and
 * greatest distance of its corners. Of a box that reaches behind the eye it is
 * the part before it: its corners there, and where its edges come through. */
#define SANDS_CULL_EYE 0.05f
static inline void sands_cull_span(float lx, float ly, float hx, float hy, int16_t cells[4])
{
#define SANDS_CULL_CELL(v, most) (int16_t)((v) < least ? least : (v) > (most) ? (most) : (v))
    int least = 0;
    if (!(lx <= hx)) { cells[0] = 80; cells[1] = 60; cells[2] = cells[3] = 0; return; }      /* all of it behind */
    cells[0] = SANDS_CULL_CELL(floorf(lx / 8) - 1, 80); cells[1] = SANDS_CULL_CELL(floorf(ly / 8) - 1, 60);
    least = -1;                                     /* wholly beyond the left or the upper edge: no cells */
    cells[2] = SANDS_CULL_CELL(floorf(hx / 8) + 1, 79); cells[3] = SANDS_CULL_CELL(floorf(hy / 8) + 1, 59);
#undef SANDS_CULL_CELL
}
static inline void sands_cull_cells(const SandsCullRows *r, const float *box, int16_t cells[4], float *near, float *far)
{
    float lx = INFINITY, ly = INFINITY, hx = -INFINITY, hy = -INFINITY, at[8][3];
    *near = INFINITY; *far = 0;
    for (int k = 0; k < 8; k++) {
        const float x = box[k & 1 ? 3 : 0], y = box[k & 2 ? 4 : 1], z = box[k & 4 ? 5 : 2];
        at[k][0] = r->x[0] * x + r->x[1] * y + r->x[2] * z + r->x[3];
        at[k][1] = r->y[0] * x + r->y[1] * y + r->y[2] * z + r->y[3];
        at[k][2] = r->w[0] * x + r->w[1] * y + r->w[2] * z + r->w[3];
        *far = fmaxf(*far, at[k][2]);
    }
#define SANDS_CULL_POINT(X, Y, W) do { \
        const float w_ = (W), q_ = 1.0f / w_, x_ = (X) * q_, y_ = (Y) * q_; \
        lx = fminf(lx, x_); hx = fmaxf(hx, x_); ly = fminf(ly, y_); hy = fmaxf(hy, y_); *near = fminf(*near, w_); \
    } while (0)
    for (int k = 0; k < 8; k++) {
        if (at[k][2] > SANDS_CULL_EYE) SANDS_CULL_POINT(at[k][0], at[k][1], at[k][2]);
        for (int side = 1; side < 8; side <<= 1) {              /* the edges, each once */
            const float *a = at[k], *b = at[k | side];
            if (k & side || (a[2] > SANDS_CULL_EYE) == (b[2] > SANDS_CULL_EYE)) continue;
            const float t = (SANDS_CULL_EYE - a[2]) / (b[2] - a[2]);
            SANDS_CULL_POINT(a[0] + t * (b[0] - a[0]), a[1] + t * (b[1] - a[1]), SANDS_CULL_EYE);
        }
    }
#undef SANDS_CULL_POINT
    sands_cull_span(lx, ly, hx, hy, cells);
}

/* Triangles whose corners the vertex program itself has placed: x and y on the
 * screen, w the distance. x * w and y * w run evenly along an edge even where
 * it passes the eye, so the part before the eye is found as above. */
typedef struct { float lx, ly, hx, hy, near, far; } SandsCullSpan;
#define SANDS_CULL_NOTHING {INFINITY, INFINITY, -INFINITY, -INFINITY, INFINITY, 0}
static inline void sands_cull_spot(SandsCullSpan *s, float x, float y, float w)
{
    s->lx = fminf(s->lx, x); s->hx = fmaxf(s->hx, x); s->ly = fminf(s->ly, y); s->hy = fmaxf(s->hy, y);
    s->near = fminf(s->near, w); s->far = fmaxf(s->far, w);
}
static inline void sands_cull_corners(SandsCullSpan *s, const float *const at[3])
{
    for (int k = 0; k < 3; k++) {
        const float *a = at[k], *b = at[(k + 1) % 3];
        if (a[2] > SANDS_CULL_EYE) sands_cull_spot(s, a[0], a[1], a[2]);
        if ((a[2] > SANDS_CULL_EYE) == (b[2] > SANDS_CULL_EYE)) continue;
        const float t = (SANDS_CULL_EYE - a[2]) / (b[2] - a[2]);
        const float x = a[0] * a[2] + t * (b[0] * b[2] - a[0] * a[2]), y = a[1] * a[2] + t * (b[1] * b[2] - a[1] * a[2]);
        sands_cull_spot(s, x / SANDS_CULL_EYE, y / SANDS_CULL_EYE, SANDS_CULL_EYE);
    }
}
/* Triangle t of n indices in the chip's way `prim`: which three they are, 0 at the end. */
static inline int sands_cull_triangle(uint32_t prim, uint32_t n, uint32_t t, uint32_t v[3])
{
    switch (prim) {
    case 5: v[0] = 3 * t; v[1] = v[0] + 1; v[2] = v[0] + 2; break;                              /* single ones */
    case 6: case 9: v[0] = t; v[1] = t + 1; v[2] = t + 2; break;                                /* strips, also of quads */
    case 7: case 10: v[0] = 0; v[1] = t + 1; v[2] = t + 2; break;                               /* a fan, a polygon */
    case 8: v[0] = t / 2 * 4; v[1] = v[0] + 1 + (t & 1); v[2] = v[1] + 1; return v[0] + 3 < n;  /* quads */
    default: return 0;
    }
    return v[2] < n;
}

/* A mesh as a few smaller boxes that hold all its triangles between them: a
 * room's plants and stains are one mesh, and its one box is the whole room. */
enum { SANDS_CULL_PARTS = 48 };
typedef struct { uint32_t n; float box[SANDS_CULL_PARTS][6]; } SandsCullParts;
static inline float sands_cull_joined(const float *a, const float *b)      /* the sides of both in one */
{
    float s = 0;
    for (int i = 0; i < 3; i++) s += fmaxf(a[i + 3], b[i + 3]) - fminf(a[i], b[i]);
    return s;
}
/* from: vertex 0. strip: a triangle strip, otherwise single triangles. */
static inline void sands_cull_cut(SandsCullParts *to, const float *whole, const uint8_t *from, uint32_t stride,
                                  const uint16_t *index, uint32_t n, int strip)
{
    const float most = sands_cull_joined(whole, whole) * (1.0f / 16);
    to->n = 0;
    for (uint32_t t = 0; t + 2 < n; t += strip ? 1 : 3) {
        const uint32_t v[3] = {index[t], index[t + 1], index[t + 2]};
        float b[6] = {INFINITY, INFINITY, INFINITY, -INFINITY, -INFINITY, -INFINITY}, least = INFINITY;
        uint32_t at = to->n;
        if (v[0] == v[1] || v[1] == v[2] || v[0] == v[2]) continue;
        for (int k = 0; k < 3; k++) {
            float p[3];
            memcpy(p, from + (size_t)v[k] * stride, 12);
            for (int i = 0; i < 3; i++) { b[i] = fminf(b[i], p[i]); b[i + 3] = fmaxf(b[i + 3], p[i]); }
        }
        for (uint32_t k = to->n; k-- > 0;) {                  /* the last ones first: neighbours follow each other */
            const float both = sands_cull_joined(to->box[k], b), more = both - sands_cull_joined(to->box[k], to->box[k]);
            if (both <= most || more <= 0) { at = k; break; }
            if (to->n == SANDS_CULL_PARTS && more < least) { least = more; at = k; }
        }
        if (at == to->n) memcpy(to->box[to->n++], b, sizeof b);
        else for (int i = 0; i < 3; i++) { to->box[at][i] = fminf(to->box[at][i], b[i]); to->box[at][i + 3] = fmaxf(to->box[at][i + 3], b[i + 3]); }
    }
}

/* 1: each of the smaller boxes lies beyond an edge or behind something, so the
 * mesh between them does. first: the one that was seen before, tried first: a
 * mesh that is seen costs one box. */
static inline int sands_cull_scattered(const SandsCullRows *r, const SandsCullParts *p, const SandsCullEdges *e, const float *now, uint16_t *first)
{
    for (uint32_t k = 0, i = *first < p->n ? *first : 0; k < p->n; k++, i = i + 1 == p->n ? 0 : i + 1)
        if (!sands_cull_beyond(r, p->box[i], e) && !sands_cull_behind(r, p->box[i], now)) { *first = (uint16_t)i; return 0; }
    return p->n > 0;
}

/* The box of `n` positions, three floats each. */
static inline void sands_cull_points(float *box, const uint8_t *from, uint32_t n)
{
    typedef float F __attribute__((vector_size(16)));
    typedef int32_t I __attribute__((vector_size(16)));
    F lo = {INFINITY, INFINITY, INFINITY, 0}, hi = {-INFINITY, -INFINITY, -INFINITY, 0};
    for (uint32_t i = 0; i < n; i++, from += 12) {
        F p = {0, 0, 0, 0};
        memcpy(&p, from, 12);
        const I less = p < lo, more = p > hi;
        lo = (F)(((I)p & less) | ((I)lo & ~less));
        hi = (F)(((I)p & more) | ((I)hi & ~more));
    }
    memcpy(box, &lo, 12);
    memcpy(box + 3, &hi, 12);
}
#endif
