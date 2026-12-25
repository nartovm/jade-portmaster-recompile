/* elems.h: the title's rows say what the camera sees, and no piece with a point on the screen is left out. */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include "elems.h"

static float rnd(float a, float b) { return a + (b - a) * (float)rand() / (float)RAND_MAX; }
static void turn(float m[16])
{
    float a[3], b[3], c[3], l;
    do { for (int i = 0; i < 3; i++) a[i] = rnd(-1, 1); l = sqrtf(a[0] * a[0] + a[1] * a[1] + a[2] * a[2]); } while (l < 0.2f);
    for (int i = 0; i < 3; i++) a[i] /= l;
    do {
        for (int i = 0; i < 3; i++) b[i] = rnd(-1, 1);
        l = a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
        for (int i = 0; i < 3; i++) b[i] -= l * a[i];
        l = sqrtf(b[0] * b[0] + b[1] * b[1] + b[2] * b[2]);
    } while (l < 0.2f);
    for (int i = 0; i < 3; i++) b[i] /= l;
    c[0] = a[1] * b[2] - a[2] * b[1]; c[1] = a[2] * b[0] - a[0] * b[2]; c[2] = a[0] * b[1] - a[1] * b[0];
    for (int i = 0; i < 3; i++) { m[4 * i] = a[i]; m[4 * i + 1] = b[i]; m[4 * i + 2] = c[i]; m[4 * i + 3] = 0; m[12 + i] = rnd(-30, 30); }
    m[15] = 1;
}

/* The sight for a matrix, and what elems.h says of a piece under it. */
static SandsElemSight look(const float *m) { SandsElemSight s; memcpy(s.m, m, sizeof s.m); sands_elem_sight(&s, 500, 320, 240); return s; }
static SandsCullParts s_parts;
static int gone_of(SandsElem *e, const float *m, const float *now, uint32_t view)
{
    const SandsElemSight s = look(m);
    sands_elem_place(e->box, e->mid, e->half);
    return sands_elem_gone(e, &s_parts, &s, now, view, 2);
}

int main(void)
{
    static SandsElem t[SANDS_ELEMS];
    int gone = 0, shown = 0;
    for (int n = 0; n < 200000; n++) {
        SandsElem e = {0};
        SandsCullRows r, other;
        float m[16];
        int seen = 0;
        turn(m);
        sands_elem_rows(&r, m, 500, 320, 240);
        for (int i = 0; i < 3; i++) { const float at = rnd(-20, 20), half = rnd(0, 6); e.box[i] = at - half; e.box[i + 3] = at + half; }
        for (int k = 0; k < 40 && !seen; k++) {
            float v[3], p[3];
            for (int i = 0; i < 3; i++) v[i] = rnd(e.box[i], e.box[i + 3]);
            for (int i = 0; i < 3; i++) p[i] = v[0] * m[i] + v[1] * m[4 + i] + v[2] * m[8 + i] + m[12 + i];
            const float x = 320 + 500 * p[0] / p[2], y = 240 + 500 * p[1] / p[2];
            seen = p[2] > 0.01f && x > -0.5f && x < 640.5f && y > -0.5f && y < 480.5f;
        }
        const int g = gone_of(&e, m, NULL, 1);
        assert(!(g && seen));
        {   /* the same as cull.h says of the box, whose screen is not as wide */
            const SandsCullEdges edges = {-2.9f, -2.9f, 642.9f, 482.9f};
            if (g) assert(sands_cull_beyond(&r, e.box, &edges));
        }
        gone += g != 0; shown += seen;
        /* the same rows agree, half a pixel off as well; another matrix does not */
        other = r;
        for (int i = 0; i < 4; i++) other.x[i] += 0.53f * other.w[i];
        assert(sands_elem_agree(&r, &r, e.box) != 0 && sands_elem_agree(&r, &other, e.box) != 0);
        m[12] += 3;
        sands_elem_rows(&other, m, 500, 320, 240);
        const float *b = e.box;
        float far = 0;
        for (int k = 0; k < 8; k++) far = fmaxf(far, r.w[0] * b[k & 1 ? 3 : 0] + r.w[1] * b[k & 2 ? 4 : 1] + r.w[2] * b[k & 4 ? 5 : 2] + r.w[3]);
        if (sands_elem_agree(&r, &r, b) == 1 && far < 60) assert(sands_elem_agree(&r, &other, b) == 0);
    }
    assert(gone > 50000 && shown > 20000);

    /* only backs: whatever is left out has no front towards the eye; a wall seen from behind is */
    int turned = 0, walls = 0;
    for (int n = 0; n < 200000; n++) {
        float at[24][3], m[16], way[3], side[3], up[3];
        uint16_t index[48], first = 0;
        const int flat = n % 3, front = n & 4 ? 1 : -1, strip = n >> 3 & 1;
        const uint32_t count = strip ? 24 : 48;
        SandsElem e = {0};
        SandsCullRows r;
        turn(m);
        if (n & 16) for (int i = 0; i < 3; i++) m[i] = -m[i];                     /* a mirrored object */
        sands_elem_rows(&r, m, 500, 320, 240);
        for (int i = 0; i < 3; i++) { side[i] = m[4 * ((i + n) % 3)]; up[i] = m[4 * ((i + n) % 3) + 1]; way[i] = m[4 * ((i + n) % 3) + 2]; }
        for (int v = 0; v < 24; v++) {
            const float x = (float)(v / 2) - 6, y = (float)(v % 2) * 3, z = flat == 0 ? 0 : flat == 1 ? 0.04f * x * x : rnd(-2, 2);
            for (int i = 0; i < 3; i++) at[v][i] = x * side[i] + y * up[i] + z * way[i] + (float)(n % 7 - 3) * way[i];
        }
        for (int i = 0; i < 24 && strip; i++) index[i] = (uint16_t)i;
        for (int i = 0, k = 0; k < 48 && !strip; i = (i + 1) % 11 * 1, k += 6) {
            const uint16_t v[6] = {(uint16_t)(2 * i), (uint16_t)(2 * i + 1), (uint16_t)(2 * i + 2), (uint16_t)(2 * i + 2), (uint16_t)(2 * i + 1), (uint16_t)(2 * i + 3)};
            memcpy(index + k, v, sizeof v);
        }
        for (int i = 0; i < 3; i++) { e.box[i] = INFINITY; e.box[i + 3] = -INFINITY; for (int v = 0; v < 24; v++) { e.box[i] = fminf(e.box[i], at[v][i]); e.box[i + 3] = fmaxf(e.box[i + 3], at[v][i]); } }
        const int known = sands_elem_face(&e, &r, (const uint8_t *)at, 12, index, count, strip, front);
        assert(flat || known);
        /* from somewhere else */
        for (int i = 0; i < 3; i++) m[12 + i] = rnd(-30, 30);
        const SandsElemSight sight = look(m);
        sands_elem_place(e.box, e.mid, e.half);
        sands_elem_rows(&r, m, 500, 320, 240);
        const int back = sands_cull_turned(&r, (const uint8_t *)at, 12, index, count, strip, front, &first);
        if (known && sands_elem_turned(&e, &sight, e.mid)) { assert(back); turned++; }
        if (!flat && back) walls++;
    }
    assert(turned > 40000 && walls > 25000);

    /* behind a wall: only in the second view in a row, and not when it is not tested against the depth */
    {
        static float now[4800];
        const float m[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 20, 1};
        SandsElem e = {.box = {-1, -1, -1, 1, 1, 1}, .tested = 1};
        uint32_t v = 8;                                         /* asked about in every fourth view until it is hidden */
        for (int i = 0; i < 4800; i++) now[i] = 5;
        assert(gone_of(&e, m, now, v) == 0);
        while (gone_of(&e, m, now, ++v) != 2) assert(v < 20);
        assert(gone_of(&e, m, now, v) == 2 && gone_of(&e, m, now, v + 1) == 2);
        now[30 * 80 + 40] = 40;
        for (uint32_t k = v + 2; k < v + 12; k++) assert(gone_of(&e, m, now, k) == 0);
        now[30 * 80 + 40] = 5; e.tested = 0;
        for (uint32_t k = v + 12; k < v + 22; k++) assert(gone_of(&e, m, now, k) == 0);
        e.tested = 1;
        for (uint32_t k = v + 22; k < v + 32; k++) assert(gone_of(&e, m, NULL, k) == 0);
    }
    /* two ends of a room behind walls, the middle open: hidden by its parts, not by its box; not once one end shows */
    {
        static float now[4800];
        const float m[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 20, 1};
        SandsElem e = {.box = {-10, -1, -1, 10, 1, 1}, .tested = 1};
        uint32_t v = 8;
        s_parts = (SandsCullParts){2, {{-10, -1, -1, -8, 1, 1}, {8, -1, -1, 10, 1, 1}}};
        for (int i = 0; i < 4800; i++) now[i] = i % 80 > 30 && i % 80 < 50 ? 60 : 5;
        for (uint32_t k = v; k < v + 12; k++) assert(gone_of(&e, m, now, k) == 0);
        e.cut = 1; v += 12;
        while (gone_of(&e, m, now, ++v) != 2) assert(v < 32);
        assert(gone_of(&e, m, now, v + 1) == 2);
        for (int i = 0; i < 4800; i++) if (i % 80 >= 60) now[i] = 60;
        for (uint32_t k = v + 2; k < v + 12; k++) assert(gone_of(&e, m, now, k) == 0);
        for (int i = 0; i < 4800; i++) if (i % 80 >= 60) now[i] = 5;
        e.mesh = 1;                                             /* corners that move: the parts are of older ones */
        for (uint32_t k = v + 12; k < v + 22; k++) assert(gone_of(&e, m, now, k) == 0);
    }
    /* the table: a piece keeps its place, one asked about is not thrown out */
    {
        SandsElem *a = sands_elem_at(t, 0x74001000, 1);
        a->state = SANDS_ELEM_ASKED; a->view = 1;
        for (uint32_t i = 0; i < 20000; i++) { SandsElem *e = sands_elem_at(t, 0x74002000 + 20 * i, 2 + i / 1000); assert(!e || e->element == 0x74002000 + 20 * i); if (e) e->used = 2 + i / 1000; }
        assert(a->element == 0x74001000 && sands_elem_at(t, 0x74001000, 30) == a);
    }
    /* the corners of a copied piece: one stretch of the level's array */
    {
        SandsElem e = {0};
        sands_elem_corners(&e, 0x7000, 0x7000, 40, 10); sands_elem_corners(&e, 0x7000, 0x7000, 30, 5); sands_elem_corners(&e, 0x7000, 0x7000, 45, 20);
        assert(e.arrays == 1 && e.lo == 30 && e.count == 35);
        sands_elem_corners(&e, 0x7000, 0x9000, 40, 10); sands_elem_corners(&e, 0x7000, 0x7000, 40, 10);
        assert(e.arrays == 2);
    }
    {
        const uint32_t a[3] = {2, 0xFFFFFFFF, 0x755064C0}, b[3] = {2, 0xFFFFFFFE, 0x755064C0};
        assert(sands_elem_sum(a, 3) == sands_elem_sum(a, 3) && sands_elem_sum(a, 3) != sands_elem_sum(b, 3) && sands_elem_sum(a, 2) != sands_elem_sum(a, 3));
    }
    printf("elems ok: %d gone, %d shown of 200000; %d turned, %d flat ones\n", gone, shown, turned, walls);
    return 0;
}
