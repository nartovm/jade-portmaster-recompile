/* elems.h in the title: sub_0030DF60 draws one piece of a mesh, all that has
 * one material. Part of hidden_title.inc; it goes on where the search for
 * hidden objects rests. */
#include "elems.h"
#include "writetrack.h"
enum { ELEM_VIEW = 0xD0 };                                     /* the camera in the title's display object */
extern SandsElem nv2a_hw_elems[SANDS_ELEMS];                    /* cull.inc */
extern SandsCullParts nv2a_hw_elem_parts[SANDS_ELEMS];
extern char nv2a_hw_elem_why[SANDS_ELEMS][320];                          /* the check: what was last left out of such a slot */
static struct {
    uint64_t drawn, beyond, backs, behind, asked, changed, refused, late;
    uint64_t views;
    int open;                                                   /* 1 a question is under way, 2 the check counts */
    SandsElem *now;                                             /* what it is about */
    uint32_t geometry;
    uint64_t moving, boxed, lost, whys[SANDS_ELEM_WHYS];        /* corners elsewhere; boxes worked out here; no answer; by cause */
    int seen;                                                   /* the camera of this view is known */
    uint32_t view;
    SandsHidCamera camera;
} s_elem;

static int sands_elem_on(void)
{
    /* In this title a piece costs its thread some 3 us, less than to look at
     * it twice; in Warrior Within 22, and there it is on. */
    enum { USUAL = 0 };
    static int on = -1;
    if (on < 0) { const char *e = getenv("SANDS_ELEMS"); on = e && *e ? *e != '0' : USUAL; fprintf(stderr, "[SANDS] pieces that cannot be seen: %s\n", on ? "left out" : "drawn"); }
    return on;
}
/* SANDS_CULL=1 and 4: a piece is asked about as one box only. */
static int sands_elem_strewn(void) { return nv2a_hw_cull_mode() == 3 || nv2a_hw_cull_mode() == 5; }
static void sands_elem_stats(void);
static void sands_elem_view(uint32_t display)
{
    extern int sands_verbose(void);
    static uint64_t next;
    const uint64_t now = sands_hid_ns();
    if (now >= next) { if (next && sands_verbose() && s_elem.views) sands_elem_stats(); next = now + 5000000000u; }
    s_elem.seen = nv2a_hw_cull_mode() && sands_hid_camera(display, &s_elem.camera) != NULL;
    s_elem.view++; s_elem.views++;
}
/* Whether what is drawn now is seen by the camera of this view, not by that of a mirror or a shadow. */
static int sands_elem_camera(uint32_t r)
{
    const uint32_t v = r + ELEM_VIEW;
    const SandsHidCamera *c = &s_elem.camera;
    if (!s_elem.seen || HID_F(v + 0x14) != c->f || HID_F(v + 0x18) != c->f || HID_F(0x440C00 + 0x28) != c->a || HID_F(0x440C00 + 0x38) != c->b) return 0;
    for (int i = 0; i < 3; i++) if (HID_F(v + 0xC0 + 4 * i) != c->eye[i]) return 0;
    return 1;
}
/* mesh.inc, for each copy of a piece's corners. */
void sands_elem_points(uint32_t points, uint32_t lo, uint32_t count)
{
    if (s_elem.open == 1) sands_elem_corners(s_elem.now, HID_U(s_elem.geometry + 0xC), points, lo, count);
}
static uint32_t sands_elem_words(uint32_t element, uint32_t geometry)
{
    uint32_t w[8];
    for (int i = 0; i < 5; i++) w[i] = HID_U(element + 4 * i);
    w[5] = geometry; w[6] = HID_U(geometry + 8); w[7] = HID_U(geometry + 0xC);
    return sands_elem_sum(w, 8);
}
/* The box of a copied piece as its corners are now. 0: they are elsewhere, or no numbers. */
static int sands_elem_measure(SandsElem *e, uint32_t geometry)
{
    float box[6];
    if (e->arrays != 1 || HID_U(geometry + 0xC) != e->points || !e->count || e->count > 65535) return 0;
    if (sands_track_still(&g_sands_heap_track, &e->block, e->points + 12 * e->lo, 12 * e->count)) return 2;
    sands_cull_points(box, (const uint8_t *)(g_xbox_mem_offset + e->points + 12 * e->lo), e->count);
    s_elem.boxed++;
    for (int i = 0; i < 6; i++) if (!(fabsf(box[i]) < 1e6f)) return 0;
    for (int i = 0; i < 3 && e->ranges; i++) { box[i] = fminf(box[i], e->box[i]); box[i + 3] = fmaxf(box[i + 3], e->box[i + 3]); }
    sands_elem_place(box, e->mid, e->half);
    return 1;
}
int sands_elem_skip(uint32_t element, uint32_t geometry)
{
    static SandsElemSight sight;                                /* of the object the last piece belonged to */
    static uint32_t sight_view;
    const uint32_t r = HID_U(0x758E34), view = s_elem.view;
    const SandsHidCamera *c = &s_elem.camera;
    const float *m = (const float *)(g_xbox_mem_offset + HID_U(r + 0x920));
    uint32_t state;
    SandsElem *e;
    int gone;
    if (!sands_elem_on()) return 0;
    if (sight_view != view || HID_F(r + ELEM_VIEW + 0x14) != c->f || memcmp(sight.m, m, sizeof sight.m)) {
        if (!nv2a_hw_hidden_mode() || !sands_elem_camera(r)) return 0;
        memcpy(sight.m, m, sizeof sight.m);
        sands_elem_sight(&sight, c->f, c->cx, c->cy);
        sight_view = view;
    }
    if (!(e = sands_elem_at(nv2a_hw_elems, element, view))) return 0;
    const SandsCullParts *parts = sands_elem_strewn() ? &nv2a_hw_elem_parts[e - nv2a_hw_elems] : NULL;
    __builtin_prefetch(&nv2a_hw_elems[sands_elem_first(element + 20)]);         /* the next one of the object */
    e->used = view;
    state = __atomic_load_n(&e->state, __ATOMIC_ACQUIRE);
    switch (state) {
    case SANDS_ELEM_ASKED:
        if (view - e->view < 64) { s_elem.late++; return 0; }
        s_elem.lost++;                                          /* the mark was lost */
        break;
    case SANDS_ELEM_REFUSED:
        s_elem.refused++; s_elem.whys[e->why < SANDS_ELEM_WHYS ? e->why : 0]++;
        if (view - e->view <= (e->why == SANDS_ELEM_OPEN || e->why == SANDS_ELEM_NO_DRAW || e->why == SANDS_ELEM_EMPTY ? 60u : 900u)) { s_elem.drawn++; return 0; }
        break;
    case SANDS_ELEM_KNOWN:
        if (view - e->view > 500 + ((element >> 2) & 255)) break;
        if (e->mesh && !e->boxed) {                             /* the first look at it */
            if (!sands_elem_measure(e, geometry)) { s_elem.moving++; return 0; }
            e->boxed = 1;
        }
        gone = sands_elem_gone(e, parts, &sight, s_hid_worth.on && s_hid.usable ? s_hid.now : NULL, view, SANDS_HID_SURE);
        if (!gone) { s_elem.drawn++; return 0; }
        /* Only now whether all this still holds. */
        if (e->sum != sands_elem_words(element, geometry) || !sands_track_clean(&g_sands_track, (const uint32_t (*)[2])e->range, e->ranges, &e->stamp)) { s_elem.changed++; break; }
        if (e->mesh) {
            const int same = sands_elem_measure(e, geometry);
            if (!same) { s_elem.moving++; return 0; }
            if (same == 1 && !(gone = sands_elem_gone(e, parts, &sight, NULL, view, SANDS_HID_SURE))) { s_elem.drawn++; return 0; }
        }
        if (gone == 1) s_elem.beyond++; else if (gone == 3) s_elem.backs++; else s_elem.behind++;
        if (nv2a_hw_hidden_mode() == 2) {                       /* the check draws it and counts */
            {
                const uint32_t slot = (uint32_t)(e - nv2a_hw_elems);
                snprintf(nv2a_hw_elem_why[slot], sizeof *nv2a_hw_elem_why, "%s; piece %08X slot %u ranges %u mesh %u; box %.3f %.3f %.3f half %.3f %.3f %.3f; axis %.4f %.4f %.4f cone %.4f reach %.4f; eye %.3f %.3f %.3f",
                         gone == 1 ? "beyond the edges" : gone == 2 ? "behind something" : "from behind", element, slot, e->ranges, e->mesh, e->mid[0], e->mid[1], e->mid[2], e->half[0], e->half[1], e->half[2],
                         e->axis[0], e->axis[1], e->axis[2], e->cone, e->reach, sight.eye[0], sight.eye[1], sight.eye[2]);
                sands_hid_mark(1, (gone == 2 ? 45000 : 40000) + slot); s_elem.open = 2;
            }
            return 0;
        }
        HID_U(r + 0x94) = geometry;
        return 1;
    default: break;
    }
    s_elem.drawn++;
    if (!s_elem.open) {
        e->sum = sands_elem_words(element, geometry); e->mine = sight.rows; e->view = view; e->why = 0; e->arrays = 0; e->count = 0; e->boxed = 0;
        memset(&e->block, 0, sizeof e->block);
        memset(&e->past, 0, sizeof e->past);
        __atomic_store_n(&e->state, SANDS_ELEM_ASKED, __ATOMIC_RELEASE);
        if (sands_hid_mark(6, (uint32_t)(e - nv2a_hw_elems))) { s_elem.open = 1; s_elem.now = e; s_elem.geometry = geometry; s_elem.asked++; }
        else __atomic_store_n(&e->state, SANDS_ELEM_NEW, __ATOMIC_RELEASE);
    }
    return 0;
}
int sands_elem_checks(void) { return nv2a_hw_hidden_mode() == 2; }      /* the check asks for room for its marks */
void sands_elem_done(void)
{
    if (!s_elem.open) return;
    if (s_elem.open == 2) sands_hid_mark(2, 0);
    else if (!sands_hid_mark(6, 0xFFFF)) s_elem.now->element = 0;       /* what follows would count as its own */
    s_elem.open = 0;
}
static void sands_elem_stats(void)
{
    const double views = s_elem.views ? (double)s_elem.views : 1;
    fprintf(stderr, "[HID] pieces a view: %.1f drawn, %.1f beyond the edges, %.1f from behind, %.1f behind walls; %.2f asked, %.2f changed, %.1f refused, %.1f that move, %.2f waited for, %.2f never answered; %.1f boxes\n",
            (double)s_elem.drawn / views, (double)s_elem.beyond / views, (double)s_elem.backs / views, (double)s_elem.behind / views, (double)s_elem.asked / views,
            (double)s_elem.changed / views, (double)s_elem.refused / views, (double)s_elem.moving / views, (double)s_elem.late / views, (double)s_elem.lost / views, (double)s_elem.boxed / views);
    fprintf(stderr, "[HID] refused, a view: no draw %.1f, other %.1f, layout %.1f, no rows %.1f, rows differ %.1f, open pages %.1f, spread %.1f, empty %.1f, written out %.1f\n",
            (double)s_elem.whys[1] / views, (double)s_elem.whys[2] / views, (double)s_elem.whys[3] / views, (double)s_elem.whys[4] / views, (double)s_elem.whys[5] / views,
            (double)s_elem.whys[6] / views, (double)s_elem.whys[7] / views, (double)s_elem.whys[8] / views, (double)s_elem.whys[9] / views);
    if (nv2a_hw_hidden_mode() == 2 && !s_hid_worth.on) {        /* the other line rests with the search */
        uint64_t drawn, bad, pixels;
        uint32_t unowned;
        nv2a_hw_hidden_checked(&drawn, &bad, &pixels, &unowned);
        fprintf(stderr, "[HID] checked %llu, seen in %llu, %llu pixels; marks without room %u %u %u %u\n", (unsigned long long)drawn, (unsigned long long)bad, (unsigned long long)pixels,
                s_hid_missed[0], s_hid_missed[1], s_hid_missed[2], s_hid_missed[3]);
    }
    memset(s_elem.whys, 0, sizeof s_elem.whys);
    s_elem.drawn = s_elem.beyond = s_elem.backs = s_elem.behind = s_elem.asked = s_elem.changed = s_elem.refused = s_elem.late = s_elem.views = s_elem.moving = s_elem.boxed = s_elem.lost = 0;
}
