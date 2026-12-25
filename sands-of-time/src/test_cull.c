/* cull.h: nothing that can be seen is left out, and enough is. */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "cull.h"

static float rnd(float a, float b) { return a + (b - a) * (float)rand() / (float)RAND_MAX; }

/* An instruction as the chip has it: DP4 of input `v` and constant `c` into output 0 or register 12. */
static void dp4(uint32_t w[4], uint32_t v, uint32_t c, uint32_t mask, int temp, int last)
{
    w[0] = 0;
    w[1] = 7u << 21 | c << 13 | v << 9 | 0x1B;
    w[2] = 2u << 26 | 0x1Bu << 17 | 3u << 11;
    w[3] = (temp ? 12u << 20 | mask << 24 : 15u << 20 | mask << 12 | 1u << 11) | (uint32_t)last;
}
/* oPos.xyz = r12 * c2; oPos.xyz = r12 * r1.x + c1, as the title's assembler ends its programs. */
static void ending(uint32_t p[2][4])
{
    p[0][0] = p[1][0] = 0;
    p[0][1] = 2u << 21 | 2u << 13 | 0x1A; p[0][2] = 1u << 26 | 12u << 28 | 3u << 11 | 0x1Au << 17; p[0][3] = 14u << 12 | 1u << 11;
    p[1][1] = 4u << 21 | 1u << 13 | 0x1A; p[1][2] = 1u << 26 | 12u << 28 | 1u << 11 | 1u << 13; p[1][3] = 14u << 12 | 1u << 11 | 3u << 28 | 1;
}
static int row(const uint32_t (*p)[4], uint32_t n)
{
    SandsCullPlaces at;
    if (!sands_cull_program(p, n, &at)) return -1;
    assert(at.scale == 2 && at.offset == 1);
    return at.row;
}
static void programs(void)
{
    uint32_t p[6][4];
    for (int temp = 0; temp < 2; temp++) {
        for (uint32_t i = 0; i < 4; i++) dp4(p[i], 0, 4 + i, 8u >> i, temp, 0);
        ending(p + 4);
        assert(row((const uint32_t (*)[4])p, 6) == 4 && row((const uint32_t (*)[4])p, 5) == -1);
        for (int k = 0; k < 7; k++) {
            uint32_t q[6][4];
            memcpy(q, p, sizeof q);
            if (k == 0) q[1][1] |= 1u << 9;                 /* another input */
            if (k == 1) q[1][3] |= 2;                       /* an index: skinning */
            if (k == 2) q[1][1] |= 1u << 8;                 /* minus */
            if (k == 3) q[1][1] ^= 3u << 21;                /* another operation */
            if (k == 4) q[3][1] += 1u << 13;                /* another matrix */
            if (k == 5) q[0][1] ^= 1;                       /* mixed up */
            if (k == 6) memcpy(q[2], q[0], 16);             /* twice */
            if (k == 6) continue;
            assert(row((const uint32_t (*)[4])q, 6) == -1);
        }
    }
}

/* r9 = v2 * c58.w; r9 = r9 + v0; then the rows turn r9. */
static void moved(void)
{
    uint32_t p[8][4];
    SandsCullPlaces at;
    p[0][0] = p[1][0] = 0;
    p[0][1] = 2u << 21 | 58u << 13 | 2u << 9 | 0x1B; p[0][2] = 2u << 26 | 0xFFu << 17 | 3u << 11; p[0][3] = 9u << 20 | 15u << 24;
    p[1][1] = 3u << 21 | 0x1B; p[1][2] = 1u << 26 | 9u << 28 | 0x1Bu << 2; p[1][3] = 9u << 20 | 15u << 24 | 2u << 28;
    for (uint32_t i = 0; i < 4; i++) {
        dp4(p[2 + i], 0, 4 + i, 8u >> i, 0, 0);
        p[2 + i][2] = 1u << 26 | 9u << 28 | 0x1Bu << 17 | 3u << 11;     /* from r9 */
    }
    ending(p + 6);
    assert(sands_cull_program((const uint32_t (*)[4])p, 8, &at) && at.row == 4 && at.lift == 58);
    for (int k = 0; k < 6; k++) {
        uint32_t q[8][4];
        memcpy(q, p, sizeof q);
        if (k == 0) q[0][2] ^= 1u << 17;                                /* times something else than w */
        if (k == 1) q[1][1] |= 1u << 9;                                 /* plus another input */
        if (k == 2) q[1][3] ^= 8u << 24;                                /* not all of it */
        if (k == 3) { dp4(q[3], 0, 5, 4, 0, 0); }                       /* one row turns v0 itself */
        if (k == 4) q[2][3] |= 9u << 20 | 8u << 24, q[2][3] &= ~(6u << 20);     /* r9 is written over */
        if (k == 5) q[4][2] = 1u << 26 | 8u << 28 | 0x1Bu << 17 | 3u << 11;     /* another register */
        assert(!sands_cull_program((const uint32_t (*)[4])q, 8, &at));
    }
}

/* Every triangle of a mesh lies in one of its smaller boxes, and they are much smaller. */
static void cut(void)
{
    enum { VERTICES = 3000, INDICES = 6000 };
    static struct { float p[3]; uint32_t other[3]; } vertex[VERTICES];
    static uint16_t index[INDICES];
    static SandsCullParts parts;
    double whole_area = 0, area = 0;
    for (int run = 0; run < 400; run++) {
        const int strip = run & 1;
        const uint32_t n = 12 + (uint32_t)rnd(0, INDICES - 13);
        float whole[6] = {INFINITY, INFINITY, INFINITY, -INFINITY, -INFINITY, -INFINITY}, at[3] = {0, 0, 0};
        for (uint32_t v = 0; v < VERTICES; v++) {               /* patches of 30 vertices here and there in a room */
            if (v % 30 == 0) for (int i = 0; i < 3; i++) at[i] = rnd(-50, 50);
            for (int i = 0; i < 3; i++) { vertex[v].p[i] = at[i] + rnd(-2, 2); whole[i] = fminf(whole[i], vertex[v].p[i]); whole[i + 3] = fmaxf(whole[i + 3], vertex[v].p[i]); }
        }
        for (uint32_t k = 0; k < n; k++) index[k] = (uint16_t)((k / 90 * 30 + (uint32_t)rnd(0, 29.9f)) % VERTICES);
        if (strip) for (uint32_t k = 90; k + 1 < n; k += 90) { index[k] = index[k - 1]; index[k + 1] = index[k + 2 < n ? k + 2 : k]; index[k - 2] = index[k - 1]; }
        sands_cull_cut(&parts, whole, (const uint8_t *)vertex, sizeof vertex[0], index, n, strip);
        assert(parts.n <= SANDS_CULL_PARTS);
        for (uint32_t t = 0; t + 2 < n; t += strip ? 1 : 3) {
            int in = 0;
            if (index[t] == index[t + 1] || index[t + 1] == index[t + 2] || index[t] == index[t + 2]) continue;
            for (uint32_t k = 0; k < parts.n && !in; k++) {
                in = 1;
                for (int c = 0; c < 3; c++) for (int i = 0; i < 3; i++) in &= vertex[index[t + (uint32_t)c]].p[i] >= parts.box[k][i] && vertex[index[t + (uint32_t)c]].p[i] <= parts.box[k][i + 3];
            }
            assert(in);
        }
        whole_area += sands_cull_joined(whole, whole);
        for (uint32_t k = 0; k < parts.n; k++) area += sands_cull_joined(parts.box[k], parts.box[k]) / parts.n;
    }
    printf("a mesh cut up: its parts are %.0f%% of its size\n", 100 * area / whole_area);
    assert(area < 0.3 * whole_area);
}

/* A mesh scattered about a room, behind walls with gaps: left out only when no
 * point of a triangle shows, and far more often than by its one box. */
static void scattered(void)
{
    static float now[4800];
    static SandsCullParts parts;
    const SandsCullEdges edges = {-1, -1, 641, 481};
    uint32_t one = 0, many = 0, none = 0;
    srand(11);
    for (int run = 0; run < 30000; run++) {
        const int patches = 1 + (int)rnd(0, 11.9f), n = patches * 12;
        float p[144][3], whole[6] = {INFINITY, INFINITY, INFINITY, -INFINITY, -INFINITY, -INFINITY};
        uint16_t index[144], first = (uint16_t)rnd(0, 60);
        const float f = rnd(400, 900), a = rnd(0, 6.28f), ca = cosf(a), sa = sinf(a), away = rnd(5, 40);
        const SandsCullRows r = {{f * ca + 320 * sa, 0, 320 * ca - f * sa, 320 * away}, {240 * sa, -f, 240 * ca, 240 * away}, {sa, 0, ca, away}};
        if (run % 20 == 0) { const float wall = rnd(4, 30); const int gap = (int)rnd(0, 79), wide = (int)rnd(0, 12); for (int i = 0; i < 4800; i++) now[i] = i % 80 >= gap && i % 80 < gap + wide ? 60 : wall; }
        for (int k = 0; k < patches; k++) {
            const float at[3] = {rnd(-14, 14), rnd(-8, 8), rnd(-14, 14)};
            for (int v = 0; v < 12; v++) for (int i = 0; i < 3; i++) {
                float *to = p[12 * k + v]; to[i] = at[i] + rnd(-0.4f, 0.4f);
                whole[i] = fminf(whole[i], to[i]); whole[i + 3] = fmaxf(whole[i + 3], to[i]);
            }
        }
        for (int k = 0; k < n; k++) index[k] = (uint16_t)k;
        sands_cull_cut(&parts, whole, (const uint8_t *)p, 12, index, (uint32_t)n, 0);
        const int all = !sands_cull_beyond(&r, whole, &edges) && sands_cull_behind(&r, whole, now), gone = sands_cull_scattered(&r, &parts, &edges, now, &first);
        int open = 0;
        for (int t = 0; t + 2 < n; t += 3) for (int k = 0; k < 24 && !open; k++) {
            float u = k < 3 ? k == 0 : rnd(0, 1), v = k < 3 ? k == 1 : rnd(0, 1), q[3];
            if (u + v > 1) { u = 1 - u; v = 1 - v; }
            for (int i = 0; i < 3; i++) q[i] = p[t][i] + u * (p[t + 1][i] - p[t][i]) + v * (p[t + 2][i] - p[t][i]);
            const float w = r.w[0] * q[0] + r.w[1] * q[1] + r.w[2] * q[2] + r.w[3];
            if (w <= 0.01f) continue;
            const float x = (r.x[0] * q[0] + r.x[1] * q[1] + r.x[2] * q[2] + r.x[3]) / w, y = (r.y[0] * q[0] + r.y[1] * q[1] + r.y[2] * q[2] + r.y[3]) / w;
            if (x >= 0 && x < 640 && y >= 0 && y < 480) open = now[(int)(y / 8) * 80 + (int)(x / 8)] >= w;
        }
        assert(!(gone && open));
        assert(!(all && !gone));
        one += (uint32_t)all; many += (uint32_t)gone; none += (uint32_t)!open;
    }
    printf("scattered meshes: %u of %u hidden ones found by their parts, %u by one box\n", many, none, one);
    assert(many > none / 2 && many > one * 5 / 4);
}

/* Triangles placed by the program, some corners behind the eye: every point of
 * them that shows lies in the cells found, between the distances found; and
 * the cells are the whole screen only when the triangle can be as large. */
static void placed(void)
{
    uint32_t shown = 0, crossing = 0, whole = 0, v[3];
    const float screen[3] = {320.53f, 240.53f, 1};
    srand(9);
    for (uint32_t n = 0; n < 200000; n++) {
        float p[3][3], at[3][3];                            /* before the eye: X, Y, w */
        const float *corner[3] = {at[0], at[1], at[2]};
        const float size = rnd(0.1f, 20), c[3] = {rnd(-15, 15), rnd(-15, 15), rnd(-5, 30)};
        SandsCullSpan s = SANDS_CULL_NOTHING;
        int16_t cells[4];
        int eye = 0;
        for (int k = 0; k < 3; k++) {
            for (int i = 0; i < 3; i++) p[k][i] = c[i] + rnd(-size, size);
            if (fabsf(p[k][2]) < 1e-3f) p[k][2] = 1e-3f;
            at[k][0] = p[k][0] * 500 / p[k][2] + screen[0]; at[k][1] = p[k][1] * -500 / p[k][2] + screen[1]; at[k][2] = p[k][2];
            eye += p[k][2] <= SANDS_CULL_EYE;
        }
        sands_cull_corners(&s, corner);
        sands_cull_span(s.lx, s.ly, s.hx, s.hy, cells);
        if (eye % 3) { crossing++; whole += cells[0] == 0 && cells[1] == 0 && cells[2] == 79 && cells[3] == 59; }
        for (int i = 0; i < 40; i++) {
            float a = rnd(0, 1), b = rnd(0, 1), q[3];
            if (a + b > 1) { a = 1 - a; b = 1 - b; }
            for (int k = 0; k < 3; k++) q[k] = p[0][k] + a * (p[1][k] - p[0][k]) + b * (p[2][k] - p[0][k]);
            if (q[2] <= SANDS_CULL_EYE) continue;
            const float x = q[0] * 500 / q[2] + screen[0], y = q[1] * -500 / q[2] + screen[1];
            if (x < 0 || y < 0 || x >= 640 || y >= 480) continue;
            shown++;
            assert((int)(x / 8) >= cells[0] && (int)(x / 8) <= cells[2] && (int)(y / 8) >= cells[1] && (int)(y / 8) <= cells[3]);
            assert(q[2] >= s.near * 0.999f && q[2] <= s.far * 1.001f);
        }
    }
    printf("triangles placed by the program: %u points shown, all inside; %u pass the eye, %u of those fill the screen\n", shown, crossing, whole);
    assert(shown > 500000 && crossing > 20000 && whole < crossing / 2);
    static const struct { uint32_t prim, n, count; } ways[] = {{5, 9, 3}, {5, 8, 2}, {6, 5, 3}, {7, 6, 4}, {8, 8, 4}, {8, 7, 2}, {9, 6, 4}, {10, 5, 3}, {1, 9, 0}};
    for (size_t i = 0; i < sizeof ways / sizeof *ways; i++) {
        uint32_t t = 0, seen = 0;
        while (sands_cull_triangle(ways[i].prim, ways[i].n, t, v)) { t++; assert(v[0] < ways[i].n && v[1] < ways[i].n && v[2] < ways[i].n); seen |= 1u << v[0] | 1u << v[1] | 1u << v[2]; }
        assert(t == ways[i].count && (!t || ways[i].prim == 5 || ways[i].prim == 8 || seen == (1u << ways[i].n) - 1));
    }
}

/* Rows from six points: those of the matrix, and none for a program that bends. */
static void fitted(void)
{
    int none = 0, bent = 0;
    for (int n = 0; n < 100000; n++) {
        SandsCullRows r, f;
        float at[3], to[6][3], pos[6][4], turn[3][3], l;
        const float cx = 320.53f, cy = 240.53f, focal = rnd(300, 700);
        for (int k = 0; k < 3; k++) {                                   /* three directions, about square to each other */
            for (int i = 0; i < 3; i++) turn[k][i] = rnd(-1, 1);
            for (int j = 0; j < k; j++) { l = turn[k][0] * turn[j][0] + turn[k][1] * turn[j][1] + turn[k][2] * turn[j][2]; for (int i = 0; i < 3; i++) turn[k][i] -= l * turn[j][i]; }
            l = sqrtf(turn[k][0] * turn[k][0] + turn[k][1] * turn[k][1] + turn[k][2] * turn[k][2]) + 1e-6f;
            for (int i = 0; i < 3; i++) turn[k][i] /= l;
        }
        for (int i = 0; i < 4; i++) {
            const float a = i < 3 ? turn[0][i] : rnd(-60, 60), b = i < 3 ? turn[1][i] : rnd(-60, 60), c = i < 3 ? turn[2][i] : rnd(-60, 60);
            r.w[i] = c; r.x[i] = focal * a + cx * c; r.y[i] = focal * b + cy * c;
        }
        for (int i = 0; i < 3; i++) at[i] = rnd(-150, 150);
        sands_cull_probe(to, at, 8);
        const float bend = n & 1 ? rnd(0.02f, 0.2f) : 0;                /* the position's square as well */
        for (int k = 0; k < 6; k++) {
            const float *p = to[k], w = r.w[0] * p[0] + r.w[1] * p[1] + r.w[2] * p[2] + r.w[3] + bend * (p[0] - at[0]) * (p[0] - at[0]);
            pos[k][0] = (r.x[0] * p[0] + r.x[1] * p[1] + r.x[2] * p[2] + r.x[3]) / w;
            pos[k][1] = (r.y[0] * p[0] + r.y[1] * p[1] + r.y[2] * p[2] + r.y[3]) / w;
            pos[k][2] = 0; pos[k][3] = w;
        }
        const int known = sands_cull_fit(&f, at, 8, (const float (*)[4])pos);
        if (bend > 0) { bent += known; continue; }
        if (!known) { none++; continue; }
        for (int m = 0; m < 8; m++) {                                   /* a point of the mesh, up to 60 away: within half a cell */
            float p[3];
            for (int i = 0; i < 3; i++) p[i] = at[i] + rnd(-60, 60);
            const float w = r.w[0] * p[0] + r.w[1] * p[1] + r.w[2] * p[2] + r.w[3], v = f.w[0] * p[0] + f.w[1] * p[1] + f.w[2] * p[2] + f.w[3];
            if (!(w > 0.5f)) continue;
            const float x = (r.x[0] * p[0] + r.x[1] * p[1] + r.x[2] * p[2] + r.x[3]) / w, y = (f.x[0] * p[0] + f.x[1] * p[1] + f.x[2] * p[2] + f.x[3]) / v;
            assert(fabsf(v - w) < 0.01f * w + 0.01f && (fabsf(x) > 2000 || fabsf(x - y) < 4));
        }
    }
    printf("fitted: %d of 50000 refused, %d of 50000 bent ones taken\n", none, bent);
    assert(none < 1500 && bent < 50);
}

int main(void)
{
    fitted();
    moved();
    cut();
    scattered();
    placed();
    static float now[4800];
    const SandsCullEdges edges = {-1, -1, 641, 481};
    const SandsCullPlaces at = {4, 2, 1, -1};
    uint32_t beyond = 0, behind = 0, out = 0, covered = 0, boxes = 60000, backs = 0, allbacks = 0;
    programs();
    {
        SandsCullPast at = {0};
        assert(sands_cull_again(&at, 10) == 1 && sands_cull_again(&at, 10) == 1 && sands_cull_again(&at, 11) == 2 && sands_cull_again(&at, 12) == 3);
        at.seen = 12;                                       /* and seen at another place */
        assert(sands_cull_again(&at, 12) == 0 && sands_cull_again(&at, 13) == 1 && sands_cull_again(&at, 14) == 2 && sands_cull_again(&at, 16) == 1);
    }
    {   /* seen for long, then hidden: found in the first four views, never on the first look; and drawn at once when it shows */
        for (uint32_t spread = 0; spread < 4; spread++) {
            SandsCullPast at = {0};
            uint32_t looks = 0, left = 0, late = 0;
            for (uint32_t view = 100; view < 300; view++) {
                const int covered = view >= 200 && view < 250, due = sands_cull_due(&at, view, spread);
                int gone = 0;
                looks += (uint32_t)(due && view < 200);
                if (due && covered) gone = sands_cull_again(&at, view) >= 2; else if (due) at.seen = view;
                if (covered && !gone) late++;
                left += (uint32_t)gone;
                assert(!gone || covered);
            }
            assert(looks == 25 && late <= 5 && left == 50 - late);
        }
    }
    srand(5);
    for (uint32_t n = 0; n < boxes; n++) {
        float c[192][4] = {{0}}, m[3][4], box[6];
        SandsCullRows r;
        /* a turned, moved and stretched mesh before a camera with a lens of f */
        const float a = rnd(0, 6.28f), b = rnd(-1.5f, 1.5f), f = rnd(1, 2.5f), s = rnd(0.2f, 2);
        const float ca = cosf(a), sa = sinf(a), cb = cosf(b), sb = sinf(b), far = rnd(0, 1) < 0.2f ? 3 : 40;
        const float turn[3][3] = {{ca, 0, sa}, {sa * sb, cb, -ca * sb}, {-sa * cb, sb, ca * cb}};
        for (int i = 0; i < 3; i++) { for (int j = 0; j < 3; j++) m[i][j] = s * turn[i][j]; m[i][3] = i < 2 ? rnd(-far, far) : rnd(-5, far); }
        for (int j = 0; j < 4; j++) { c[4][j] = f * m[0][j]; c[5][j] = f * 1.33f * m[1][j]; c[6][j] = m[2][j]; c[7][j] = m[2][j]; }
        for (int i = 0; i < 3; i++) { box[i] = rnd(-4, 4); box[i + 3] = box[i] + rnd(0, rnd(0, 1) < 0.5f ? 1 : 8); }
        if (n % 50 == 0) { const float all = rnd(2, 30); for (int i = 0; i < 4800; i++) now[i] = rnd(0, 1) < 0.02f ? -1 : all * rnd(0.8f, 1.2f); }
        c[2][0] = 320; c[2][1] = -240; c[1][0] = 320.53f; c[1][1] = 240.53f;
        sands_cull_rows(&r, (const float (*)[4])c, &at);
        {   /* the box of its corners, found by points */
            float p[8][3], same[6];
            for (int k = 0; k < 8; k++) for (int i = 0; i < 3; i++) p[k][i] = box[(k >> i & 1) * 3 + i];
            sands_cull_points(same, (const uint8_t *)p, 8);
            assert(!memcmp(same, box, sizeof same));
        }
        {   /* a mesh of a few triangles: left out only when each turns its back on the screen */
            float p[8][3];
            uint16_t index[12], first = (uint16_t)rnd(0, 9);
            const int strip = n & 1, front = n & 2 ? 1 : -1, count = strip ? 5 : 12, size = 1 + (int)rnd(0, 3.9f);
            int fronts = 0;
            for (int k = 0; k < 8; k++) for (int i = 0; i < 3; i++) p[k][i] = rnd(box[i], box[i + 3]);
            for (int k = 0; k < 12; k++) index[k] = (uint16_t)rnd(0, 7.9f);
            const uint32_t used = (uint32_t)(strip ? 2 + size : 3 * size); (void)count;
            const int turned = sands_cull_turned(&r, (const uint8_t *)p, 12, index, used, strip, front, &first);
            for (uint32_t k = 0; k + 2 < used; k += strip ? 1 : 3) {
                double s[3][3];
                if (index[k] == index[k + 1] || index[k + 1] == index[k + 2] || index[k] == index[k + 2]) continue;
                for (int v = 0; v < 3; v++) {
                    const float *q = p[index[k + (uint32_t)v]];
                    const float *rows[3] = {r.x, r.y, r.w};
                    for (int i = 0; i < 3; i++) s[v][i] = (double)rows[i][0] * q[0] + (double)rows[i][1] * q[1] + (double)rows[i][2] * q[2] + rows[i][3];
                }
                if (s[0][2] <= 0 && s[1][2] <= 0 && s[2][2] <= 0) continue;        /* behind the eye: nothing of it shows */
                double area = s[0][0] * (s[1][1] * s[2][2] - s[1][2] * s[2][1]) - s[0][1] * (s[1][0] * s[2][2] - s[1][2] * s[2][0]) + s[0][2] * (s[1][0] * s[2][1] - s[1][1] * s[2][0]);
                if (strip && k & 1) area = -area;
                fronts += area * front > 0;
                if (s[0][2] > 0.01 && s[1][2] > 0.01 && s[2][2] > 0.01) {          /* the same by its corners on the screen */
                    const double x0 = s[0][0] / s[0][2], y0 = s[0][1] / s[0][2], x1 = s[1][0] / s[1][2] - x0, y1 = s[1][1] / s[1][2] - y0, x2 = s[2][0] / s[2][2] - x0, y2 = s[2][1] / s[2][2] - y0;
                    const double flat = (x1 * y2 - x2 * y1) * (strip && k & 1 ? -1 : 1);
                    if (fabs(flat) > 1) assert((flat > 0) == (area > 0));
                }
            }
            assert(!(turned && fronts));
            backs += (uint32_t)turned; allbacks += (uint32_t)!fronts;
        }
        int16_t cells[4];
        float close, away;
        sands_cull_cells(&r, box, cells, &close, &away);
        const int gone = sands_cull_beyond(&r, box, &edges), hid = !gone && sands_cull_behind(&r, box, now);
        int seen = 0, open = 0;
        beyond += (uint32_t)gone; behind += (uint32_t)hid;
        for (int k = 0; k < 200; k++) {
            float v[3];
            for (int i = 0; i < 3; i++) v[i] = k < 8 ? box[(k >> i & 1) * 3 + i] : rnd(box[i], box[i + 3]);
            const float w = r.w[0] * v[0] + r.w[1] * v[1] + r.w[2] * v[2] + r.w[3];
            if (w <= 0.01f) continue;
            const float x = (r.x[0] * v[0] + r.x[1] * v[1] + r.x[2] * v[2] + r.x[3]) / w, y = (r.y[0] * v[0] + r.y[1] * v[1] + r.y[2] * v[2] + r.y[3]) / w;
            if (!(x >= 0 && x < 640 && y >= 0 && y < 480)) continue;
            seen = 1;
            if (w > SANDS_CULL_EYE) {       /* a transparent box shows only in its cells */
                assert((int)(x / 8) >= cells[0] && (int)(x / 8) <= cells[2] && (int)(y / 8) >= cells[1] && (int)(y / 8) <= cells[3]);
                assert(w >= close * 0.999f && w <= away * 1.001f);
            }
            const float d = now[(int)(y / 8) * 80 + (int)(x / 8)];
            open |= !(d > 0 && d < w);
        }
        assert(!(gone && seen));
        assert(!(hid && open));
        out += (uint32_t)!seen; covered += (uint32_t)(seen && !open);
    }
    printf("%u of %u meshes found that show only their backs\n", backs, allbacks);
    assert(backs > allbacks * 3 / 4);
    printf("%u boxes: %u of %u out of sight found, %u of %u covered\n", boxes, beyond, out, behind, covered);
    assert(beyond > out / 2 && behind > covered / 4);
    return 0;
}
