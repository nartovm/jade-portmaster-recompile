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

/* A transparent mesh that wrote its depth: the cells it may show in, one more
 * on each side, and the least and greatest distance of its box. Such objects
 * were known whole; in maps 1401 and 3301 one of them is the room itself, and
 * nothing of the depth map was left. */
enum { SANDS_HID_PANES = 1024 };
typedef struct { int16_t x0, y0, x1, y1; float near, far; } SandsHidPane;
typedef struct {
    uint32_t frame;             /* the view they belong to, its low 16 bits */
    uint32_t n;                 /* above SANDS_HID_PANES: not all are known */
    SandsHidPane pane[SANDS_HID_PANES];
} SandsHidPanes;

typedef struct {
    uint32_t object;            /* 0: free */
    uint32_t seen;              /* frame */
    float box[6];               /* least x y z, greatest x y z */
    float turn[9];              /* the axes of its matrix */
    float path;                 /* how far any point of it can have moved in all */
    uint8_t run;
    uint8_t glass;              /* it has transparent surfaces that write their depth */
    uint8_t wrote;              /* 1: something of it has written depth; 2: something has been drawn without */
    uint8_t known;              /* 1: it was drawn elsewhere than its box says, never hide it; 2: drawn where its box is */
} SandsHidObject;

typedef struct { uint32_t until, object; float box[6], path; } SandsHidMoved;

/* Asked of the renderer: whether what an object draws is where its box is. The cells have one of rim on each side. */
typedef struct { uint32_t asked, view; int16_t cell[4]; float near, size; uint32_t object, tries; } SandsHidWant;      /* tries: the title's, how often it asked about `object` in vain */

typedef struct {
    uint32_t frame;             /* number of the view being decided, from 1 */
    SandsHidCamera camera[SANDS_HID_FRAMES];
    uint32_t camera_frame[SANDS_HID_FRAMES];
    float depth[SANDS_HID_CELLS];        /* distances of frame depth_frame; INFINITY: sky */
    uint32_t depth_frame;                /* 0: none */
    float now[SANDS_HID_CELLS];          /* the same, moved to the present camera; -1: not known */
    const SandsHidPanes *panes;          /* of depth_frame; NULL: only whole objects are known */
    int usable;
    int count;                           /* note what the cells were lost to */
    uint32_t lost[3];                    /* cells: transparent meshes, transparent objects as well, what moved as well */
    int still;                           /* the camera has not moved since */
    SandsHidObject object[SANDS_HID_OBJECTS];           /* without gaps */
    uint16_t index[SANDS_HID_INDEX];                    /* place in object[] + 1; 0: free */
    uint32_t objects, forgotten;                        /* the frame of the last clean-up: places have changed */
    SandsHidMoved moved[SANDS_HID_MOVED];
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
    for (uint32_t i = 0; i < h->objects; i++) { h->object[i].glass |= drawn[i + 1] & 1; h->object[i].wrote |= drawn[i + 1] >> 1 & 3; h->object[i].known |= drawn[i + 1] >> 3; }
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

/* The same of a box in the world, by what the cell shows and not only by how
 * far that is: its point has to lie in the box. A lamp on a wall no longer
 * opens the whole wall around it, nor flat water all that is as far. */
static inline void sands_hid_lose_in(const SandsHidden *h, SandsHidLost lost, const SandsHidCamera *c, const float *box)
{
    uint8_t hit[SANDS_HID_W + 4];
    int x0, y0, x1, y1;
    float near, far;
    if (!sands_hid_cells(c, box, 1, &x0, &y0, &x1, &y1, &near, &far) || x0 > x1) return;
    const int n = x1 - x0 + 1;
    const float slack = 0.004f + 4.5f / c->f;                     /* the farthest pixel is anywhere in the cell */
    const float *eye = c->eye, *R = c->axis[0], *D = c->axis[1], *F = c->axis[2];
    hit[0] = hit[1] = hit[n + 2] = hit[n + 3] = 0;
    for (int y = y0; y <= y1; y++) {
        const float v = ((y + 0.5f) * SANDS_HID_CELL - c->cy) / c->f, u0 = ((x0 + 0.5f) * SANDS_HID_CELL - c->cx) / c->f, du = SANDS_HID_CELL / c->f;
        const float a0 = F[0] + v * D[0] + u0 * R[0], a1 = F[1] + v * D[1] + u0 * R[1], a2 = F[2] + v * D[2] + u0 * R[2];
        const float *at = &h->depth[y * SANDS_HID_W + x0];
        uint8_t *a = &lost[y][x0], *b = &lost[y + 1][x0], *d = &lost[y + 2][x0], any = 0;
#pragma clang loop vectorize(assume_safety) vectorize_width(4) interleave(disable)
        for (int x = 0; x < n; x++) {
            const float z = at[x], s = (float)x * du, m = 0.05f + z * slack;
            const float p = eye[0] + z * (a0 + s * R[0]), q = eye[1] + z * (a1 + s * R[1]), r = eye[2] + z * (a2 + s * R[2]);
            const uint8_t in = (uint8_t)((p >= box[0] - m) & (p <= box[3] + m) & (q >= box[1] - m) & (q <= box[4] + m) & (r >= box[2] - m) & (r <= box[5] + m));
            hit[x + 2] = in; any |= in;
        }
        if (!any) continue;
#pragma clang loop vectorize(enable) vectorize_width(16) interleave(disable)
        for (int x = 0; x < n + 2; x++) { const uint8_t in = hit[x] | hit[x + 1] | hit[x + 2]; a[x] |= in; b[x] |= in; d[x] |= in; }
    }
}

static inline uint32_t sands_hid_losses(SandsHidLost lost)
{
    uint32_t n = 0;
    for (int y = 1; y <= SANDS_HID_H; y++) for (int x = 1; x <= SANDS_HID_W; x++) n += lost[y][x] != 0;
    return n;
}

/* The cells that a gap touches, given in cells. */
static inline uint8_t sands_hid_gap(uint8_t open[SANDS_HID_H][SANDS_HID_W], float x0, float y0, float x1, float y1)
{
    const int a = x0 < 0 ? 0 : (int)x0, b = y0 < 0 ? 0 : (int)y0, c = x1 >= SANDS_HID_W ? SANDS_HID_W - 1 : (int)x1, d = y1 >= SANDS_HID_H ? SANDS_HID_H - 1 : (int)y1;
    if (x1 < 0 || y1 < 0 || a > c || b > d) return 0;
    for (int y = b; y <= d; y++) for (int x = a; x <= c; x++) open[y][x] = 1;
    return 1;
}

/* Something was at m and is not there any more: no cell that may show it is known. */
static inline void sands_hid_lose_moved(SandsHidden *h, SandsHidLost lost, const SandsHidCamera *s, const SandsHidMoved *m)
{
    const uint16_t place = *sands_hid_place(h, m->object);
    const SandsHidObject *o = &h->object[place - 1];
    int x0, y0, x1, y1;
    float near, far;
    /* A sky that turns: a dome around the whole world. What has only ever been drawn without writing depth
     * is in no map, so nothing appears where it was. It is known before the map of the same view arrives. */
    if (place && o->wrote == 2) return;
    if (!sands_hid_cells(s, m->box, 1, &x0, &y0, &x1, &y1, &near, &far)) return;
    if (place && o->seen == h->frame && (o->path - m->path) * s->f < SANDS_HID_SLIVER * near) return;
    sands_hid_lose_in(h, lost, s, m->box);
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
    if (h->panes) {
        if (h->panes->n > SANDS_HID_PANES) return;
        for (uint32_t i = 0; i < h->panes->n; i++) {
            const SandsHidPane *p = &h->panes->pane[i];
            sands_hid_lose(h, lost, p->x0, p->y0, p->x1, p->y1, p->near, p->far);
        }
    }
    if (h->count) h->lost[0] += sands_hid_losses(lost);
    for (uint32_t i = 0; i < h->objects; i++) {                   /* what can be seen through */
        const SandsHidObject *o = &h->object[i];
        if (o->glass && o->seen == h->frame) sands_hid_lose_in(h, lost, s, o->box);
    }
    if (h->count) h->lost[1] += sands_hid_losses(lost);
    /* What has moved since. What turns or swings in its place has nearly the same box in every view since the
     * map (a sky, the wheels of a tower): those are looked through once, as one box that holds them all. */
    {
        SandsHidMoved one[96];
        uint8_t at[128] = {0};
        uint32_t n = 0;
        for (uint32_t k = h->nmoved > SANDS_HID_MOVED ? h->nmoved - SANDS_HID_MOVED : 0; k < h->nmoved; k++) {
            const SandsHidMoved *m = &h->moved[k % SANDS_HID_MOVED];
            uint8_t *slot = &at[m->object * 2654435761u >> 25];
            if (m->until < h->depth_frame) continue;
            if (k + SANDS_HID_MOVED == h->nmoved) return;             /* more may have been lost */
            if (!*slot && n < sizeof one / sizeof *one) { one[n] = *m; *slot = (uint8_t)++n; continue; }
            if (!*slot || one[*slot - 1].object != m->object) { sands_hid_lose_moved(h, lost, s, m); continue; }
            SandsHidMoved *o = &one[*slot - 1];
            float all[6], was = 0, is = 0;
            for (int i = 0; i < 3; i++) {
                all[i] = fminf(o->box[i], m->box[i]); all[i + 3] = fmaxf(o->box[i + 3], m->box[i + 3]);
                was += o->box[i + 3] - o->box[i]; is += all[i + 3] - all[i];
            }
            if (is > 1.25f * was + 0.25f) { sands_hid_lose_moved(h, lost, s, o); *o = *m; continue; }      /* it goes somewhere */
            memcpy(o->box, all, sizeof all);
            o->path = fminf(o->path, m->path);
        }
        for (uint32_t i = 0; i < n; i++) sands_hid_lose_moved(h, lost, s, &one[i]);
    }
    if (h->count) h->lost[2] += sands_hid_losses(lost);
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
    uint8_t open[SANDS_HID_H][SANDS_HID_W] = {{0}}, opened = 0;
    float rows[2][4][SANDS_HID_W];
    for (int y = 0; y < SANDS_HID_H; y++) {
        const float *from = &h->depth[y * SANDS_HID_W], v = ((y + 0.5f) * SANDS_HID_CELL - s->cy) / s->f;
        float *px = rows[y & 1][0], *py = rows[y & 1][1], *pz = rows[y & 1][2], *pr = rows[y & 1][3];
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
            pr[x] = 0.5f * z * q;                                     /* half the size it has now, in cells */
        }
        /* Beside the edge of a wall, where the depth leaps, two cells that were neighbours draw apart: what has come
         * into sight between them is in no map, though the cells on both sides may reach into the gap. */
        for (int x = 0; x < SANDS_HID_W; x++) {
            const float (*o)[SANDS_HID_W] = (const float (*)[SANDS_HID_W])rows[~y & 1];
            const float z = pz[x];
            if (x + 1 < SANDS_HID_W && fabsf(pz[x + 1] - z) > 0.08f * fminf(pz[x + 1], z)) {
                const float a = px[x] + pr[x], b = px[x + 1] - pr[x + 1];
                if (b - a > 0.06f) opened |= sands_hid_gap(open, a, fminf(py[x] - pr[x], py[x + 1] - pr[x + 1]), b, fmaxf(py[x] + pr[x], py[x + 1] + pr[x + 1]));
            }
            if (y && fabsf(o[2][x] - z) > 0.08f * fminf(o[2][x], z)) {
                const float a = o[1][x] + o[3][x], b = py[x] - pr[x];
                if (b - a > 0.06f) opened |= sands_hid_gap(open, fminf(px[x] - pr[x], o[0][x] - o[3][x]), a, fmaxf(px[x] + pr[x], o[0][x] + o[3][x]), b);
            }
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
    if (opened) for (int i = 0; i < SANDS_HID_CELLS; i++) if (open[0][i]) h->now[i] = -1;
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

/* Whether a box lies wholly on the outer side of one edge of the screen, or
 * behind the camera: with a pixel to spare, and whatever is known of the walls. */
static inline int sands_hid_beyond(const SandsHidCamera *c, const float *box)
{
    const float *R = c->axis[0], *D = c->axis[1], *F = c->axis[2];
    const float edge[5][3] = {{c->f, 0, c->cx + 1}, {-c->f, 0, 641 - c->cx}, {0, c->f, c->cy + 1}, {0, -c->f, 481 - c->cy}, {0, 0, 1}};
    float m[3], s[3];
    for (int i = 0; i < 3; i++) { m[i] = 0.5f * (box[i] + box[i + 3]) - c->eye[i]; s[i] = 0.5f * (box[i + 3] - box[i]); }
    for (int e = 0; e < 5; e++) {
        float most = 0;
        for (int i = 0; i < 3; i++) {
            const float n = edge[e][0] * R[i] + edge[e][1] * D[i] + edge[e][2] * F[i];
            most += n * m[i] + fabsf(n) * s[i];
        }
        if (most < 0) return 1;
    }
    return 0;
}

/* The box of a cloud of particles, 0x30 bytes each, as sub_00302630 draws them:
 * a square around each place, along two axes no longer than `axis`. fixed: the
 * sides when they are the same for all; swell: how much one grows as it fades. */
static inline void sands_hid_cloud(float *box, const uint8_t *grain, uint32_t n, float axis, float fixed, float swell)
{
    for (int i = 0; i < 3; i++) { box[i] = INFINITY; box[i + 3] = -INFINITY; }
    for (; n--; grain += 0x30) {
        float v[12];                                              /* flags, place, turn or angle, age, its rate, sides */
        uint32_t flags;
        memcpy(&flags, grain, 4); memcpy(v, grain, sizeof v);
        const float t = v[9] * v[8], left = 1 - t;
        float grow = 1, side = 1.4143f * sqrtf(v[10] * v[10] + v[11] * v[11]), along = axis, most;    /* to a corner, however turned */
        if (flags & 1) grow = fmaxf(grow, fabsf(left));
        else if (flags & 2) grow = fmaxf(grow, fmaxf(fabsf(t), fabsf(1 + left * swell)));
        if (flags & 8) {                                          /* turned by a quaternion, by its own sides */
            const float q = v[4] * v[4] + v[5] * v[5] + v[6] * v[6] + v[7] * v[7];
            along = fmaxf(along, fabsf(q - 1) < 0.01f ? 1.05f : 2 + 4 * q);
        }
        most = along * fmaxf(side * grow, 2 * fixed) * 1.01f + 0.01f;
        if (!(most < 1e6f)) most = INFINITY;
        for (int i = 0; i < 3; i++) { box[i] = fminf(box[i], v[1 + i] - most); box[i + 3] = fmaxf(box[i + 3], v[1 + i] + most); }
    }
}

/* Whether the title may leave the object out of this view. */
/* The boxes are the title's, and some of them are wrong: copied with a thing that was then turned (map 3301). So
 * the draws are looked at. Until one was seen where its box is, an object has to be hidden for longer. */
static inline int sands_hid_is(const SandsHidObject *o)
{
    return !(o->known & 1) && o->run >= (o->known & 2 ? SANDS_HID_SURE : SANDS_HID_SURE + 5);
}
static inline int sands_hid_test_at(SandsHidden *h, uint32_t place)
{
    SandsHidObject *o = &h->object[place - 1];
    if (!place || o->seen != h->frame) return 0;
    o->run = sands_hid_box(h, o->box) ? (uint8_t)(o->run < 100 ? o->run + 1 : 100) : 0;
    return sands_hid_is(o);
}
static inline int sands_hid_test(SandsHidden *h, uint32_t object) { return sands_hid_test_at(h, *sands_hid_place(h, object)); }
#endif
