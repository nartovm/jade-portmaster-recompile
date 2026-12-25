/* Pieces of an object that the title need not draw (elems.inc, cull.inc).
 *
 * cull.h leaves out single draws in the executor, but by then the title has
 * set up their state and written their commands: some 55 us for each on the
 * A35, in the thread that holds the frame in every large room. This asks
 * before that. The executor says once where the vertices of a piece lie and
 * which box they fill; the title checks that nobody has written to them since
 * (writetrack.h) and turns the box with its own matrix.
 *
 * Nothing is taken for granted: with its question the title sends the rows it
 * works out from that matrix, and the executor compares them with the vertex
 * program that ran. This file has no access to either: test_elems.c runs it. */
#ifndef SANDS_ELEMS_H
#define SANDS_ELEMS_H
#include "cull.h"
#include "writetrack.h"
#if defined(__aarch64__)
#include <arm_neon.h>
#endif

enum { SANDS_ELEMS = 2048, SANDS_ELEM_RANGES = 2, SANDS_ELEM_TRIES = 8 };
enum { SANDS_ELEM_NEW, SANDS_ELEM_ASKED, SANDS_ELEM_KNOWN, SANDS_ELEM_REFUSED };
/* why the executor refused: */
enum { SANDS_ELEM_NO_DRAW = 1, SANDS_ELEM_OTHER_DRAW, SANDS_ELEM_LAYOUT, SANDS_ELEM_NO_ROWS, SANDS_ELEM_ROWS, SANDS_ELEM_OPEN, SANDS_ELEM_SPREAD, SANDS_ELEM_EMPTY, SANDS_ELEM_LOOSE, SANDS_ELEM_WHYS };
typedef struct {
    /* read for every piece that is drawn: one line, half of the next */
    uint32_t state;                             /* ASKED: the executor's to write; otherwise the title's */
    uint32_t element, sum;                      /* the title's address of it, and what stood there */
    uint32_t view;                              /* of the last question */
    uint32_t used;                              /* the last view that drew it */
    uint8_t why, tested;                        /* tested: against the depth of the view, nearer wins */
    uint8_t mesh;                               /* drawn from a copy of its corners (mesh.h) */
    int8_t faced;                               /* 0: may show from every side; else the sign of the matrix below */
    float mid[3], half[3];                      /* its box, in the coordinates of its vertices */
    float reach;
    float axis[3], cone, sine;                  /* the way its fronts look, the least cosine to it; sands_elem_turned */
    SandsCullPast past;
    uint16_t part, cut;                         /* the smaller box that was last seen; cut: there are some */
    /* only when it is to be left out */
    uint32_t range[SANDS_ELEM_RANGES][2], ranges, stamp;       /* where the vertices are; the write tracker's clock */
    /* The title's: a piece that is copied has its corners in the level's own
     * array, from number lo on; count 0: somewhere else, they move. */
    uint32_t points, lo, count, arrays, boxed;  /* boxed: mid and half are of these */
    SandsBlock block;
    float box[6];                               /* of the ranges */
    SandsCullRows mine;                         /* the title's rows when it asked */
} __attribute__((aligned(64))) SandsElem;

/* What of the title's structures tells one piece from another. */
static inline uint32_t sands_elem_sum(const uint32_t *w, uint32_t n)
{
    uint32_t s = 0x9E3779B9u;
    for (uint32_t i = 0; i < n; i++) { s = (s ^ w[i]) * 0x85EBCA6Bu; s ^= s >> 15; }
    return s;
}

static inline uint32_t sands_elem_first(uint32_t element) { return (element >> 2) * 2654435761u >> 21; }
/* The place of a piece in the table; the one that was not drawn for longest
 * gives way. One the executor still writes to stays. */
static inline SandsElem *sands_elem_at(SandsElem *t, uint32_t element, uint32_t view)
{
    const uint32_t first = sands_elem_first(element);
    SandsElem *old = NULL;
    for (uint32_t i = 0; i < SANDS_ELEM_TRIES; i++) {
        SandsElem *e = &t[(first + i) & (SANDS_ELEMS - 1)];
        if (e->element == element) return e;
        if (__atomic_load_n(&e->state, __ATOMIC_ACQUIRE) == SANDS_ELEM_ASKED && view - e->view < 256) continue;
        if (!old || view - e->used > view - old->used || (!e->element && old->element)) old = e;
    }
    if (old) {
        memset(old, 0, sizeof *old);
        old->element = element; old->used = view;
    }
    return old;
}

/* Pixels times w, and w, for a point of the piece: m its matrix to the camera
 * (rows of four, the last one the place), f and cx, cy the camera's. */
static inline void sands_elem_rows(SandsCullRows *r, const float *m, float f, float cx, float cy)
{
    for (int i = 0; i < 4; i++) {
        const float x = m[4 * i], y = m[4 * i + 1], w = m[4 * i + 2];
        r->w[i] = w;
        r->x[i] = f * x + cx * w;
        r->y[i] = f * y + cy * w;
    }
}

/* A matrix, ready for the pieces drawn under it: the four edges of the screen
 * and the plane of the eye as functions of a point of the piece, and where the
 * eye is among them. Worked out once for each object. */
typedef float SandsElemF __attribute__((vector_size(16)));
typedef struct {
    float m[16];
    SandsElemF a[4], b[3];                      /* a[0..2] times x y z, a[3]; b the sizes of a[0..2] */
    float eye[3], sign;                         /* sign of the matrix; 0: it has no inverse */
    SandsCullRows rows;
} SandsElemSight;
static inline void sands_elem_sight(SandsElemSight *s, float f, float cx, float cy)
{
    enum { L = -3, T = -3, R = 643, B = 483 };  /* a little wider than the screen */
    sands_elem_rows(&s->rows, s->m, f, cx, cy);
    const float *x = s->rows.x, *y = s->rows.y, *w = s->rows.w;
    for (int i = 0; i < 4; i++) {
        s->a[i] = (SandsElemF){x[i] - L * w[i], R * w[i] - x[i], y[i] - T * w[i], B * w[i] - y[i]};
        for (int k = 0; k < 4 && i < 3; k++) s->b[i][k] = fabsf(s->a[i][k]);
    }
    const float bc[3] = {y[1] * w[2] - y[2] * w[1], y[2] * w[0] - y[0] * w[2], y[0] * w[1] - y[1] * w[0]};
    const float ca[3] = {w[1] * x[2] - w[2] * x[1], w[2] * x[0] - w[0] * x[2], w[0] * x[1] - w[1] * x[0]};
    const float ab[3] = {x[1] * y[2] - x[2] * y[1], x[2] * y[0] - x[0] * y[2], x[0] * y[1] - x[1] * y[0]};
    const float d = x[0] * bc[0] + x[1] * bc[1] + x[2] * bc[2];
    s->sign = d > 1e-12f ? 1 : d < -1e-12f ? -1 : 0;
    for (int i = 0; i < 3; i++) s->eye[i] = s->sign ? -(x[3] * bc[i] + y[3] * ca[i] + w[3] * ab[i]) / d : 0;
}

/* Whether both put the corners of a box in the same place: 1 yes, 0 no, -1 too
 * few of them lie before the eye. */
static inline int sands_elem_agree(const SandsCullRows *a, const SandsCullRows *b, const float *box)
{
    int same = 0;
    for (int k = 0; k < 8; k++) {
        const float v[3] = {box[k & 1 ? 3 : 0], box[k & 2 ? 4 : 1], box[k & 4 ? 5 : 2]};
#define SANDS_ELEM_ON(r, c) ((r)->c[0] * v[0] + (r)->c[1] * v[1] + (r)->c[2] * v[2] + (r)->c[3])
        const float w = SANDS_ELEM_ON(a, w), u = SANDS_ELEM_ON(b, w);
        if (!(fabsf(w - u) <= 0.002f * (fabsf(w) + fabsf(u)) + 0.002f)) return 0;
        if (!(w > 0.1f)) continue;
        const float x = SANDS_ELEM_ON(a, x) / w, y = SANDS_ELEM_ON(a, y) / w, dx = SANDS_ELEM_ON(b, x) / u - x, dy = SANDS_ELEM_ON(b, y) / u - y;
#undef SANDS_ELEM_ON
        if (!(fabsf(dx) <= 1.5f + 0.002f * fabsf(x)) || !(fabsf(dy) <= 1.5f + 0.002f * fabsf(y))) return 0;
        same++;
    }
    return same >= 4 ? 1 : -1;
}

/* Which way the fronts of a piece look, from its triangles as sands_cull_turned
 * reads them (front too). A wall, a floor, a side of a pillar: a narrow cone. */
static inline int sands_elem_face(SandsElem *e, const SandsCullRows *r, const uint8_t *from, uint32_t stride, const uint16_t *index, uint32_t n, int strip, int front)
{
    const uint32_t step = strip ? 1 : 3, count = n < 3 ? 0 : (n - 3) / step + 1;
    const float *a = r->x, *b = r->y, *c = r->w;
    const float d = a[0] * (b[1] * c[2] - b[2] * c[1]) + a[1] * (b[2] * c[0] - b[0] * c[2]) + a[2] * (b[0] * c[1] - b[1] * c[0]);
    const float mid[3] = {0.5f * (e->box[0] + e->box[3]), 0.5f * (e->box[1] + e->box[4]), 0.5f * (e->box[2] + e->box[5])};
    const float sign = (d > 0) == (front > 0) ? -1.0f : 1.0f;
    float l;
    e->faced = 0;
    if (!(fabsf(d) > 1e-12f)) return 0;
    for (int pass = 0; pass < 2; pass++) {
        if (!pass) e->axis[0] = e->axis[1] = e->axis[2] = 0;
        else {
            l = sqrtf(e->axis[0] * e->axis[0] + e->axis[1] * e->axis[1] + e->axis[2] * e->axis[2]);
            if (!(l > 1e-3f)) return 0;
            for (int i = 0; i < 3; i++) e->axis[i] /= l;
            e->cone = 1; e->reach = -INFINITY;
        }
        for (uint32_t t = 0; t < count; t++) {
            const uint16_t *v = index + (size_t)t * step;
            float p[3], q[3], s[3];
            if (v[0] == v[1] || v[1] == v[2] || v[0] == v[2]) continue;
            memcpy(p, from + (size_t)v[0] * stride, 12); memcpy(q, from + (size_t)v[1] * stride, 12); memcpy(s, from + (size_t)v[2] * stride, 12);
            for (int i = 0; i < 3; i++) { q[i] -= p[i]; s[i] -= p[i]; }
            float m[3] = {q[1] * s[2] - q[2] * s[1], q[2] * s[0] - q[0] * s[2], q[0] * s[1] - q[1] * s[0]};
            l = sqrtf(m[0] * m[0] + m[1] * m[1] + m[2] * m[2]);
            if (!(l > 1e-9f)) continue;                         /* no area: nothing to be seen of it */
            l = (strip && t & 1 ? -sign : sign) / l;
            for (int i = 0; i < 3; i++) m[i] *= l;
            if (!pass) { for (int i = 0; i < 3; i++) e->axis[i] += m[i]; continue; }
            e->cone = fminf(e->cone, m[0] * e->axis[0] + m[1] * e->axis[1] + m[2] * e->axis[2]);
            e->reach = fmaxf(e->reach, m[0] * (mid[0] - p[0]) + m[1] * (mid[1] - p[1]) + m[2] * (mid[2] - p[2]));
        }
    }
    if (!(e->cone > 0.1f) || !(e->reach > -1e6f && e->reach < 1e6f)) return 0;
    e->sine = sqrtf(fmaxf(0, 1 - e->cone * e->cone));
    e->faced = d > 0 ? 1 : -1;
    return 1;
}
/* 1: the eye is behind every triangle. The farthest any front can look
 * towards it is the edge of the cone; reach is how far the triangles stand
 * out from the middle of the box. */
static inline int sands_elem_turned(const SandsElem *e, const SandsElemSight *s, const float *mid)
{
    const float to[3] = {s->eye[0] - mid[0], s->eye[1] - mid[1], s->eye[2] - mid[2]};
    const float along = to[0] * e->axis[0] + to[1] * e->axis[1] + to[2] * e->axis[2];
    if (along + e->reach >= 0 || s->sign != (float)e->faced) return 0;      /* before the middle of its fronts */
    const float far = to[0] * to[0] + to[1] * to[1] + to[2] * to[2], l = sqrtf(far);
    const float most = along * e->cone + (e->sine > 0 ? sqrtf(fmaxf(0, far - along * along)) * e->sine : 0);
    return most + e->reach < -0.01f - 0.002f * l;
}

/* The corners a draw of the piece the title is asking about takes. */
static inline void sands_elem_corners(SandsElem *e, uint32_t level, uint32_t points, uint32_t lo, uint32_t count)
{
    const uint32_t hi = lo + count;
    if (!points || points != level || !count) { e->arrays = 2; return; }                /* 2: once and for all */
    if (e->arrays == 2) return;
    if (!e->arrays) { e->arrays = 1; e->points = points; e->lo = lo; e->count = count; return; }
    if (lo < e->lo) { e->count += e->lo - lo; e->lo = lo; }
    if (hi > e->lo + e->count) e->count = hi - e->lo;
}

static inline void sands_elem_place(const float *box, float *mid, float *half)
{
    for (int i = 0; i < 3; i++) { mid[i] = 0.5f * (box[i] + box[i + 3]); half[i] = 0.5f * (box[i + 3] - box[i]); }
}
/* Whether a box lies on the outer side of one edge, or behind the eye. */
static inline int sands_elem_beyond(const SandsElemSight *s, const float *mid, const float *half)
{
    const SandsElemF most = s->a[0] * mid[0] + s->a[1] * mid[1] + s->a[2] * mid[2] + s->a[3] + s->b[0] * half[0] + s->b[1] * half[1] + s->b[2] * half[2];
    const float *w = s->rows.w;
#if defined(__aarch64__)
    if (vminvq_f32((float32x4_t)most) < 0) return 1;
#else
    if (most[0] < 0 || most[1] < 0 || most[2] < 0 || most[3] < 0) return 1;
#endif
    return w[0] * mid[0] + w[1] * mid[1] + w[2] * mid[2] + w[3] + fabsf(w[0]) * half[0] + fabsf(w[1]) * half[1] + fabsf(w[2]) * half[2] < 0;
}
/* 1 beyond the edges of a screen of 640x480, 3 only its backs are towards it,
 * 2 behind what `now` shows in two views in a row (NULL: not asked), 0 to be
 * drawn. parts: its smaller boxes, for a piece strewn about a room. The last costs the most and says so least often: a piece that was
 * seen is asked about in every fourth view. */
static inline int sands_elem_gone(SandsElem *e, const SandsCullParts *parts, const SandsElemSight *s, const float *now, uint32_t view, uint32_t sure)
{
    static const SandsCullEdges edges = {-3, -3, 643, 483};
    if (sands_elem_beyond(s, e->mid, e->half)) return 1;
    if (e->faced && !e->mesh && sands_elem_turned(e, s, e->mid)) return 3;
    if (now && e->tested && (e->past.hidden + 1 == view || e->past.hidden == view || !((view + (e->element >> 4)) & 3))) {
        const float box[6] = {e->mid[0] - e->half[0], e->mid[1] - e->half[1], e->mid[2] - e->half[2], e->mid[0] + e->half[0], e->mid[1] + e->half[1], e->mid[2] + e->half[2]};
        if (sands_cull_behind(&s->rows, box, now) || (e->cut && !e->mesh && parts && sands_cull_scattered(&s->rows, parts, &edges, now, &e->part))) return sands_cull_again(&e->past, view) >= sure ? 2 : 0;
        e->past.seen = view;
    }
    return 0;
}
#endif
