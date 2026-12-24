/* The title's walk over the objects of a world, once a view: sub_0002FA00 and
 * what it calls (sub_0007BBA0, sub_0007B500, sub_0007B730, sub_000307F0). For
 * each object it decides whether it lies beyond the edges of the screen (bit 4
 * of +4) and how fine it is drawn (+0x1C). The same arithmetic here.
 *
 * Some 500 objects with five cold lines each, one after another down a list:
 * the title spent 1.3 ms of a frame waiting for them, then hidden_title.inc
 * went down the same list, and then the drawing. Here the last walk's pointers
 * bring the lines in ahead of time, and the objects that a wall hides are found
 * while everything about them is at hand. */
typedef struct {
    uint32_t object, matrix, bounds, range;     /* as in the last walk: hints, never relied on */
    uint16_t place;                             /* in s_hid.object[] + 1; 0: not noted */
    uint8_t hidden, spare;
} SandsWalked;
enum { SANDS_WALK_WORLDS = 4, SANDS_WALK_OBJECTS = 2048, SANDS_WALK_AHEAD = 6 };
static struct {
    uint32_t world, count, used;
    SandsWalked seen[SANDS_WALK_OBJECTS];
} s_walk[SANDS_WALK_WORLDS];
static uint32_t s_walk_now, s_walk_at, s_walk_uses;

#if defined(__aarch64__)
#define WALK_SOON(va) __asm__ volatile("prfm pldl1keep, [%0]" :: "r"(g_xbox_mem_offset + (uint32_t)(va)))
#define WALK_HOST(p) __asm__ volatile("prfm pldl1keep, [%0]" :: "r"(p))
#else
#define WALK_SOON(va) ((void)(va))
#define WALK_HOST(p) ((void)(p))
#endif

typedef float WalkF __attribute__((vector_size(16)));
typedef int32_t WalkI __attribute__((vector_size(16)));
typedef struct {
    WalkF x, y, z;                              /* the four sides of what the camera sees */
    WalkI far_x, far_y, far_z;                  /* the corner of a box that lies farthest inwards: its greatest ... */
    float front[3], limit, eye[3];
    int front_far[3];
    int any;
} WalkEdges;

static inline int walk_any(WalkI v)
{
#if defined(__aarch64__)
    return vmaxvq_u32((uint32x4_t)v) != 0;
#else
    return (v[0] | v[1] | v[2] | v[3]) != 0;
#endif
}

static void walk_edges(WalkEdges *e)
{
    static const uint32_t side[4] = {0x46B164, 0x46B158, 0x46B17C, 0x46B170}, sign[4] = {0x46B12C, 0x46B128, 0x46B134, 0x46B130};
    const uint8_t *signs = (const uint8_t *)g_xbox_mem_offset;
    for (int i = 0; i < 4; i++) {
        e->x[i] = HID_F(side[i]); e->y[i] = HID_F(side[i] + 4); e->z[i] = HID_F(side[i] + 8);
        e->far_x[i] = -(signs[sign[i]] != 0); e->far_y[i] = -(signs[sign[i] + 1] != 0); e->far_z[i] = -(signs[sign[i] + 2] != 0);
    }
    for (int i = 0; i < 3; i++) {
        e->front[i] = HID_F(0x46B140 + 4 * i); e->front_far[i] = signs[0x46B138 + i] != 0;
        e->eye[i] = HID_F(0x46B14C + 4 * i);
    }
    e->limit = HID_F(0x46B13C);
}
static inline WalkF walk_all(float v) { return (WalkF){v, v, v, v}; }
static inline WalkF walk_pick(WalkI far, float greatest, float least)
{
    return (WalkF)((far & (WalkI)walk_all(greatest)) | (~far & (WalkI)walk_all(least)));
}

/* sub_0007BBA0: whether the object lies beyond an edge. */
static inline int walk_beyond(const WalkEdges *e, uint32_t object)
{
    const uint32_t b = HID_U(object + 0x10);
    uint32_t m;
    if (!b) return 0;
    m = HID_U(object + 0xC);
    if ((HID_U(b + 0x14) & ~1u) == 0xFFFFFFFEu) {                   /* a sphere */
        const float r = HID_F(b + 0xC), back = 0.0f - r;
        const float x = HID_F(b), y = HID_F(b + 4), z = HID_F(b + 8);
        float at[3] = {x, y, z};
        if (HID_U(m + 0x40) & 0x3C) {
            at[0] = (HID_F(m + 0x20) * z + HID_F(m + 0x10) * y) + HID_F(m) * x;
            at[1] = (HID_F(m + 4) * x + HID_F(m + 0x24) * z) + HID_F(m + 0x14) * y;
            at[2] = (HID_F(m + 8) * x + HID_F(m + 0x28) * z) + HID_F(m + 0x18) * y;
        }
        for (int i = 0; i < 3; i++) at[i] = HID_F(m + 0x30 + 4 * i) + at[i];
        {
            const WalkF none = {0, 0, 0, 0};
            const WalkF dx = (walk_all(at[0]) + walk_pick((WalkI)(e->x > none), r, back)) - walk_all(e->eye[0]);
            const WalkF dy = (walk_all(at[1]) + walk_pick((WalkI)(e->y > none), r, back)) - walk_all(e->eye[1]);
            const WalkF dz = (walk_all(at[2]) + walk_pick((WalkI)(e->z > none), r, back)) - walk_all(e->eye[2]);
            return walk_any((WalkI)(none > (e->z * dz + e->x * dx) + e->y * dy));
        }
    } else {
        float hi[3], lo[3];
        for (int i = 0; i < 3; i++) {
            const float at = HID_F(m + 0x30 + 4 * i);
            hi[i] = (HID_F(b + 0xC + 4 * i) + at) - e->eye[i];
            lo[i] = (HID_F(b + 4 * i) + at) - e->eye[i];
        }
        if (e->limit > (e->front[2] * (e->front_far[2] ? hi[2] : lo[2]) + e->front[1] * (e->front_far[1] ? hi[1] : lo[1])) +
                       e->front[0] * (e->front_far[0] ? hi[0] : lo[0])) return 1;
        return walk_any((WalkI)(walk_all(e->limit) > (e->z * walk_pick(e->far_z, hi[2], lo[2]) + e->y * walk_pick(e->far_y, hi[1], lo[1])) +
                                                     e->x * walk_pick(e->far_x, hi[0], lo[0])));
    }
}

static inline float walk_distance(uint32_t object, uint32_t camera)
{
    const uint32_t m = HID_U(object + 0xC);
    const float z = HID_F(m + 0x38) - HID_F(camera + 0x38), y = HID_F(m + 0x34) - HID_F(camera + 0x34), x = HID_F(m + 0x30) - HID_F(camera + 0x30);
    return (z * z + y * y) + x * x;
}

/* sub_000307F0: how fine, 1 to 255, from the size on the screen; the square
 * root is the title's, from a table. */
static inline uint8_t walk_fineness(uint32_t object, float distance)
{
    const uint32_t display = HID_U(0x758E34), b = HID_U(object + 0x10);
    float size, scale, most;
    int32_t bits, root;
    int64_t whole;
    if (distance == HID_F(0x429350) || !display) return 0xFF;
    scale = HID_F(display + 0xE4);
    if (HID_U(b + 0x14) == 0xFFFFFFFFu) {
        const float r = HID_F(b + 0xC);
        size = (scale * scale) * (r * r) / distance;
    } else {
        const uint32_t s = HID_U(object) & 0x80000 ? b + 0x30 : b;
        const float x = HID_F(s + 0xC) - HID_F(s), y = HID_F(s + 0x10) - HID_F(s + 4), z = HID_F(s + 0x14) - HID_F(s + 8);
        size = ((z * z + y * y) + x * x) * (scale * scale / distance);
    }
    memcpy(&bits, &size, 4);
    root = (int32_t)((uint32_t)((int32_t)((uint32_t)(bits & 0x7F800000) + 0x3F800000u) >> 1) & 0x7F800000u) + (int32_t)HID_U(0x649168 + 4 * (bits >> 13 & 0x7FF));
    memcpy(&size, &root, 4);
    size = HID_F(display + 0x7C) * size;
    most = HID_F(0x429340);
    if (size >= most) size = most;
    if (!(size > -9.2e18f && size < 9.2e18f)) return 1;               /* what the title's conversion leaves in the low byte is 0 */
    whole = (int64_t)size;
    return (uint8_t)whole ? (uint8_t)whole : 1;
}

/* Of the object as it is on the screen: its mark, its fineness. */
static uint32_t sands_walk(uint32_t world, int noting)
{
    const uint32_t camera = HID_U(world + 0x30), least = HID_U(world + 0x480);
    const uint32_t skip_marked = HID_U(0x430EA8);
    const float no_range = HID_F(0x429344);
    WalkEdges edges;
    SandsWalked *w;
    uint32_t node, n = 0, k = 0, count;
    for (uint32_t i = 1; i < SANDS_WALK_WORLDS && s_walk[k].world != world; i++)
        if (s_walk[i].world == world || s_walk[i].used < s_walk[k].used) k = i;
    if (s_walk[k].world != world) { s_walk[k].world = world; s_walk[k].count = 0; }
    s_walk[k].used = ++s_walk_uses;
    s_walk_now = k; s_walk_at = 0;
    w = s_walk[k].seen; count = s_walk[k].count;
    walk_edges(&edges);
    for (uint32_t i = 0; i < SANDS_WALK_AHEAD && i < count; i++) { WALK_SOON(w[i].object); WALK_SOON(w[i].matrix + 0x30); WALK_SOON(w[i].bounds); }
    for (node = HID_U(world + 0x38); node; node = HID_U(node), n++) {
        const uint32_t object = HID_U(node + 4);
        uint32_t flags = HID_U(object + 4) | 4, range;
        SandsWalked *s = n < SANDS_WALK_OBJECTS ? &w[n] : &w[SANDS_WALK_OBJECTS - 1];
        uint32_t place = 0;
        if (n + SANDS_WALK_AHEAD < count) {
            const SandsWalked *a = s + SANDS_WALK_AHEAD;
            WALK_SOON(a->object); WALK_SOON(a->object + 0x1C);
            WALK_SOON(a->matrix); WALK_SOON(a->matrix + 0x40);
            WALK_SOON(a->bounds); WALK_SOON(a->bounds + 0x17);
            if (a->range) WALK_SOON(a->range + 0x34);
            if (a->place && noting) { WALK_HOST(&s_hid.object[a->place - 1]); WALK_HOST((const char *)&s_hid.object[a->place] - 1); }
        }
        HID_U(object + 4) = flags;
        s->hidden = 0;
        if (s->object != object) { s->object = object; s->matrix = HID_U(object + 0xC); s->bounds = HID_U(object + 0x10); s->range = HID_U(object + 0x18); s->place = 0; }
        if (!(flags & 0x40000) || HID_U(object + 8) & 8) { s->place = 0; continue; }
#define WALK_B(va) (*(uint8_t *)(g_xbox_mem_offset + (uint32_t)(va)))
        if (skip_marked && flags & 0x20000) { WALK_B(object + 0x1C) = 0; s->place = 0; continue; }
        if (!(flags & 0x10000000)) {
            float reach;
            range = HID_U(object + 0x18);
            if (range && (reach = HID_F(range + 0x34), reach >= no_range) && !(reach > -2.0f && reach <= -1.0f)) {
                const float distance = walk_distance(object, camera);
                if (!(reach > distance)) { WALK_B(object + 0x1C) = 0; s->place = 0; continue; }
            } else if (least != 0xFFFFFFFFu && (int32_t)WALK_B(object + 0x1C) < (int32_t)least) {
                WALK_B(object + 0x1C) = walk_fineness(object, walk_distance(object, camera));
                s->place = 0;
                continue;
            } else if (walk_beyond(&edges, object)) { WALK_B(object + 0x1C) = 0; s->place = 0; continue; }
        }
        WALK_B(object + 0x1C) = walk_fineness(object, walk_distance(object, camera));
        HID_U(object + 4) = flags &= ~4u;
        if (noting && sands_hid_wanted(object, flags, skip_marked != 0)) place = sands_hid_note(object, s->place);
        s->place = (uint16_t)place;
    }
    s_walk[k].count = n < SANDS_WALK_OBJECTS ? n : SANDS_WALK_OBJECTS - 1;
    return n;
}

/* sands_hid_test for each object of the view, while the depths are at hand. */
static void sands_walk_test(void)
{
    SandsWalked *w = s_walk[s_walk_now].seen;
    const uint32_t count = s_walk[s_walk_now].count;
    for (uint32_t i = 0; i < count; i++) {
        uint32_t place = w[i].place;
        if (i + 4 < count && w[i + 4].place) WALK_HOST(&s_hid.object[w[i + 4].place - 1]);
        if (!place) continue;
        if (s_hid.object[place - 1].object != w[i].object) {          /* a clean-up has moved it */
            place = *sands_hid_place(&s_hid, w[i].object);
            w[i].place = (uint16_t)place;
        }
        w[i].hidden = (uint8_t)sands_hid_test_at(&s_hid, place);
    }
}

/* Asked in the order of the list, objects without a drawing left out. */
static int sands_walk_hidden(uint32_t object, uint32_t *place)
{
    const SandsWalked *w = s_walk[s_walk_now].seen;
    if (s_hid_walked)
        for (uint32_t i = s_walk_at; i < s_walk[s_walk_now].count; i++)
            if (w[i].object == object) { s_walk_at = i + 1; *place = w[i].place; return w[i].hidden; }
    *place = *sands_hid_place(&s_hid, object);
    return sands_hid_test_at(&s_hid, *place);
}

extern void sub_0002FA00_gen(void);
void sub_0002FA00(void)                         /* ebx: the world, esi: the display */
{
    static int on = -1;
    const uint32_t world = g_ebx, display = g_esi;
    if (on < 0) { const char *e = getenv("SANDS_WALK"); on = !e || *e != '0'; }
    s_hid_walked = 0;
    if (!on) { sub_0002FA00_gen(); return; }
    {
        const int noting = sands_hid_open(display);
        uint64_t start = sands_hid_ns(), close;
        const uint32_t n = sands_walk(world, noting);
        if (noting) {
            close = sands_hid_ns();
            sands_hid_close(n, start);
            sands_walk_test();
            start = sands_hid_ns() - close + n * 100;                 /* the walk itself is the title's; noting costs little */
            s_hid_count.ns += start; s_hid_worth.ns += start;
        }
        s_hid_walked = 1;
    }
    g_esp += 4;
}
