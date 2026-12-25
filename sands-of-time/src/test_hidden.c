/* hidden.h against a small world: boxes drawn into a 640x480 depth picture by
 * casting a ray through every pixel, once as the title would see them. Nothing
 * with a visible pixel may be left out while the camera moves, and what stands
 * behind a wall must be. */
#include <stdio.h>
#include <stdlib.h>
#include "hidden.h"

typedef struct { float box[6]; } Box;
static SandsHidden h;
static Box world[64];
static int nworld;
static int glass = -1;                  /* the box that can be seen through, but writes its depth */
static uint8_t drawn[SANDS_HID_OBJECTS + 1];
static uint32_t scene;                  /* what comes and goes with it has addresses of its own */
#define ADDRESS(k) (0x1000u + 16u * (uint32_t)(k) + ((k) < 16 ? 0 : scene << 12))

static SandsHidCamera look(float x, float y, float z, float yaw, float pitch)
{
    SandsHidCamera c = {{x, y, z}, {{0}}, 379.917f, 320, 240, 1.000004f, -2.0f};
    const float cy = cosf(yaw), sy = sinf(yaw), cp = cosf(pitch), sp = sinf(pitch);
    const float right[3] = {sy, -cy, 0}, forward[3] = {cy * cp, sy * cp, sp};
    memcpy(c.axis[0], right, 12); memcpy(c.axis[2], forward, 12);
    c.axis[1][0] = forward[1] * right[2] - forward[2] * right[1];
    c.axis[1][1] = forward[2] * right[0] - forward[0] * right[2];
    c.axis[1][2] = forward[0] * right[1] - forward[1] * right[0];
    return c;
}

/* The nearest box through a pixel, its distance along the camera's axis. */
static int trace(const SandsHidCamera *c, float x, float y, float *distance, int through)
{
    float d[3], best = INFINITY;
    int hit = -1;
    for (int i = 0; i < 3; i++) d[i] = c->axis[2][i] + (x - c->cx) / c->f * c->axis[0][i] + (y - c->cy) / c->f * c->axis[1][i];
    for (int k = 0; k < nworld; k++) {
        float lo = 0, hi = INFINITY;
        if (k == through) continue;
        for (int i = 0; i < 3; i++) {
            float a = (world[k].box[i] - c->eye[i]) / d[i], b = (world[k].box[i + 3] - c->eye[i]) / d[i];
            lo = fmaxf(lo, fminf(a, b)); hi = fminf(hi, fmaxf(a, b));
        }
        if (lo <= hi && lo > 0 && lo < best) { best = lo; hit = k; }
    }
    *distance = best;
    return hit;
}

static void gpu(const SandsHidCamera *c, float *cell)
{
    for (int j = 0; j < SANDS_HID_H; j++)
        for (int i = 0; i < SANDS_HID_W; i++) {
            float far = 0, d;
            for (int k = 0; k < 64; k++) {
                trace(c, i * 8 + k % 8 + 0.5f, j * 8 + k / 8 + 0.5f, &d, -1);
                far = fmaxf(far, d == INFINITY ? 1.0f : c->a + c->b / d);
            }
            cell[j * SANDS_HID_W + i] = far;
        }
}

static int wrong, left_out, asked, views;
static int every = 2;                  /* pixels looked at: each second one */
static int sky = -1, sky_drawn;        /* what its draws were seen to do: 2 write depth, 4 only colour */
static uint32_t shown[SANDS_HID_FRAMES];
static float picture[SANDS_HID_FRAMES][SANDS_HID_CELLS];

/* One frame: the depth map is `late` frames old. exact: count lost pixels. */
static void frame(const SandsHidCamera *c, int late, int exact)
{
    static uint8_t gone[64];
    sands_hid_begin(&h, c);
    if (h.frame > (uint32_t)late && shown[(h.frame - late) % SANDS_HID_FRAMES] == h.frame - late)
        sands_hid_depth(&h, h.frame - late, picture[(h.frame - late) % SANDS_HID_FRAMES]);
    for (int k = 0; k < nworld; k++) {
        static const float turn[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1};
        sands_hid_object(&h, ADDRESS(k), world[k].box, turn);
    }
    sands_hid_gone(&h);
    for (int k = 0; k < nworld; k++) drawn[*sands_hid_place(&h, ADDRESS(k))] |= 16;      /* seen where their boxes are */
    sands_hid_glass(&h, drawn);
    sands_hid_move(&h);
    if (glass >= 0) drawn[*sands_hid_place(&h, ADDRESS(glass))] = 1;
    if (sky >= 0) drawn[*sands_hid_place(&h, ADDRESS(sky))] |= sky_drawn;
    for (int k = 0; k < nworld; k++) { gone[k] = (uint8_t)sands_hid_test(&h, ADDRESS(k)); left_out += gone[k]; asked++; }
    gpu(c, picture[h.frame % SANDS_HID_FRAMES]);
    shown[h.frame % SANDS_HID_FRAMES] = h.frame;
    views++;
    if (!exact) return;
    for (int y = 0; y < 480; y += every)
        for (int x = 0; x < 640; x += every) {
            float d;
            int k = trace(c, x + 0.5f, y + 0.5f, &d, glass);
            if (k >= 0 && gone[k]) wrong++;
        }
}

static void add(float x0, float y0, float z0, float x1, float y1, float z1)
{
    world[nworld++] = (Box){{x0, y0, z0, x1, y1, z1}};
}

/* sands_hid_lose cell by cell. */
static void lose_plain(SandsHidLost lost, int x0, int y0, int x1, int y1, float near, float far)
{
    near = near * 0.99f - 0.05f; far = far * 1.01f + 0.05f;
    for (int y = y0; y <= y1; y++)
        for (int x = x0; x <= x1; x++) {
            const float at = h.depth[y * SANDS_HID_W + x];
            if (at >= near && at <= far)
                for (int j = y; j <= y + 2; j++) lost[j][x] = lost[j][x + 1] = lost[j][x + 2] = 1;
        }
}
static int rows(void)
{
    SandsHidLost one = {{0}}, other = {{0}};
    srand(7);
    for (int i = 0; i < 40000; i++) {
        const int x0 = rand() % (SANDS_HID_W + 1), y0 = rand() % (SANDS_HID_H + 1);
        const int x1 = i & 1 ? SANDS_HID_W - 1 : rand() % (SANDS_HID_W + 1) - 1, y1 = i & 2 ? SANDS_HID_H - 1 : rand() % (SANDS_HID_H + 1) - 1;
        const float near = rand() % 100, far = i % 9 ? near + rand() % 30 : INFINITY;
        if (i % 50 == 0) {
            memset(one, 0, sizeof one); memset(other, 0, sizeof other);
            for (int k = 0; k < SANDS_HID_CELLS; k++) h.depth[k] = rand() % 11 ? rand() % 1200 * 0.1f : INFINITY;
        }
        sands_hid_lose(&h, one, x0, y0, x1, y1, near, far);
        lose_plain(other, x0, y0, x1, y1, near, far);
        if (memcmp(one, other, sizeof one)) { printf("rows: case %d differs\n", i); return 1; }
    }
    printf("rows: 40000 boxes as cell by cell\n");
    return 0;
}

/* Clouds of particles: every corner that sub_00302630 would build lies in the
 * cloud's box, and a box found beyond the screen has no point on it. */
static float some(float least, float most) { return least + (most - least) * (float)(rand() % 100001) * 1e-5f; }
static int grains(void)
{
    int out = 0, wrongly = 0, beyond = 0, off = 0;
    double loose = 0;
    srand(11);
    for (int i = 0; i < 30000; i++) {
        static uint8_t grain[40 * 0x30];
        const int n = 1 + rand() % 40;
        const SandsHidCamera c = look(some(-20, 20), some(-20, 20), some(0, 5), some(0, 6.28f), some(-1.2f, 1.2f));
        const float scale = some(0.3f, 2), fixed = i % 5 ? 0 : some(0, 1), swell = some(-1, 3), at[3] = {some(-40, 40), some(-40, 40), some(-10, 10)};
        float box[6], lo[3] = {INFINITY, INFINITY, INFINITY}, hi[3] = {-INFINITY, -INFINITY, -INFINITY}, rowx[3], rowy[3];
        for (int k = 0; k < 3; k++) { rowx[k] = scale * c.axis[0][k]; rowy[k] = scale * c.axis[2][k]; }
        for (int g = 0; g < n; g++) {
            float v[12], q = 0;
            const uint32_t flags = (uint32_t)rand() % 4 | (rand() % 4 ? 0 : 8);
            memcpy(v, &flags, 4);
            for (int k = 1; k < 4; k++) v[k] = at[k - 1] + some(-3, 3);
            for (int k = 4; k < 8; k++) { v[k] = some(-1, 1); q += v[k] * v[k]; }
            for (int k = 4; k < 8; k++) v[k] /= sqrtf(q);
            v[8] = some(0.01f, 5); v[9] = some(0, 1) / v[8]; v[10] = some(0, 2); v[11] = some(0, 2);
            memcpy(grain + g * 0x30, v, sizeof v);
        }
        sands_hid_cloud(box, grain, (uint32_t)n, 1.01f * fmaxf(1, scale), fixed, swell);
        for (int g = 0; g < n; g++) {
            float v[12], A[3], B[3], grow = 1;
            uint32_t flags;
            memcpy(v, grain + g * 0x30, sizeof v); memcpy(&flags, v, 4);
            const float t = v[9] * v[8], turn = some(0, 6.2832f);
            const int kind = rand() % 4;
            grow = kind == 0 ? 1 : flags & 1 ? 1 - t : flags & 2 ? kind == 1 ? t : (1 - t) * swell + 1 : 1;
            for (int k = 0; k < 3; k++) { A[k] = rowx[k] * (fixed ? fixed : v[10] * grow); B[k] = rowy[k] * (fixed ? fixed : v[11] * grow); }
            for (int k = 0; k < 3; k++) { const float a = A[k] * cosf(turn) + B[k] * sinf(turn), b = B[k] * cosf(turn) - A[k] * sinf(turn); A[k] = a; B[k] = b; }
            if (flags & 8) {
                const float x = v[4], y = v[5], z = v[6], w = v[7];
                const float X[3] = {1 - 2 * (y * y + z * z), 2 * (x * y + z * w), 2 * (x * z - y * w)}, Y[3] = {2 * (x * y - z * w), 1 - 2 * (x * x + z * z), 2 * (y * z + x * w)};
                for (int k = 0; k < 3; k++) { A[k] = X[k] * v[10]; B[k] = Y[k] * v[11]; }
            }
            for (int s = 0; s < 4; s++) {
                float p[3], e[3], r = 0, d = 0, f = 0;
                int in = 1;
                for (int k = 0; k < 3; k++) {
                    p[k] = v[1 + k] + (s & 1 ? A[k] : -A[k]) + (s & 2 ? B[k] : -B[k]);
                    in &= p[k] >= box[k] && p[k] <= box[k + 3];
                    lo[k] = fminf(lo[k], p[k]); hi[k] = fmaxf(hi[k], p[k]);
                    e[k] = p[k] - c.eye[k]; r += e[k] * c.axis[0][k]; d += e[k] * c.axis[1][k]; f += e[k] * c.axis[2][k];
                }
                out += !in;
                if (f > 0 && fabsf(c.cx + c.f * r / f - 320) < 320 && fabsf(c.cy + c.f * d / f - 240) < 240 && sands_hid_beyond(&c, box)) wrongly++;
            }
        }
        for (int k = 0; k < 3; k++) loose += (box[k + 3] - box[k]) / (hi[k] - lo[k]) / 3;
        off += sands_hid_beyond(&c, (float[6]){lo[0], lo[1], lo[2], hi[0], hi[1], hi[2]}); beyond += sands_hid_beyond(&c, box);
    }
    printf("clouds: 30000, %d corners out of their box, %d seen though beyond; %d of %d beyond found, boxes %.2f times as long\n", out, wrongly, beyond, off, loose / 30000);
    return out || wrongly || beyond < off * 4 / 5;
}

int main(void)
{
    SandsHidCamera c;
    int before, bad = rows() | grains();
    memset(&h, 0, sizeof h);
    add(-50, -50, -1, 100, 50, 0);             /* 0: the floor */
    add(20, -30, 0, 21, 2, 8);                 /* 1: a wall with a gap to its left */
    add(20, 6, 0, 21, 30, 8);                  /* 2: and the other half */
    add(8, -4, 0, 9, -3, 8);                   /* 3: a pillar */
    for (int i = 0; i < 12; i++) add(26 + i % 3 * 6, -25 + i * 4.0f, 0.1f, 28 + i % 3 * 6, -23 + i * 4.0f, 2);   /* behind the wall */
    /* Standing still: the things right behind the wall go. */
    for (int i = 0; i < 36; i++) frame(&(SandsHidCamera){0}, 3, 0);     /* no camera: nothing is decided */
    c = look(0, 0, 3, 0, -0.1f);
    for (int i = 0; i < 12; i++) frame(&c, 3, 0);
    left_out = asked = 0;
    frame(&c, 3, 1);
    printf("still: %d of %d left out, %d wrong pixels\n", left_out, asked, wrong);
    if (left_out < 6 || wrong) bad = 1;
    /* Running sideways past the gap at 6 units a second, 30 frames a second, then
     * turning fast around a point four units ahead, as the game's camera does. */
    before = wrong; left_out = asked = 0;
    for (int i = 0; i < 40; i++) { c = look(0, i * 0.2f, 3, 0, -0.1f); frame(&c, 3, 1); }
    printf("sideways: %d of %d left out, %d wrong pixels\n", left_out, asked, wrong - before);
    before = wrong; left_out = asked = 0;
    for (int i = 0; i < 40; i++) {
        float a = i * 0.08f;
        c = look(4 - 4 * cosf(a), 8 - 4 * sinf(a), 3, a, -0.1f); frame(&c, 3, 1);
    }
    printf("turning: %d of %d left out, %d wrong pixels\n", left_out, asked, wrong - before);
    /* A corner close by, small things far behind it, at a horse's pace. */
    {
        const int keep = nworld;
        add(5, 32, 0, 5.5f, 44, 8);
        for (int i = 0; i < 16; i++) add(18, 24 + i * 2.0f, 1, 18.5f, 24.5f + i * 2.0f, 2);
        c = look(0, 38, 3, 0, -0.1f);
        for (int i = 0; i < 36; i++) frame(&c, 3, 0);
        before = wrong; left_out = asked = 0;
        for (int i = 0; i < 30; i++) { c = look(0, 38 - i * 0.4f, 3, 0, -0.1f); frame(&c, 3, 1); }
        printf("corner: %d of %d left out, %d wrong pixels\n", left_out, asked, wrong - before);
        if (left_out < 60) bad = 1;
        nworld = keep;
        for (int i = 0; i < 3; i++) frame(&c, 3, 0);
    }
    /* Lamps on the wall, swinging in the wind a little all the time.
     * And somebody runs past the gap, with the camera still and then along. */
    {
        const int keep = nworld;
        scene++;
        for (int i = 0; i < 5; i++) add(19, -24 + i * 5.0f, 1, 20.5f, -22 + i * 5.0f, 6);
        c = look(0, 0, 3, 0, -0.1f);
        for (int i = 0; i < 40; i++) { for (int k = keep; k < keep + 5; k++) world[k].box[5] = 6 + (i & 1) * 0.01f; frame(&c, 3, 0); }
        before = wrong; left_out = asked = 0;
        for (int i = 0; i < 12; i++) { for (int k = keep; k < keep + 5; k++) world[k].box[5] = 6 + (i & 1) * 0.01f; frame(&c, 3, 1); }
        printf("lamps: %d of %d left out, %d wrong pixels\n", left_out, asked, wrong - before);
        if (left_out < 60) bad = 1;
        nworld = keep;
        for (int i = 0; i < 3; i++) frame(&c, 3, 0);
        scene++;
        add(10, -3, 0, 10.8f, -2.2f, 2);                           /* the Prince */
        add(30, 3.4f, 0, 31, 4.4f, 3);                             /* what he covers for a moment */
        for (int i = 0; i < 40; i++) frame(&c, 3, 0);
        before = wrong; left_out = asked = 0;
        for (int i = 0; i < 60; i++) {
            if (i / 12 % 2 == 0) { world[keep].box[1] += 0.2f; world[keep].box[4] += 0.2f; }   /* he stops, too */
            c = look(0, i < 30 ? 0 : (i - 30) * 0.2f, 3, 0, -0.1f); frame(&c, 3, 1);
        }
        printf("runner: %d of %d left out, %d wrong pixels\n", left_out, asked, wrong - before);
        if (left_out < 200) bad = 1;
        nworld = keep;
        for (int i = 0; i < 3; i++) frame(&c, 3, 0);
    }
    /* A waterfall in the gap, and things behind it. The addresses of all that
     * came and went are forgotten first: the places in the table change. */
    {
        const int keep = nworld;
        const uint32_t cleaned = h.forgotten;
        scene++;
        add(20.5f, 2, 0, 20.52f, 6, 8);
        for (int i = 0; i < 6; i++) add(26 + i, 2.5f + i * 0.6f, 0.1f, 26.5f + i, 3 + i * 0.6f, 4);
        for (int i = 0; i < 1000; i++) {
            sands_hid_begin(&h, NULL);
            for (int k = 0; k < nworld; k++) sands_hid_object(&h, ADDRESS(k), world[k].box, (float[9]){1, 0, 0, 0, 1, 0, 0, 0, 1});
            sands_hid_gone(&h);
        }
        glass = keep;
        c = look(0, 0, 3, 0, -0.1f);
        for (int i = 0; i < 24; i++) frame(&c, 3, i > 12);
        before = wrong; left_out = asked = 0;
        for (int i = 0; i < 20; i++) { c = look(0, i * 0.2f, 3, 0, -0.1f); frame(&c, 3, 1); }
        printf("waterfall: %d of %d left out, %d wrong pixels\n", left_out, asked, wrong - before);
        if (left_out < 100 || h.forgotten == cleaned) bad = 1;
        glass = -1; nworld = keep;
        for (int i = 0; i < 3; i++) frame(&c, 3, 0);
    }
    /* A quick run past the edges of walls, every pixel looked at: what an edge has uncovered since the map is no wall. */
    {
        const int keep = nworld;
        scene++;
        add(9, 3, 0, 10, 4.5f, 8);
        for (int i = 0; i < 24; i++) add(40 + i % 4 * 5, -20 + i * 1.7f, 0.1f + i % 3 * 1.5f, 40.6f + i % 4 * 5, -19.5f + i * 1.7f, 0.7f + i % 3 * 1.5f);
        before = wrong; left_out = asked = 0; every = 1;
        for (int i = 0; i < 60; i++) { c = look(i * 0.12f, -6 + i * 0.21f, 3, -0.3f + i * 0.012f, -0.04f); frame(&c, 4, i > 6); }
        printf("quick: %d of %d left out, %d wrong pixels\n", left_out, asked, wrong - before);
        if (left_out < 100) bad = 1;
        every = 2; nworld = keep;
        for (int i = 0; i < 3; i++) frame(&c, 3, 0);
    }
    /* A dome around the world that turns all the time. Written to the depth it could have hidden anything;
     * drawn in colour only it hides nothing, and no cell is lost to it. */
    for (int kind = 2; kind <= 6; kind += 2) {
        const int keep = nworld;
        scene++;
        add(-700, -700, -700, 700, 700, 700);
        sky = keep; sky_drawn = kind;
        c = look(0, 0, 3, 0, -0.1f);
        for (int i = 0; i < 24; i++) { world[keep].box[2] = -700 + (i & 1) * 2.0f; frame(&c, 3, i > 12); }
        before = wrong; left_out = asked = 0;
        for (int i = 0; i < 20; i++) { world[keep].box[2] = -700 + (i & 1) * 2.0f; c = look(0, i * 0.2f, 3, 0, -0.1f); frame(&c, 3, 1); }
        printf("sky, %s: %d of %d left out, %d wrong pixels\n", kind == 4 ? "colour only" : kind == 2 ? "with depth" : "both", left_out, asked, wrong - before);
        if (kind == 4 ? left_out < 100 : left_out > 30) bad = 1;       /* a few are beyond the edges */
        sky = -1; nworld = keep;
        for (int i = 0; i < 3; i++) frame(&c, 3, 0);
    }
    /* Water on the whole floor, waving, and a banner on ropes across the hall:
     * their boxes reach as far as the wall and beyond, but the wall is in neither. */
    {
        const int keep = nworld;
        scene++;
        add(2, -30, 0, 60, 30, 0.3f);
        add(12, -30, 6.5f, 40, 30, 7);
        for (int i = 0; i < 8; i++) add(27, -24 + i * 3.0f, 2.5f, 28, -23 + i * 3.0f, 4);
        glass = keep;
        c = look(0, 0, 3, 0, -0.1f);
        for (int i = 0; i < 24; i++) { world[keep + 1].box[2] = 6.5f + (i & 1) * 0.05f; frame(&c, 3, i > 12); }
        before = wrong; left_out = asked = 0;
        for (int i = 0; i < 20; i++) { world[keep + 1].box[2] = 6.5f + (i & 1) * 0.05f; c = look(0, i * 0.2f, 3, 0, -0.1f); frame(&c, 3, 1); }
        printf("water: %d of %d left out, %d wrong pixels\n", left_out, asked, wrong - before);
        if (left_out < 150) bad = 1;
        glass = -1; nworld = keep;
        for (int i = 0; i < 3; i++) frame(&c, 3, 0);
    }
    /* The wall's half becomes a door that slides away. */
    c = look(0, 0, 3, 0, -0.1f);
    for (int i = 0; i < 12; i++) frame(&c, 3, 0);
    before = wrong; left_out = asked = 0;
    for (int i = 0; i < 12; i++) { world[1].box[1] -= 0.4f; world[1].box[4] -= 0.4f; frame(&c, 3, 1); }
    printf("door: %d of %d left out, %d wrong pixels\n", left_out, asked, wrong - before);
    /* A pillar vanishes, and a jump of the camera. */
    for (int i = 0; i < 12; i++) frame(&c, 3, 0);
    before = wrong;
    world[2] = world[--nworld];
    for (int i = 0; i < 4; i++) frame(&c, 3, 1);
    c = look(60, 0, 3, 3.1f, -0.1f);
    for (int i = 0; i < 4; i++) frame(&c, 3, 1);
    printf("gone and cut: %d wrong pixels\n", wrong - before);
    printf("%d views, %d wrong pixels in all\n", views, wrong);
    if (wrong) bad = 1;
    puts(bad ? "FAILED" : "hidden objects: ok");
    return bad;
}
