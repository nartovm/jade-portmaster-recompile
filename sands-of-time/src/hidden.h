/* Objects that a wall hides completely (hidden_title.inc, hidden.inc).
 *
 * The title leaves out what lies beyond the edges of the screen, but not what
 * is behind a wall: of the draws that reached the GPU, 58% changed no pixel in
 * a view of map 3301, 59% in 5102, about half in 2201 (22 December). Each of
 * them costs the title, the executor, the encoder and the GPU its time.
 *
 * After each scene the GPU reduces its 640x480 depth to 80x60: every cell
 * keeps the farthest of its 64 pixels. Two or three frames later the title
 * reads it, moves the cells to where the camera is now, and compares the box
 * of every object with them. The object is left out when each cell under its
 * box, and one more around it, shows something nearer than the whole box.
 *
 * Whatever is not known counts as visible:
 *   - cells that no old cell moved to: the camera has uncovered them;
 *   - cells that may show something that has moved since that frame, or left
 *     the world, and the cells around them: a door that opens, the Prince, a
 *     wall that breaks. What has moved by less than 1.5 pixels uncovers at
 *     most a sliver at its own edge and does not count: a dozen lamps swinging
 *     in the wind would otherwise open every wall they hang on;
 *   - cells that show a transparent surface that writes its depth, as water, a
 *     waterfall and mist do: the room behind it can be seen through it;
 *   - everything, without a fresh depth map: a new map, a cut, a pause.
 *
 * This file has no access to the title or the GPU: test_hidden.c runs it. */
#ifndef SANDS_HIDDEN_H
#define SANDS_HIDDEN_H
#include <math.h>
#include <stdint.h>
#include <string.h>

enum {
    SANDS_HID_W = 80, SANDS_HID_H = 60, SANDS_HID_CELL = 8,
    SANDS_HID_CELLS = SANDS_HID_W * SANDS_HID_H,
    SANDS_HID_FRAMES = 16,      /* cameras kept */
    SANDS_HID_OLD = 8,          /* an older depth map is not used */
    SANDS_HID_OBJECTS = 2048, SANDS_HID_INDEX = 4096,   /* objects known, places in the table */
    SANDS_HID_MOVED = 512,
    SANDS_HID_SURE = 2          /* frames in a row an object must have been hidden */
};
#define SANDS_HID_SLIVER 1.5f   /* pixels */

typedef struct {
    float eye[3];
    float axis[3][3];           /* right, down, forward */
    float f, cx, cy;            /* screen x = cx + f * right / forward, in 640x480 */
    float a, b;                 /* depth = a + b / forward */
} SandsHidCamera;

typedef struct {
    uint32_t object;            /* 0: free */
    uint32_t seen;              /* frame */
    float box[6];               /* least x y z, greatest x y z */
    float turn[9];              /* the axes of its matrix */
    float path;                 /* how far any point of it can have moved in all */
    uint8_t run;
    uint8_t glass;              /* it has transparent surfaces that write their depth */
} SandsHidObject;

typedef struct {
    uint32_t frame;             /* number of the view being decided, from 1 */
    SandsHidCamera camera[SANDS_HID_FRAMES];
    uint32_t camera_frame[SANDS_HID_FRAMES];
    float depth[SANDS_HID_CELLS];        /* distances of frame depth_frame; INFINITY: sky */
    uint32_t depth_frame;                /* 0: none */
    float now[SANDS_HID_CELLS];          /* the same, moved to the present camera; -1: not known */
    int usable;
    int still;                           /* the camera has not moved since */
    SandsHidObject object[SANDS_HID_OBJECTS];           /* without gaps */
    uint16_t index[SANDS_HID_INDEX];                    /* place in object[] + 1; 0: free */
    uint32_t objects, forgotten;                        /* the frame of the last clean-up: places have changed */
    struct { uint32_t until, object; float box[6], path; } moved[SANDS_HID_MOVED];
    uint32_t nmoved;                     /* total: the ring keeps the last ones */
} SandsHidden;

static inline float sands_hid_distance(const SandsHidCamera *c, float depth)
{
    float d = c->a - depth;
    return d > 1e-7f && c->b < 0 ? -c->b / d : INFINITY;
}

/* The depth map of frame `frame`, as the GPU gave it. */
static inline void sands_hid_depth(SandsHidden *h, uint32_t frame, const float *raw)
{
    const SandsHidCamera *c = &h->camera[frame % SANDS_HID_FRAMES];
    if (h->camera_frame[frame % SANDS_HID_FRAMES] != frame) return;
    float *to = h->depth;
    const SandsHidCamera same = *c;                               /* sands_hid_distance, four cells at once */
#pragma clang loop vectorize(assume_safety) vectorize_width(4)
    for (int i = 0; i < SANDS_HID_CELLS; i++) to[i] = sands_hid_distance(&same, raw[i]);
    h->depth_frame = frame;
}

static inline uint16_t *sands_hid_place(SandsHidden *h, uint32_t object)
{
    uint32_t i = object * 2654435761u >> 20 & (SANDS_HID_INDEX - 1);
    while (h->index[i] && h->object[h->index[i] - 1].object != object) i = (i + 1) & (SANDS_HID_INDEX - 1);
    return &h->index[i];
}

/* The object was where its record says until the last frame. */
static inline void sands_hid_uncover(SandsHidden *h, const SandsHidObject *o)
{
    uint32_t i = h->nmoved++ % SANDS_HID_MOVED;
    h->moved[i].until = h->frame - 1;
    h->moved[i].object = o->object;
    h->moved[i].path = o->path;
    memcpy(h->moved[i].box, o->box, sizeof h->moved[i].box);
}

/* Views go by without the calls below: nothing from before them is used. */
static inline void sands_hid_pause(SandsHidden *h) { h->frame += SANDS_HID_FRAMES; h->usable = 0; }

/* A new view. The camera is NULL when nothing can be decided for it. */
static inline void sands_hid_begin(SandsHidden *h, const SandsHidCamera *camera)
{
    uint32_t at = ++h->frame % SANDS_HID_FRAMES;
    h->camera_frame[at] = 0;
    h->usable = 0;
    if (!camera) return;
    h->camera[at] = *camera;
    h->camera_frame[at] = h->frame;
}

/* An object of this view's world: its box and the axes of its matrix. Before
 * sands_hid_move. at: its place in object[] + 1 in the last view, or 0; returned. */
static inline uint32_t sands_hid_object_at(SandsHidden *h, uint32_t object, const float *box, const float *turn, uint32_t at)
{
    SandsHidObject *o;
    if (!at || at > h->objects || h->object[at - 1].object != object) at = *sands_hid_place(h, object);
    if (!at) {
        if (h->objects == SANDS_HID_OBJECTS) return 0;          /* not found below: visible */
        o = &h->object[h->objects++];
        *sands_hid_place(h, object) = (uint16_t)(at = h->objects);
        memset(o, 0, sizeof *o);
        o->object = object;
        memcpy(o->box, box, sizeof o->box);
        memcpy(o->turn, turn, sizeof o->turn);
    } else {
        o = &h->object[at - 1];
        if (memcmp(o->box, box, sizeof o->box) || memcmp(o->turn, turn, sizeof o->turn)) {
            /* A stiff object: its centre's way and the turn at its corners.
             * One that changes its shape: the way of its sides, on all axes at once. */
            float side = 0, way = 0, size = 0, turned = 0;
            for (int i = 0; i < 6; i++) side = fmaxf(side, fabsf(o->box[i] - box[i]));
            for (int i = 0; i < 3; i++) {
                const float d = 0.5f * (box[i] + box[i + 3] - o->box[i] - o->box[i + 3]), s = 0.5f * (box[i + 3] - box[i]);
                way += d * d; size += s * s;
            }
            for (int i = 0; i < 9; i++) turned += (o->turn[i] - turn[i]) * (o->turn[i] - turn[i]);
            sands_hid_uncover(h, o);
            o->path += fmaxf(1.8f * side, sqrtf(way) + sqrtf(0.5f * size * turned));
            memcpy(o->box, box, sizeof o->box);
            memcpy(o->turn, turn, sizeof o->turn);
        }
    }
    o->seen = h->frame;
    return at;
}
static inline void sands_hid_object(SandsHidden *h, uint32_t object, const float *box, const float *turn)
{
    sands_hid_object_at(h, object, box, turn, 0);
}

/* What the renderer has seen of the objects' draws, by place in object[] + 1.
 * After a clean-up it still tells of the old places for a while. */
static inline void sands_hid_glass(SandsHidden *h, uint8_t *drawn)
{
    if (h->frame < h->forgotten + SANDS_HID_OLD) { memset(drawn, 0, SANDS_HID_OBJECTS + 1); return; }
    for (uint32_t i = 0; i < h->objects; i++) h->object[i].glass |= drawn[i + 1];
}

/* Objects that were in the world in the last view and are gone; now and then
 * the ones gone for long are forgotten. */
static inline void sands_hid_gone(SandsHidden *h)
{
    uint32_t n = 0;
    for (uint32_t i = 0; i < h->objects; i++)
        if (h->object[i].seen + 1 == h->frame) sands_hid_uncover(h, &h->object[i]);
    if (h->frame - h->forgotten < 1000 && (h->objects < SANDS_HID_OBJECTS || h->frame - h->forgotten < 60)) return;
    for (uint32_t i = 0; i < h->objects; i++)
        if (h->object[i].seen + 60 >= h->frame) h->object[n++] = h->object[i];
    if (n == h->objects) return;
    h->forgotten = h->frame;
    h->objects = n;
    memset(h->index, 0, sizeof h->index);
    for (uint32_t i = 0; i < n; i++) *sands_hid_place(h, h->object[i].object) = (uint16_t)(i + 1);
}

/* The cells under a box on a camera's screen, one more on each side, and the
 * least and greatest distance of its corners. A box that reaches behind the
 * camera has no such cells (0), or `wide` ones, from the camera on. */
static inline int sands_hid_cells(const SandsHidCamera *c, const float *box, int wide, int *x0, int *y0, int *x1, int *y1, float *nearest, float *farthest)
{
    int behind = 0;
    float lx = INFINITY, ly = INFINITY, hx = -INFINITY, hy = -INFINITY, near = INFINITY, far = 0;
    for (int k = 0; k < 8; k++) {
        float v[3], p[3];
        for (int i = 0; i < 3; i++) v[i] = box[(k >> i & 1) * 3 + i] - c->eye[i];
        for (int i = 0; i < 3; i++) p[i] = v[0] * c->axis[i][0] + v[1] * c->axis[i][1] + v[2] * c->axis[i][2];
        if (!(p[2] > 0.25f)) {
            if (!wide) return 0;
            behind++;
            p[2] = 0.25f;
        }
        p[0] = c->cx + c->f * p[0] / p[2]; p[1] = c->cy + c->f * p[1] / p[2];
        lx = fminf(lx, p[0]); hx = fmaxf(hx, p[0]);
        ly = fminf(ly, p[1]); hy = fmaxf(hy, p[1]);
        near = fminf(near, p[2]); far = fmaxf(far, p[2]);
    }
    if (behind == 8) return 0;
    lx = floorf(lx / SANDS_HID_CELL) - 1; hx = floorf(hx / SANDS_HID_CELL) + 1;
    ly = floorf(ly / SANDS_HID_CELL) - 1; hy = floorf(hy / SANDS_HID_CELL) + 1;
    *x0 = lx < 0 ? 0 : lx > SANDS_HID_W ? SANDS_HID_W : (int)lx;
    *y0 = ly < 0 ? 0 : ly > SANDS_HID_H ? SANDS_HID_H : (int)ly;
    *x1 = hx < -1 ? -1 : hx > SANDS_HID_W - 1 ? SANDS_HID_W - 1 : (int)hx;
    *y1 = hy < -1 ? -1 : hy > SANDS_HID_H - 1 ? SANDS_HID_H - 1 : (int)hy;
    *nearest = behind ? 0 : near;
    *farthest = far;
    return 1;
}

/* Cells of the last depth map that may show something of a box: what is behind
 * it is not known. One more around them: some of their pixels may show it, too. */
typedef uint8_t SandsHidLost[SANDS_HID_H + 2][SANDS_HID_W + 2];               /* with a rim */
static inline void sands_hid_lose(const SandsHidden *h, SandsHidLost lost, int x0, int y0, int x1, int y1, float near, float far)
{
    uint8_t hit[SANDS_HID_W + 4];                                 /* a row of the box, two cells of rim on each side */
    const int n = x1 - x0 + 1;
    near = near * 0.99f - 0.05f; far = far * 1.01f + 0.05f;
    if (n <= 0) return;
    hit[0] = hit[1] = hit[n + 2] = hit[n + 3] = 0;
    for (int y = y0; y <= y1; y++) {
        const float *at = &h->depth[y * SANDS_HID_W + x0];
        uint8_t *a = &lost[y][x0], *b = &lost[y + 1][x0], *c = &lost[y + 2][x0], any = 0;
#pragma clang loop vectorize(enable) vectorize_width(8) interleave(disable)
        for (int x = 0; x < n; x++) { const uint8_t in = (uint8_t)((at[x] >= near) & (at[x] <= far)); hit[x + 2] = in; any |= in; }
        if (!any) continue;
#pragma clang loop vectorize(enable) vectorize_width(16) interleave(disable)
        for (int x = 0; x < n + 2; x++) { const uint8_t in = hit[x] | hit[x + 1] | hit[x + 2]; a[x] |= in; b[x] |= in; c[x] |= in; }
    }
}

/* The last depth map as this view's camera sees it. Every cell goes to the
 * one to four cells it covers; of several the farthest stays. */
static inline void sands_hid_move(SandsHidden *h)
{
    const SandsHidCamera *c = &h->camera[h->frame % SANDS_HID_FRAMES], *s = &h->camera[h->depth_frame % SANDS_HID_FRAMES];
    SandsHidLost lost;
    float r[3][3], t[3], d[3], way = 0;
    h->usable = 0;
    if (h->camera_frame[h->frame % SANDS_HID_FRAMES] != h->frame || !h->depth_frame ||
        h->camera_frame[h->depth_frame % SANDS_HID_FRAMES] != h->depth_frame ||
        h->frame - h->depth_frame > SANDS_HID_OLD || h->depth_frame < h->forgotten + SANDS_HID_OLD) return;
    for (int i = 0; i < 3; i++) { d[i] = s->eye[i] - c->eye[i]; way += d[i] * d[i]; }
    if (!(way < 9.0f)) return;                                    /* a cut */
    for (int i = 0; i < 3; i++) {
        t[i] = d[0] * c->axis[i][0] + d[1] * c->axis[i][1] + d[2] * c->axis[i][2];
        for (int j = 0; j < 3; j++)
            r[i][j] = c->axis[i][0] * s->axis[j][0] + c->axis[i][1] * s->axis[j][1] + c->axis[i][2] * s->axis[j][2];
    }
    memset(lost, 0, sizeof lost);
    for (uint32_t i = 0; i < h->objects; i++) {                   /* what can be seen through */
        const SandsHidObject *o = &h->object[i];
        int x0, y0, x1, y1;
        float near, far;
        if (o->glass && o->seen == h->frame && sands_hid_cells(s, o->box, 1, &x0, &y0, &x1, &y1, &near, &far))
            sands_hid_lose(h, lost, x0, y0, x1, y1, near, far);
    }
    /* What has moved since. */
    for (uint32_t k = h->nmoved > SANDS_HID_MOVED ? h->nmoved - SANDS_HID_MOVED : 0; k < h->nmoved; k++) {
        const uint32_t i = k % SANDS_HID_MOVED;
        int x0, y0, x1, y1;
        float near, far;
        if (h->moved[i].until < h->depth_frame) continue;
        if (k + SANDS_HID_MOVED == h->nmoved) return;             /* more may have been lost */
        if (!sands_hid_cells(s, h->moved[i].box, 1, &x0, &y0, &x1, &y1, &near, &far)) continue;
        {
            const uint16_t place = *sands_hid_place(h, h->moved[i].object);
            const SandsHidObject *o = &h->object[place - 1];
            if (place && o->seen == h->frame && (o->path - h->moved[i].path) * s->f < SANDS_HID_SLIVER * near) continue;
        }
        sands_hid_lose(h, lost, x0, y0, x1, y1, near, far);
    }
    h->usable = 1;
    h->still = !memcmp(c, s, sizeof *c);
    if (h->still) {
        for (int y = 0; y < SANDS_HID_H; y++) {
            const uint8_t *gone = &lost[y + 1][1];
            const float *from = &h->depth[y * SANDS_HID_W];
            float *to = &h->now[y * SANDS_HID_W];
#pragma clang loop vectorize(assume_safety) vectorize_width(8)
            for (int x = 0; x < SANDS_HID_W; x++) {
                const float d = from[x] < 1e6f ? from[x] : 1e6f;
                to[x] = gone[x] ? -1.0f : d;
            }
        }
        return;
    }
    for (int i = 0; i < SANDS_HID_CELLS; i++) h->now[i] = -1;
    for (int y = 0; y < SANDS_HID_H; y++) {
        const float *from = &h->depth[y * SANDS_HID_W], v = ((y + 0.5f) * SANDS_HID_CELL - s->cy) / s->f;
        float px[SANDS_HID_W], py[SANDS_HID_W], pz[SANDS_HID_W];
        for (int x = 0; x < SANDS_HID_W; x++) {
            /* The sky is infinitely far: its direction, a long way off. */
            const float u = ((x + 0.5f) * SANDS_HID_CELL - s->cx) / s->f, z = fminf(from[x], 1e6f);
            const float X = z * (r[0][0] * u + r[0][1] * v + r[0][2]) + t[0];
            const float Y = z * (r[1][0] * u + r[1][1] * v + r[1][2]) + t[1];
            const float Z = z * (r[2][0] * u + r[2][1] * v + r[2][2]) + t[2];
            const float q = 1.0f / fmaxf(Z, 0.05f);
            px[x] = fminf(fmaxf((c->cx + c->f * X * q) * (1.0f / SANDS_HID_CELL), -10), 200);
            py[x] = fminf(fmaxf((c->cy + c->f * Y * q) * (1.0f / SANDS_HID_CELL), -10), 200);
            pz[x] = Z;
        }
        for (int x = 0; x < SANDS_HID_W; x++) {
            /* +16: the truncation rounds down for the numbers left of zero too. */
            const int x0 = (int)(px[x] + 15.65f) - 16, x1 = (int)(px[x] + 16.35f) - 16;
            const int y0 = (int)(py[x] + 15.65f) - 16, y1 = (int)(py[x] + 16.35f) - 16;
            if (!(pz[x] > 0.05f) || lost[y + 1][x + 1]) continue;
            for (int j = y0; j <= y1; j++)
                for (int i = x0; i <= x1; i++)
                    if (i >= 0 && i < SANDS_HID_W && j >= 0 && j < SANDS_HID_H && h->now[j * SANDS_HID_W + i] < pz[x])
                        h->now[j * SANDS_HID_W + i] = pz[x];
        }
    }
}

/* Whether nothing of a box can be seen. */
static inline int sands_hid_box(const SandsHidden *h, const float *box)
{
    int x0, y0, x1, y1;
    float near, far;
    if (!h->usable || !sands_hid_cells(&h->camera[h->frame % SANDS_HID_FRAMES], box, 0, &x0, &y0, &x1, &y1, &near, &far)) return 0;
    if (x0 > x1 || y0 > y1) return 1;    /* beyond the edges, by its own box */
    near = near * 0.995f - 0.02f;
    if (h->still) {                      /* the cells are exact: no rim, except at the screen's edge */
        x0 += x0 > 0; y0 += y0 > 0; x1 -= x1 < SANDS_HID_W - 1; y1 -= y1 < SANDS_HID_H - 1;
    }
    for (int y = y0; y <= y1; y++)
        for (int x = x0; x <= x1; x++) {
            const float d = h->now[y * SANDS_HID_W + x];
            if (!(d > 0 && d < near)) return 0;
        }
    return 1;
}

/* Whether the title may leave the object out of this view. */
static inline int sands_hid_test_at(SandsHidden *h, uint32_t place)
{
    SandsHidObject *o = &h->object[place - 1];
    if (!place || o->seen != h->frame) return 0;
    o->run = sands_hid_box(h, o->box) ? (uint8_t)(o->run < 100 ? o->run + 1 : 100) : 0;
    return o->run >= SANDS_HID_SURE;
}
static inline int sands_hid_test(SandsHidden *h, uint32_t object) { return sands_hid_test_at(h, *sands_hid_place(h, object)); }
#endif
