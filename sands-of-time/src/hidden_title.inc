/* The title's side of hidden.h, called from its walk over the objects of a
 * world (sub_0002FC30, hidden.py). The title has just cleared or set the bit
 * "beyond the edges of the screen" of each object; what is left it draws one
 * after another with sub_003097A0. A hidden object misses only that call: its
 * scripts, sounds and effects before and after it run as always. */
#include "hidden.h"
#include <time.h>
extern const float *nv2a_hw_hidden_take(uint32_t *frame);
extern int nv2a_hw_hidden_mode(void);
extern void nv2a_hw_hidden_checked(uint64_t *views, uint64_t *bad, uint64_t *pixels, uint32_t *unowned);
extern uint8_t nv2a_hw_hidden_glass[SANDS_HID_OBJECTS + 1];
extern char nv2a_hw_hidden_why[SANDS_HID_OBJECTS + 1][240];
extern int16_t nv2a_hw_hidden_rect[SANDS_HID_OBJECTS + 1][4];
extern SandsHidWant nv2a_hw_hidden_want[SANDS_HID_OBJECTS + 1];
extern int nv2a_hw_cull_mode(void);
extern SandsHidPanes nv2a_hw_hidden_panes[16];
extern float nv2a_hw_cull_maps[8][SANDS_HID_CELLS];
extern uint32_t nv2a_hw_cull_saved;

static SandsHidden s_hid;
/* Where little is hidden (an open place; water or mist before everything) the
 * search costs more than it saves. It is weighed over a second or so; then it
 * rests, and tries again. */
enum { SANDS_HID_TRIAL = 24, SANDS_HID_REST = 200 };
/* ns an object left out saves: 45,000 of the title's thread, and as much again
 * of each of the two behind it. A console that has been played on for a while is
 * held back by its heat, so by the work of all of them (24 December). */
#define SANDS_HID_SAVES 90000u
static struct { int on; uint32_t views, rest, rests; uint64_t hidden, ns; } s_hid_worth = {.on = 1};
static struct { uint64_t views, maps, age, usable, asked, hidden, objects, ns, walk, again, unseen, dark; } s_hid_count;

static int sands_hid_on(void) { return s_hid_worth.on && nv2a_hw_hidden_mode(); }

#define HID_F(a) (*(const float *)(g_xbox_mem_offset + (uint32_t)(a)))
#define HID_U(a) (*(volatile uint32_t *)(g_xbox_mem_offset + (uint32_t)(a)))

static uint64_t sands_hid_ns(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint64_t)t.tv_sec * 1000000000u + (uint64_t)t.tv_nsec;
}

/* A word for the executor in the title's command stream: method 0x110 waits
 * for idle on the console and does nothing here. Without room it is left out;
 * the title makes room itself with its next draw. */
static uint32_t s_hid_missed[4];        /* marks without room, by kind: what follows one of kind 1 or 2 is counted as the object before */
static int sands_hid_mark(uint32_t kind, uint32_t value)
{
    const uint32_t device = HID_U(0x37B648);
    uint32_t put;
    if (!device || HID_U(device + 8) & 4) return 0;          /* recording a list of its own */
    put = HID_U(device);
    if (put + 8 > HID_U(device + 4)) { s_hid_missed[kind & 3]++; return 0; }
    HID_U(put) = 0x00040110;
    HID_U(put + 4) = 0x5AD00000u | kind << 16 | (value & 0xFFFF);
    HID_U(device) = put + 8;
    return 1;
}

static const SandsHidCamera *sands_hid_camera(uint32_t display, SandsHidCamera *c)
{
    const uint32_t v = display + 0xD0, m = v + 0x90;
    if (!(HID_U(v) & 1) || HID_F(v + 0x24) != 640 || HID_F(v + 0x28) != 480 ||
        HID_F(v + 0x2C) != 0 || HID_F(v + 0x30) != 0 || HID_F(v + 0x34) != 1 || HID_F(v + 0x38) != 1 ||
        HID_F(v + 0x14) != HID_F(v + 0x18)) return NULL;
    for (int i = 0; i < 3; i++) {
        for (int j = 0; j < 3; j++) c->axis[i][j] = HID_F(m + 16 * i + 4 * j);
        c->eye[i] = HID_F(m + 0x30 + 4 * i);
    }
    c->f = HID_F(v + 0x14); c->cx = HID_F(v + 0x1C); c->cy = HID_F(v + 0x20);
    c->a = HID_F(0x440C00 + 0x28); c->b = HID_F(0x440C00 + 0x38);
    return c->f > 50 && c->a > 0.9f && c->a < 1.1f && c->b < 0 ? c : NULL;
}

/* The box the title itself tests against the edges of the screen (sub_0007BBA0): it is moved with the object, not
 * turned. Mostly it was made for the object as it stands. What has been turned since still fits it when it is
 * widened to the size it has turned about its own middle; what does not, hidden.inc finds out by its draws. */
static int sands_hid_bounds(uint32_t object, float *box)
{
    const uint32_t b = HID_U(object + 0x10), m = HID_U(object + 0xC);
    if (!b || !m) return 0;
    if ((HID_U(b + 0x14) & ~1u) == 0xFFFFFFFEu) {             /* a sphere */
        const float r = HID_F(b + 0xC);
        for (int i = 0; i < 3; i++) {
            const float at = HID_F(m + 0x30 + 4 * i) + HID_F(b) * HID_F(m + 4 * i) +
                             HID_F(b + 4) * HID_F(m + 0x10 + 4 * i) + HID_F(b + 8) * HID_F(m + 0x20 + 4 * i);
            box[i] = at - r; box[i + 3] = at + r;
        }
    } else {
        float half[3];
        for (int i = 0; i < 3; i++) half[i] = 0.5f * (HID_F(b + 12 + 4 * i) - HID_F(b + 4 * i));
        for (int i = 0; i < 3; i++) {
            const float mid = HID_F(m + 0x30 + 4 * i) + 0.5f * (HID_F(b + 4 * i) + HID_F(b + 12 + 4 * i));
            const float turned = half[0] * fabsf(HID_F(m + 4 * i)) + half[1] * fabsf(HID_F(m + 0x10 + 4 * i)) + half[2] * fabsf(HID_F(m + 0x20 + 4 * i));
            const float wide = half[i] < 0 ? half[i] : fmaxf(half[i], turned);
            box[i] = mid - wide; box[i + 3] = mid + wide;
        }
    }
    for (int i = 0; i < 3; i++)
        if (!(box[i] <= box[i + 3]) || !(fabsf(box[i]) < 1e6f) || !(fabsf(box[i + 3]) < 1e6f)) return 0;
    return 1;
}

#include "elems.inc"

/* A view begins: whether its objects are to be noted, then sands_hid_close. */
static int sands_hid_open(uint32_t display)
{
    SandsHidCamera camera;
    if (!nv2a_hw_hidden_mode()) return 0;
    sands_elem_view(display);
    if (s_hid_worth.rest) {
        s_hid_worth.on = 0;
        if (--s_hid_worth.rest) return 0;
        sands_hid_pause(&s_hid);
        s_hid_worth.on = 1;
    }
    {   /* draws that the executor leaves out by the same map count as well */
        static uint32_t known;
        const uint32_t saved = __atomic_load_n(&nv2a_hw_cull_saved, __ATOMIC_RELAXED);
        s_hid_worth.hidden += saved - known; known = saved;
    }
    if (++s_hid_worth.views == SANDS_HID_TRIAL / 2) s_hid_worth.hidden = s_hid_worth.ns = 0;      /* the first maps are on their way */
    if (s_hid_worth.views == SANDS_HID_TRIAL) {
        if (s_hid_worth.hidden * SANDS_HID_SAVES < s_hid_worth.ns) { s_hid_worth.rest = SANDS_HID_REST; s_hid_worth.rests++; }
        s_hid_worth.views = 0;
    }
    sands_hid_begin(&s_hid, sands_hid_camera(display, &camera));
    s_hid_count.views++;
    return 1;
}

/* Whether an object that the title has found on the screen can be left out,
 * and so is to be noted with sands_hid_note. */
static inline int sands_hid_wanted(uint32_t object, uint32_t flags, int skip_marked)
{
    return HID_U(object) & 0x4000 && flags & 0x40000 && !(HID_U(object + 8) & 8) && !(skip_marked && flags & 0x20000);
}
static inline uint32_t sands_hid_note(uint32_t object, uint32_t place)
{
    float box[6], turn[9];
    const uint32_t m = HID_U(object + 0xC);
    if (!sands_hid_bounds(object, box)) return 0;
    for (int i = 0; i < 9; i++) turn[i] = HID_F(m + 16 * (i / 3) + 4 * (i % 3));
    return sands_hid_object_at(&s_hid, object, box, turn, place);
}

static int s_hid_unmapped;               /* no depth map is made of this view */
/* The view's objects are noted; what follows decides which are hidden. */
static void sands_hid_close(uint32_t n, uint64_t start)
{
    const float *raw;
    uint32_t frame;
    if ((raw = nv2a_hw_hidden_take(&frame))) {
        frame = s_hid.frame - ((s_hid.frame - frame) & 0xFFFF);
        sands_hid_depth(&s_hid, frame, raw);
        s_hid.panes = NULL;
        if (nv2a_hw_cull_mode()) {          /* what was transparent in that view */
            static SandsHidPanes now, none = {.n = SANDS_HID_PANES + 1};
            const SandsHidPanes *p = &nv2a_hw_hidden_panes[frame & 15];
            const uint32_t whose = __atomic_load_n(&p->frame, __ATOMIC_ACQUIRE), n = p->n;
            s_hid.panes = &none;
            if (whose == (0x10000u | (frame & 0xFFFF)) && n <= SANDS_HID_PANES) {
                now.n = n;
                memcpy(now.pane, p->pane, n * sizeof *now.pane);
                if (__atomic_load_n(&p->frame, __ATOMIC_ACQUIRE) == whose) s_hid.panes = &now;
            }
        }
        s_hid_count.maps++; s_hid_count.age += s_hid.frame - frame;
    }
    s_hid_count.objects += n;
    sands_hid_gone(&s_hid);
    sands_hid_glass(&s_hid, nv2a_hw_hidden_glass);
    s_hid_count.walk += sands_hid_ns() - start;
    sands_hid_move(&s_hid);
    s_hid_count.usable += (uint64_t)s_hid.usable;
    if (nv2a_hw_cull_mode()) {              /* the single draws are tested by the executor, which is some frames behind */
        static uint32_t maps;
        /* A map of every other view does: it is turned to the camera of each. */
        s_hid_unmapped = s_hid.usable && s_hid.frame & 1;
        const uint32_t without = s_hid_unmapped ? 0x100 : 0;
        if (s_hid.usable && nv2a_hw_cull_mode() >= 3) { memcpy(nv2a_hw_cull_maps[++maps & 7], s_hid.now, sizeof s_hid.now); sands_hid_mark(4, (maps & 7) | without); }
        else sands_hid_mark(4, 15 | without);
    }
}

static int s_hid_walked;                /* walk.inc has done this view, sands_walk_test included */
void sands_hid_scene(uint32_t world, uint32_t display)
{
    uint64_t start;
    uint32_t node, n = 0;
    int skip_marked;
    if (s_hid_walked) return;
    if (!sands_hid_open(display)) return;
    start = sands_hid_ns();
    skip_marked = HID_U(0x430EA8) != 0;
    /* 4: beyond the edges, as the title has just found. What leaves the
     * screen counts as gone, and its cells leave with it. */
    for (node = HID_U(world + 0x38); node && n < 8192; node = HID_U(node), n++) {
        const uint32_t object = HID_U(node + 4), flags = HID_U(object + 4);
        if (!(flags & 4) && sands_hid_wanted(object, flags, skip_marked)) sands_hid_note(object, 0);
    }
    sands_hid_close(n, start);
    start = sands_hid_ns() - start;
    s_hid_count.ns += start; s_hid_worth.ns += start;
}

/* The draws from here on belong to this object: the renderer notes whether
 * they are transparent and write their depth. */
static int s_hid_owned;
static void sands_hid_owner_at(uint32_t place)
{
    if (place || s_hid_owned) sands_hid_mark(3, place);
    s_hid_owned = place != 0;
}
static void sands_hid_owner(uint32_t object) { sands_hid_owner_at(object ? *sands_hid_place(&s_hid, object) : 0); }
void sands_hid_owns(uint32_t object) { if (sands_hid_on()) sands_hid_owner(object); }

/* An object about to be drawn: now and then the renderer is told where its box is, and looks whether its draws are
 * there. One question at a time for each object; one that was lost with its mark is asked again. */
static int sands_hid_look(uint32_t place)
{
    const SandsHidObject *o = &s_hid.object[place - 1];
    const SandsHidCamera *c = &s_hid.camera[s_hid.frame % SANDS_HID_FRAMES];
    SandsHidWant *w = &nv2a_hw_hidden_want[place];
    int x0, y0, x1, y1;
    float far;
    if (!place || o->known & 1 || (o->known & 2 && ((s_hid.frame + place) & 63)) || o->seen != s_hid.frame || !nv2a_hw_cull_mode()) return 0;
    if (__atomic_load_n(&w->asked, __ATOMIC_ACQUIRE) && s_hid.frame - w->view < 64) return 0;
    /* Of some the renderer never finds out, and each question costs it a look at every draw. */
    if (w->object != o->object) { w->object = o->object; w->tries = 0; }
    if (!(o->known & 2) && w->tries >= 6 && ((s_hid.frame + place) & 63)) return 0;
    w->tries++;
    if (!sands_hid_cells(c, o->box, 0, &x0, &y0, &x1, &y1, &w->near, &far) || x0 > x1 || y0 > y1) return 0;
    w->cell[0] = (int16_t)x0; w->cell[1] = (int16_t)y0; w->cell[2] = (int16_t)x1; w->cell[3] = (int16_t)y1;
    w->size = 0.5f * (o->box[3] - o->box[0] + o->box[4] - o->box[1] + o->box[5] - o->box[2]);
    w->view = s_hid.frame;
    __atomic_store_n(&w->asked, 1, __ATOMIC_RELEASE);
    s_hid_owned = 1;
    return sands_hid_mark(5, place);
}

/* Whether to leave out the drawing of this object. In the check it is drawn
 * after all others, between marks that count its pixels. */
static uint32_t s_hid_late[SANDS_HID_OBJECTS], s_hid_nlate;
/* walk.inc: sands_hid_test, done for the whole view at once; the place in object[] + 1. */
static int sands_walk_hidden(uint32_t object, uint32_t *place);
int sands_hid_skip(uint32_t object)
{
    uint32_t place;
    if (!sands_hid_on()) return 0;
    s_hid_count.asked++;
    if (!sands_walk_hidden(object, &place)) { if (!sands_hid_look(place)) sands_hid_owner_at(place); return 0; }
    s_hid_count.hidden++; s_hid_worth.hidden++;
    if (nv2a_hw_hidden_mode() == 2 && s_hid_nlate < SANDS_HID_OBJECTS) s_hid_late[s_hid_nlate++] = object;
    return 1;
}

/* The passes after the walk draw objects once more: the light of each lamp on
 * every object it reaches (sub_000CCD30), and a list (sub_0030AA80). All walls
 * are drawn by now, so the check counts in place. */
static float s_hid_lamp[6];
static int s_hid_lit;
void sands_hid_lamp(uint32_t lamp) { s_hid_lit = sands_hid_on() && sands_hid_bounds(lamp, s_hid_lamp); }
int sands_hid_again(uint32_t object, int lamp)
{
    const int mode = sands_hid_on() ? nv2a_hw_hidden_mode() : 0;
    const uint16_t place = mode ? *sands_hid_place(&s_hid, object) : 0;
    const SandsHidObject *o = &s_hid.object[place - 1];
    int hidden, dark = 0;
    if (!mode || !place || o->seen != s_hid.frame) return 0;
    hidden = sands_hid_is(o);
    if (!hidden && lamp && s_hid_lit) {                 /* where the light meets the object */
        float box[6];
        for (int i = 0; i < 3; i++) {
            box[i] = fmaxf(o->box[i], s_hid_lamp[i]); box[i + 3] = fminf(o->box[i + 3], s_hid_lamp[i + 3]);
            if (box[i] > box[i + 3]) box[i] = box[i + 3] = 0.5f * (box[i] + box[i + 3]);
        }
        dark = sands_hid_box(&s_hid, box);
    }
    s_hid_count.again++; s_hid_count.unseen += (uint64_t)hidden; s_hid_count.dark += (uint64_t)dark;
    if (mode == 2 && (hidden || dark)) { sands_hid_mark(1, hidden ? place : 20000u + place); return 0; }      /* the part a lamp does not reach may be seen */
    if (!hidden && !dark) sands_hid_owner(object);
    return hidden || dark;
}
void sands_hid_again_end(void)
{
    if (!sands_hid_on()) return;
    if (nv2a_hw_hidden_mode() == 2) sands_hid_mark(2, 0);
    sands_hid_owner(0);
}

/* Dust, sparks, smoke (sub_003030F0): their squares are built anew each frame,
 * and most clouds of a room lie beyond the edges, behind the camera or behind
 * a wall. The particles have moved already; only the squares and their draw
 * are left out. In the check they are drawn and counted, and every corner has
 * to lie in the box. */
static struct { float box[6]; uint32_t n; } s_hid_cloud[64];
static uint32_t s_hid_clouds;
static struct { uint64_t asked, beyond, behind, grains, corners, out, not[3]; } s_hid_grain;      /* not: why a cloud was not asked about */
/* Behind walls two views in a row, as for objects. */
static struct { uint32_t object, frame, drawn; } s_hid_cloudy[256];     /* drawn: the last view in which it was looked at and seen */
int sands_hid_grains(uint32_t object)
{
    const int mode = nv2a_hw_hidden_mode();
    static const SandsCullEdges edges = {-3, -3, 643, 483};
    const SandsHidCamera *c = &s_elem.camera;
    const uint32_t r = HID_U(0x758E34), m = HID_U(r + 0x6C) & 0x10000 ? HID_U(r + 0x920) : r + 0x420, geometry = HID_U(HID_U(object + 0x14)), kind = HID_U(geometry);
    const uint32_t clouds = HID_U(geometry + 0x34), all = HID_U(clouds + 4);
    __typeof__(&s_hid_cloudy[0]) past = &s_hid_cloudy[object * 2654435761u >> 24];
    int beyond = 1, seen = 0;
    s_hid_clouds = 0;
    if (!mode) return 0;
    if (!sands_elem_camera(r)) { s_hid_grain.not[0]++; return 0; }
    if ((HID_U(kind + 0x14) & 0x10000000 && HID_U(kind + 0x24)) || !all || all > 64) { s_hid_grain.not[2]++; return 0; }
    /* The squares are placed where the matrix on the stack says; without
     * 0x10000 the title puts the view's own there itself, the first of the stack. */
    float place[16];
    SandsCullRows rows;
    memcpy(place, (const void *)(g_xbox_mem_offset + m), sizeof place);
    sands_elem_rows(&rows, place, c->f, c->cx, c->cy);
    s_hid_grain.not[1] += (uint64_t)(m != r + 0x420);
    if (past->object == object && past->drawn && s_elem.view - past->drawn < 4 && mode != 2) return 0;      /* seen a moment ago: every fourth view is enough */
    s_hid_grain.asked++;
    for (uint32_t k = 0; k < all && (!seen || mode == 2); k++) {
        const uint32_t cloud = HID_U(clouds) + k * 0xD0, n = HID_U(cloud + 0xC0) >> 16, grains = HID_U(cloud + 0xC4);
        const uint32_t own = HID_U(cloud + 0x40) ? cloud : HID_U(object + 0xC);
        float axis = 1.01f;
        s_hid_cloud[k].n = grains ? n : 0;
        if (!n || !grains) continue;
        for (int i = 0; i < 3; i++) {
            float l = 0;
            for (int j = 0; j < 3; j++) l += HID_F(own + 16 * i + 4 * j) * HID_F(own + 16 * i + 4 * j);
            axis = fmaxf(axis, sqrtf(l) * 1.01f);
        }
        sands_hid_cloud(s_hid_cloud[k].box, (const uint8_t *)(g_xbox_mem_offset + grains), n, axis,
                        fmaxf(fabsf(HID_F(kind + 0x60)), fabsf(HID_F(kind + 0x68))), HID_U(kind + 0x14) & 0x20 ? HID_F(kind + 0x88) : 0);
        s_hid_grain.grains += n;
        if (sands_cull_beyond(&rows, s_hid_cloud[k].box, &edges)) continue;
        beyond = 0;
        if (!s_hid_worth.on || !s_hid.usable || !sands_cull_behind(&rows, s_hid_cloud[k].box, s_hid.now)) seen = 1;
    }
    if (mode == 2) s_hid_clouds = all;                            /* for sands_hid_grains_check */
    if (seen) { if (past->object != object) { past->object = object; past->frame = 0; } past->drawn = s_elem.view; return 0; }
    if (!beyond) {
        const int again = past->object == object && past->frame + 1 == s_elem.view;
        past->object = object; past->frame = s_elem.view;
        if (!again) return 0;
        s_hid_grain.behind++; s_hid_worth.hidden++;
    } else s_hid_grain.beyond++;
    if (mode == 2) { sands_hid_mark(1, beyond ? 59998 : 59999); return 0; }
    return 1;
}
/* The check: the corners just built, four for each particle, cloud after cloud. */
void sands_hid_grains_check(void)
{
    uint32_t at;
    if (!s_hid_clouds) return;
    sands_hid_mark(2, 0);
    at = HID_U(HID_U(0x758E48) + 0xC);
    for (uint32_t k = 0; k < s_hid_clouds; k++)
        for (uint32_t i = 0; i < 4 * s_hid_cloud[k].n; i++, at += 12) {
            int in = 1;
            for (int j = 0; j < 3; j++) in &= HID_F(at + 4 * j) >= s_hid_cloud[k].box[j] && HID_F(at + 4 * j) <= s_hid_cloud[k].box[j + 3];
            s_hid_grain.corners++; s_hid_grain.out += (uint64_t)!in;
        }
    s_hid_clouds = 0;
}

static void sands_hid_tell(uint32_t place)
{
    const SandsHidObject *o = &s_hid.object[place - 1];
    const SandsHidCamera *c = &s_hid.camera[s_hid.frame % SANDS_HID_FRAMES], *s = &s_hid.camera[s_hid.depth_frame % SANDS_HID_FRAMES];
    int x0 = 0, y0 = 0, x1 = -1, y1 = -1;
    float near = 0, far = 0, most = 0, way = 0;
    if (!place || place > SANDS_HID_OBJECTS) return;
    const int on = sands_hid_cells(c, o->box, 0, &x0, &y0, &x1, &y1, &near, &far);
    for (int y = y0 < 0 ? 0 : y0; on && y <= y1 && y < SANDS_HID_H; y++)
        for (int x = x0 < 0 ? 0 : x0; x <= x1 && x < SANDS_HID_W; x++) most = fmaxf(most, s_hid.now[y * SANDS_HID_W + x]);
    nv2a_hw_hidden_rect[place][0] = (int16_t)(on ? x0 : 0); nv2a_hw_hidden_rect[place][1] = (int16_t)(on ? y0 : 0);
    nv2a_hw_hidden_rect[place][2] = (int16_t)(on ? x1 : 79); nv2a_hw_hidden_rect[place][3] = (int16_t)(on ? y1 : 59);
    for (int i = 0; i < 3; i++) way += (c->eye[i] - s->eye[i]) * (c->eye[i] - s->eye[i]);
    snprintf(nv2a_hw_hidden_why[place], sizeof *nv2a_hw_hidden_why, "%08X state %08X run %u glass %u wrote %u box %.2f %.2f %.2f %.2f %.2f %.2f cells %d: %d %d %d %d near %.2f, farthest wall %.2f; view %u map %u still %d eye moved %.3f, forward %.3f",
             o->object, HID_U(o->object + 4), o->run, o->glass, o->wrote, o->box[0], o->box[1], o->box[2], o->box[3], o->box[4], o->box[5],
             on, x0, y0, x1, y1, near, most, s_hid.frame, s_hid.depth_frame, s_hid.still, sqrtf(way),
             c->axis[2][0] * s->axis[2][0] + c->axis[2][1] * s->axis[2][1] + c->axis[2][2] * s->axis[2][2]);
}
int sands_hid_checks(void) { return sands_hid_on() && nv2a_hw_hidden_mode() == 2; }
uint32_t sands_hid_late(void)
{
    if (!s_hid_nlate) return 0;
    sands_hid_tell(*sands_hid_place(&s_hid, s_hid_late[s_hid_nlate - 1]));
    sands_hid_mark(1, *sands_hid_place(&s_hid, s_hid_late[s_hid_nlate - 1]));
    return s_hid_late[--s_hid_nlate];
}

void sands_hid_end(void)
{
    static uint64_t next;
    uint64_t now, views, bad, pixels;
    uint32_t unowned;
    if (!sands_hid_on()) return;
    if (nv2a_hw_hidden_mode() == 2) sands_hid_mark(2, 0);
    sands_hid_owner(0);
    if (s_hid_unmapped) sands_hid_mark(4, 0x200);
    else if (s_hid.camera_frame[s_hid.frame % SANDS_HID_FRAMES] == s_hid.frame) sands_hid_mark(0, s_hid.frame);
    s_hid_unmapped = 0;
    now = sands_hid_ns();
    if (now < next || !s_hid_count.views) return;
    extern int sands_verbose(void);
    if (next && sands_verbose()) {
        const double v = (double)s_hid_count.views, m = s_hid_count.maps ? (double)s_hid_count.maps : 1;
        nv2a_hw_hidden_checked(&views, &bad, &pixels, &unowned);
        fprintf(stderr, "[HID] a view: %.0f objects, %.1f on screen, %.1f of them hidden; depth map %.2f, %.1f views old, usable %.2f; %.0f us (%.0f)",
                (double)s_hid_count.objects / v, (double)s_hid_count.asked / v, (double)s_hid_count.hidden / v,
                (double)s_hid_count.maps / v, (double)s_hid_count.age / m, (double)s_hid_count.usable / v, (double)s_hid_count.ns / v / 1000,
                (double)s_hid_count.walk / v / 1000);
        fprintf(stderr, "; rested %u times", s_hid_worth.rests);
        if (s_hid.count) fprintf(stderr, "; of 4800 cells lost to glass %.0f, with whole objects %.0f, with what moved %.0f", (double)s_hid.lost[0] / v, (double)s_hid.lost[1] / v, (double)s_hid.lost[2] / v);
        memset(s_hid.lost, 0, sizeof s_hid.lost);
        s_hid.count = getenv("SANDS_STATS") != NULL;
        fprintf(stderr, "; glass of nobody %.1f; drawn again %.1f, %.1f hidden, %.1f unlit", (double)unowned / v, (double)s_hid_count.again / v, (double)s_hid_count.unseen / v, (double)s_hid_count.dark / v);
        if (views) fprintf(stderr, "; marks without room %u %u %u %u", s_hid_missed[0], s_hid_missed[1], s_hid_missed[2], s_hid_missed[3]);
        if (views) fprintf(stderr, "; checked %llu, seen in %llu, %llu pixels", (unsigned long long)views, (unsigned long long)bad, (unsigned long long)pixels);
        fprintf(stderr, "; clouds %.1f, %.1f beyond the edges, %.1f behind walls, %.0f grains", (double)s_hid_grain.asked / v,
                (double)s_hid_grain.beyond / v, (double)s_hid_grain.behind / v, (double)s_hid_grain.grains / v);
        fprintf(stderr, " (%.1f with a matrix of their own; not asked: another camera %.1f, another kind %.1f)",
                (double)s_hid_grain.not[1] / v, (double)s_hid_grain.not[0] / v, (double)s_hid_grain.not[2] / v);
        if (s_hid_grain.corners) fprintf(stderr, "; of %llu corners %llu out of their box", (unsigned long long)s_hid_grain.corners, (unsigned long long)s_hid_grain.out);
        s_hid_grain = (__typeof__(s_hid_grain)){0};
        fputc('\n', stderr);
    }
    next = now + 5000000000u;
    memset(&s_hid_count, 0, sizeof s_hid_count);
}
