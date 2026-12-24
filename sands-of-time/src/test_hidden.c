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
    sands_hid_glass(&h, drawn);
    sands_hid_move(&h);
    if (glass >= 0) drawn[*sands_hid_place(&h, ADDRESS(glass))] = 1;
    for (int k = 0; k < nworld; k++) { gone[k] = (uint8_t)sands_hid_test(&h, ADDRESS(k)); left_out += gone[k]; asked++; }
    gpu(c, picture[h.frame % SANDS_HID_FRAMES]);
    shown[h.frame % SANDS_HID_FRAMES] = h.frame;
    views++;
    if (!exact) return;
    for (int y = 0; y < 480; y += 2)
        for (int x = 0; x < 640; x += 2) {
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

int main(void)
{
    SandsHidCamera c;
    int before, bad = rows();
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
