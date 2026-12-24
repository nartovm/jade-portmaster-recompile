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

static SandsHidden s_hid;
/* Where little is hidden (an open place; water or mist before everything) the
 * search costs more than it saves. It is weighed over a second or so; then it
 * rests, and tries again. */
enum { SANDS_HID_TRIAL = 24, SANDS_HID_REST = 200 };
#define SANDS_HID_SAVES 45000u                              /* ns of the title's time, an object left out */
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
static int sands_hid_mark(uint32_t kind, uint32_t value)
{
    const uint32_t device = HID_U(0x37B648);
    uint32_t put;
    if (!device || HID_U(device + 8) & 4) return 0;          /* recording a list of its own */
    put = HID_U(device);
    if (put + 8 > HID_U(device + 4)) return 0;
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

/* The box the title itself tests against the edges of the screen (sub_0007BBA0). */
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
    } else
        for (int i = 0; i < 3; i++) {
            const float at = HID_F(m + 0x30 + 4 * i);
            box[i] = HID_F(b + 4 * i) + at; box[i + 3] = HID_F(b + 12 + 4 * i) + at;
        }
    for (int i = 0; i < 3; i++)
        if (!(box[i] <= box[i + 3]) || !(fabsf(box[i]) < 1e6f) || !(fabsf(box[i + 3]) < 1e6f)) return 0;
    return 1;
}

/* A view begins: whether its objects are to be noted, then sands_hid_close. */
static int sands_hid_open(uint32_t display)
{
    SandsHidCamera camera;
    if (!nv2a_hw_hidden_mode()) return 0;
    if (s_hid_worth.rest) {
        s_hid_worth.on = 0;
        if (--s_hid_worth.rest) return 0;
        sands_hid_pause(&s_hid);
        s_hid_worth.on = 1;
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

/* The view's objects are noted; what follows decides which are hidden. */
static void sands_hid_close(uint32_t n, uint64_t start)
{
    const float *raw;
    uint32_t frame;
    if ((raw = nv2a_hw_hidden_take(&frame))) {
        frame = s_hid.frame - ((s_hid.frame - frame) & 0xFFFF);
        sands_hid_depth(&s_hid, frame, raw);
        s_hid_count.maps++; s_hid_count.age += s_hid.frame - frame;
    }
    s_hid_count.objects += n;
    sands_hid_gone(&s_hid);
    sands_hid_glass(&s_hid, nv2a_hw_hidden_glass);
    s_hid_count.walk += sands_hid_ns() - start;
    sands_hid_move(&s_hid);
    s_hid_count.usable += (uint64_t)s_hid.usable;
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
    if (!sands_walk_hidden(object, &place)) { sands_hid_owner_at(place); return 0; }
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
    hidden = o->run >= SANDS_HID_SURE;
    if (!hidden && lamp && s_hid_lit) {                 /* where the light meets the object */
        float box[6];
        for (int i = 0; i < 3; i++) {
            box[i] = fmaxf(o->box[i], s_hid_lamp[i]); box[i + 3] = fminf(o->box[i + 3], s_hid_lamp[i + 3]);
            if (box[i] > box[i + 3]) box[i] = box[i + 3] = 0.5f * (box[i] + box[i + 3]);
        }
        dark = sands_hid_box(&s_hid, box);
    }
    s_hid_count.again++; s_hid_count.unseen += (uint64_t)hidden; s_hid_count.dark += (uint64_t)dark;
    if (mode == 2 && (hidden || dark)) { sands_hid_mark(1, place); return 0; }
    if (!hidden && !dark) sands_hid_owner(object);
    return hidden || dark;
}
void sands_hid_again_end(void)
{
    if (!sands_hid_on()) return;
    if (nv2a_hw_hidden_mode() == 2) sands_hid_mark(2, 0);
    sands_hid_owner(0);
}

uint32_t sands_hid_late(void)
{
    if (!s_hid_nlate) return 0;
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
    if (s_hid.camera_frame[s_hid.frame % SANDS_HID_FRAMES] == s_hid.frame) sands_hid_mark(0, s_hid.frame);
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
        fprintf(stderr, "; glass of nobody %.1f; drawn again %.1f, %.1f hidden, %.1f unlit", (double)unowned / v, (double)s_hid_count.again / v, (double)s_hid_count.unseen / v, (double)s_hid_count.dark / v);
        if (views) fprintf(stderr, "; checked %llu, seen in %llu, %llu pixels", (unsigned long long)views, (unsigned long long)bad, (unsigned long long)pixels);
        fputc('\n', stderr);
    }
    next = now + 5000000000u;
    memset(&s_hid_count, 0, sizeof s_hid_count);
}
