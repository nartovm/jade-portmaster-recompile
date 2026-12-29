/* cull.h in the renderer: the executor, before anything else about a draw is
 * worked out. SANDS_CULL=0 draws everything, 2 leaves out in every other frame:
 * where that can be seen, the picture flickers. 3, with SANDS_HIDDEN=2: draws
 * them after all, and counts their pixels. 4: also those behind something, by
 * the depth map. In 5102 13 of 286 such draws had pixels at their place in the
 * frame (24 December): perhaps only what was drawn over later, not yet known. */
#include "elems.h"
static struct {
    int mode;                               /* -1 unread */
    const float *now;                       /* the depth map of the view being drawn; NULL: none */
    uint32_t frame, zeta;                   /* its frame; the depth buffer of such views */
    uint32_t view;                          /* views so far: s_hw.frame may go up by two at a time */
    int ended, unmapped;                    /* its walls are drawn; no map is made of it */
    uint32_t panes;                         /* its transparent meshes so far */
    SandsHidPane pane[SANDS_HID_PANES];
    float mesh[6];                          /* the box of the last mesh with positions of its own */
    uint64_t asked, beyond, behind, backs, kept, unknown, stale, parted, refused[6], boxes[3], why[6], views, cleared, cuts, glass, published, ran;
    uint32_t note;                          /* the check: of the last draw found behind something */
    uint32_t runs;                          /* vertices run through their program in this view */
} s_cull = { .mode = -1 };
/* The title leaves its map here (sands_hid_close) and names it in its commands. */
float nv2a_hw_cull_maps[8][SANDS_HID_CELLS];
SandsHidPanes nv2a_hw_hidden_panes[16];     /* by view: its transparent meshes that write their depth */
uint32_t nv2a_hw_cull_saved;                /* draws left out by a map so far: the title weighs them */

/* 1: beyond the edges, only backs. 5: also behind something, whole or piece by
 * piece. SANDS_CULL: 0 off, 2 in every other frame, 3 drawn and counted, 4
 * behind something as one box only. */
enum { SANDS_CULL_USUAL = 1 };
int nv2a_hw_cull_mode(void)
{
    if (s_cull.mode < 0) {
        const char *e = getenv("SANDS_CULL");
        s_cull.mode = s_ng.active != 100 ? 0 : !e || !*e ? SANDS_CULL_USUAL : *e >= '0' && *e <= '5' ? *e - '0' : 1;
        fprintf(stderr, "[SANDS] draws that cannot be seen: %s\n", s_cull.mode == 3 ? "drawn and counted" : s_cull.mode == 2 ? "left out in every other frame" : s_cull.mode ? "left out" : "drawn");
    }
    return s_cull.mode;
}
/* A view begins. param: the number of the map to test against, and 0x100 when
 * none is made of this view: then nobody asks where its transparent meshes are,
 * and 0x200 alone comes at the end of its walls. */
static void sands_cull_view(uint32_t param)
{
    const uint32_t map = param & 0xFF;
    if (param & 0x200) { s_cull.ended = 1; return; }
    s_cull.unmapped = param >> 8 & 1;
    s_cull.now = map < 8 && nv2a_hw_cull_mode() ? nv2a_hw_cull_maps[map] : NULL;
    s_cull.frame = s_hw.frame;
    s_cull.views += s_cull.now != NULL;
    s_cull.view++;
    s_cull.ended = 0;
    s_cull.panes = s_cull.runs = 0;
}
/* The end of the walls of a view that fills the screen. */
static void sands_cull_zeta(uint32_t view)
{
    SandsHidPanes *to = &nv2a_hw_hidden_panes[view & 15];
    s_cull.zeta = s_gpu.zeta_offset;
    s_cull.ended = 1;
    __atomic_store_n(&to->frame, 0, __ATOMIC_RELEASE);
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
    to->n = s_cull.panes;
    s_cull.published += to->n;
    if (to->n <= SANDS_HID_PANES) memcpy(to->pane, s_cull.pane, to->n * sizeof *to->pane);
    __atomic_store_n(&to->frame, 0x10000u | view, __ATOMIC_RELEASE);
}

/* The rows of the program that would run now. The first draws of a program
 * are also run through the interpreter: the rows have to say the same. */
enum { SANDS_CULL_TRIALS = 6, SANDS_CULL_PROGRAMS = 1024 };
typedef struct { uint64_t sum; SandsCullPlaces at; uint8_t state; } SandsCullProgram;
/* By its words: the title loads most programs into places of its own, so the
 * executor has no number for them. */
static SandsCullProgram *sands_cull_running(void)
{
    static SandsCullProgram table[SANDS_CULL_PROGRAMS], *now;
    static uint32_t gen;
    uint32_t most;
    const uint32_t (*w)[4], g = nv2a_vsh_program_generation();
    if (now && gen == g) return now;
    w = nv2a_vsh_running(&most);
    uint64_t sum = 0x9E3779B97F4A7C15ull;
    uint32_t n = 0;
    while (n < most) {
        uint64_t a, b;
        memcpy(&a, w[n], 8); memcpy(&b, w[n] + 2, 8);
        sum = (sum ^ a) * 0xBF58476D1CE4E5B9ull; sum ^= sum >> 31;
        sum = (sum ^ b) * 0x94D049BB133111EBull; sum ^= sum >> 29;
        if (w[n++][3] & 1) break;
    }
    if (!sum) sum = 1;
    uint32_t at = (uint32_t)(sum >> 40) % SANDS_CULL_PROGRAMS, tries = 0;
    while (table[at].sum && table[at].sum != sum && ++tries < 16) at = (at + 1) % SANDS_CULL_PROGRAMS;
    if (table[at].sum != sum) {
        table[at] = (SandsCullProgram){.sum = sum, .state = 255};
        if (sands_cull_program(w, n, &table[at].at) && table[at].at.row <= NV2A_VSH_CONSTANTS - 4 &&
            table[at].at.scale < NV2A_VSH_CONSTANTS && table[at].at.offset < NV2A_VSH_CONSTANTS && table[at].at.lift < NV2A_VSH_CONSTANTS) table[at].state = 1;
    }
    gen = g;
    return now = &table[at];
}
static int sands_cull_known(SandsCullProgram *p, const float *box, SandsCullRows *rows)
{
    if (p->state == 255 || (p->at.lift >= 0 && nv2a_vsh_constant((uint32_t)p->at.lift)[3] != 0)) return 0;
    sands_cull_rows(rows, (const float (*)[4])nv2a_vsh_constant(0), &p->at);
    if (p->state > SANDS_CULL_TRIALS) return 1;
    for (int k = 0; k < 8; k++) {
        float in[NV2A_VSH_INPUTS][4] = {{0}};
        Nv2aVshOutput o;
        const float v[4] = {box[k & 1 ? 3 : 0], box[k & 2 ? 4 : 1], box[k & 4 ? 5 : 2], 1};
        const float w = rows->w[0] * v[0] + rows->w[1] * v[1] + rows->w[2] * v[2] + rows->w[3];
        memcpy(in[0], v, 16);
        if (!(w > 0.05f)) continue;
        if (!nv2a_vsh_run((const float (*)[4])in, &o) || !(fabsf(o.pos[3] - w) <= 1e-3f * w)) { p->state = 255; return 0; }
        const float x = (rows->x[0] * v[0] + rows->x[1] * v[1] + rows->x[2] * v[2] + rows->x[3]) / w;
        const float y = (rows->y[0] * v[0] + rows->y[1] * v[1] + rows->y[2] * v[2] + rows->y[3]) / w;
        if (!(fabsf(o.pos[0] - x) <= 0.1f + 1e-3f * fabsf(x)) || !(fabsf(o.pos[1] - y) <= 0.1f + 1e-3f * fabsf(y))) { p->state = 255; return 0; }
    }
    p->state++;
    return 1;
}

/* The box of the vertices lo..hi as they are now. */
static int sands_cull_vertices(float *box, uint32_t lo, uint32_t hi)
{
    const VertexAttr *at = &s_gpu.attr[0];
    const uint8_t *from = (const uint8_t *)xbox_GetMemoryOffset() + at->offset + (size_t)lo * at->stride;
    if (at->type != 2 || at->size != 3 || !at->stride || !at->offset) return 0;
    for (int i = 0; i < 3; i++) { box[i] = INFINITY; box[i + 3] = -INFINITY; }
    for (uint32_t v = lo; v <= hi; v++, from += at->stride) {
        float p[3];
        memcpy(p, from, 12);
        for (int i = 0; i < 3; i++) { box[i] = fminf(box[i], p[i]); box[i + 3] = fmaxf(box[i + 3], p[i]); if (!(fabsf(p[i]) < 1e6f)) return 0; }
    }
    return 1;
}
/* Of a list just found unchanged in the GPU's store. */
static void sands_cull_box(NvDirectResident *r, uint32_t lo, uint32_t hi)
{
    static uint32_t cuts;
    r->boxed = sands_cull_vertices(r->box, lo, hi) ? 1 : 2;
    r->cut = ++cuts;
    s_cull.boxes[r->boxed]++;
}

/* Whether nothing of a box can be seen of what is drawn now: 1 beyond the
 * edges, 2 behind something, 3 its back. at: how the same mesh fared before. */
/* SANDS_CULL_TURNS=5: on and off by turns of so many seconds, noted in
 * extra-probe.txt: the same scene, as warm, with and without. */
static int sands_cull_turn(void)
{
    static int len = -1, on = 1;
    static uint32_t frame;
    static FILE *log;
    if (len < 0) { const char *e = getenv("SANDS_CULL_TURNS"); len = e ? atoi(e) : 0; if (len) log = fopen("extra-probe.txt", "w"); }
    if (len && frame != s_hw.frame) {
        struct timespec t;
        clock_gettime(CLOCK_MONOTONIC, &t);
        const int now = (int)(t.tv_sec / len & 1);
        if (now != on || !frame) { if (log) { fprintf(log, "%lld %d\n", (long long)t.tv_sec * 1000000000 + t.tv_nsec, now); fflush(log); } on = now; }
        frame = s_hw.frame;
    }
    return on;
}
/* Whether a list shows only backs that the chip leaves out. */
static int sands_cull_backs(const SandsCullRows *rows, NvDirectDraw *direct)
{
    static int on = -1;
    const VertexAttr *at = &s_gpu.attr[0];
    if (!s_hw.cull_enable || s_hw.nocull || (s_hw.cull_face != 0x404 && s_hw.cull_face != 0x405) || (s_gpu.prim != 5 && s_gpu.prim != 6) ||
        at->type != 2 || at->size != 3 || !at->stride || !at->offset) return 0;
    /* fronts are counterclockwise with 0x901; 0x405 leaves out the backs */
    const int front = (s_hw.front_face == 0x901) == (s_hw.cull_face == 0x405) ? -1 : 1;
    if (on < 0) { const char *e = getenv("SANDS_CULL_BACKS"); on = !(e && *e == '0'); }
    SandsTrack *track = &g_sands_track;
    SandsCullBack *back = &direct->back;
    const int save = on && track->view[0] && direct->prim == s_gpu.prim && direct->count == s_gpu.idx_count;
    const uint32_t stamp = save ? SANDS_TRACK_LOAD(&track->clock) : 0;
    if (save && back->front == front && back->offset == at->offset && back->stride == at->stride &&
        !memcmp(&back->rows, rows, sizeof *rows)) {
        if (stamp == back->stamp) return 1;
        const uint32_t range[1][2] = {{at->offset + direct->lo * at->stride, (direct->hi - direct->lo) * at->stride + 12}};
        if (sands_track_clean(track, range, 1, &back->stamp)) return 1;
        back->front = 0;
    }
    if (!sands_cull_turned(rows, (const uint8_t *)xbox_GetMemoryOffset() + at->offset, at->stride,
                           s_gpu.idx, s_gpu.idx_count, s_gpu.prim == 6, front, &direct->front)) return 0;
    /* Only the executor closes pages. If they are closed after the walk
     * and none opened during it, the positions were protected throughout.
     * A resident hit alone can be from the same pushbuffer segment. */
    if (save && !(stamp & 1)) {
        const uint64_t lo = at->offset + (uint64_t)direct->lo * at->stride;
        const uint64_t end = at->offset + (uint64_t)direct->hi * at->stride + 12;
        if (lo < track->base || end > (uint64_t)track->base + SANDS_TRACK_BYTES) return 1;
        for (uint32_t p = (lo - track->base) >> SANDS_TRACK_SHIFT; p <= (end - 1 - track->base) >> SANDS_TRACK_SHIFT; p++)
            if (!SANDS_TRACK_LOAD(&track->closed[p])) return 1;
        if (SANDS_TRACK_LOAD(&track->clock) == stamp)
            *back = (SandsCullBack){at->offset, at->stride, stamp, front, *rows};
    }
    return 1;
}
static const SandsCullParts *sands_cull_parts(const NvDirectResident *r, uint32_t budget);
/* Whether a mesh whose one box shows somewhere is hidden piece by piece. */
static int sands_cull_pieces(const SandsCullRows *rows, NvDirectDraw *direct, const SandsCullEdges *edges)
{
    const SandsCullParts *parts;
    if ((s_cull.mode != 3 && s_cull.mode != 5) || !direct || !(parts = sands_cull_parts(&direct->resident, 6)) || parts->n < 2 ||
        !sands_cull_scattered(rows, parts, edges, s_cull.now, &direct->part)) return 0;
    s_cull.parted++;
    return 1;
}
/* The check: what a draw was that should be behind something. */
static void sands_cull_describe(const SandsCullRows *rows, const float *box, const NvDirectDraw *direct, int parted)
{
    int16_t c[4];
    float near, far, least = INFINITY, most = 0;
    s_cull.note = (s_cull.note + 1) % SANDS_CULL_NOTES;
    sands_cull_cells(rows, box, c, &near, &far);
    for (int y = c[1]; y <= c[3]; y++) for (int x = c[0]; x <= c[2]; x++) { least = fminf(least, s_cull.now[y * 80 + x]); most = fmaxf(most, s_cull.now[y * 80 + x]); }
    snprintf(s_cull_note[s_cull.note], sizeof *s_cull_note, "%s, prim %u count %u, blend %d write %d func %x, box %.2f %.2f %.2f .. %.2f %.2f %.2f, cells %d %d .. %d %d, %.2f .. %.2f away, map %.2f .. %.2f, view %u, vertex 0 at %08X",
             !direct ? "a mesh" : parted ? "by parts" : "one box", s_gpu.prim, s_gpu.idx_count, s_gpu.blend_enable, s_gpu.depth_mask, s_gpu.depth_func,
             box[0], box[1], box[2], box[3], box[4], box[5], c[0], c[1], c[2], c[3], near, far, least, most, s_cull.view, s_gpu.attr[0].offset);
}
static int sands_cull_gone(const float *box, SandsCullPast *at, NvDirectDraw *direct)
{
    SandsCullRows rows;
    s_cull_counting = 0;
    if (!nv2a_hw_cull_mode() || !sands_cull_turn()) return 0;
    const int refuse = s_ng.vis_queue_enabled ? 1 : s_ng_visibility.enabled ? 2 : s_hw.widen != 1.0f ? 3 : !s_gpu.clip_w ? 4 : 0;
    if (refuse) { s_cull.refused[refuse]++; return 0; }
    s_cull.asked++;
    if (!sands_cull_known(sands_cull_running(), box, &rows)) { s_cull.unknown++; return 0; }
    const uint64_t parted = s_cull.parted;
    const SandsCullEdges edges = {(float)s_gpu.clip_x - 1, (float)s_gpu.clip_y - 1, (float)(s_gpu.clip_x + s_gpu.clip_w) + 1, (float)(s_gpu.clip_y + s_gpu.clip_h) + 1};
    if (sands_cull_beyond(&rows, box, &edges)) return 1;
    if (direct && sands_cull_backs(&rows, direct)) return 3;
    const int due = sands_cull_due(at, s_cull.view, (uint32_t)((uintptr_t)at >> 6));
    if (due && s_cull.mode >= 3 && s_cull.now && s_cull.frame == s_hw.frame && s_gpu.zeta_offset == s_cull.zeta && s_gpu.clip_w == 640 && s_gpu.clip_h == 480 &&
        !s_gpu.clip_x && !s_gpu.clip_y && s_gpu.depth_test && s_gpu.depth_func >= 0x201 && s_gpu.depth_func <= 0x203 &&
        (sands_cull_behind(&rows, box, s_cull.now) || sands_cull_pieces(&rows, direct, &edges))) {
        if (sands_cull_again(at, s_cull.view) >= SANDS_HID_SURE) {
            if (s_cull.mode == 3) sands_cull_describe(&rows, box, direct, s_cull.parted != parted);
            return 2;
        }
    } else if (due) at->seen = s_cull.view;
    s_cull.kept++;
    s_cull.why[!s_cull.now ? 0 : s_cull.frame != s_hw.frame ? 1 : s_gpu.zeta_offset != s_cull.zeta ? 2 : s_gpu.clip_w != 640 || s_gpu.clip_h != 480 || s_gpu.clip_x || s_gpu.clip_y ? 3 :
               !s_gpu.depth_test || s_gpu.depth_func < 0x201 || s_gpu.depth_func > 0x203 ? 4 : 5]++;
    return 0;
}
static int sands_cull_done(int gone)
{
    if (gone == 1) s_cull.beyond++; else if (gone == 3) s_cull.backs++; else s_cull.behind++;
    if (s_cull.mode == 2 && s_cull.view & 1) return 0;
    if (s_cull.mode == 3) { s_cull_counting = gone == 2 ? (uint16_t)(SANDS_CULL_NOTED + s_cull.note) : (uint16_t)(SANDS_CULL_COUNTED + gone); return 0; }
    if (gone == 2) __atomic_store_n(&nv2a_hw_cull_saved, nv2a_hw_cull_saved + 1, __ATOMIC_RELAXED);
    return 1;
}

/* 1: the draw is over. A list in the GPU's store: its box is of these
 * vertices only while they are the ones that were stored. */
static int sands_cull_draw(NvDirectDraw *direct, const uint8_t *inputs, uint32_t ninputs, uint32_t form)
{
    ResotGeometryKey key;
    SandsDrawDigest check = {0};
    const int gone = sands_cull_gone(direct->resident.box, &direct->past, direct);
    if (!gone) return 0;
    EnterCriticalSection(&s_hw.lock);
    const int same = ng_resident_key(inputs, ninputs, form, direct->lo, direct->hi, &key) && ng_resident_valid(&check, &direct->resident, &key);
    LeaveCriticalSection(&s_hw.lock);
    if (!same) { s_cull.stale++; return 0; }
    return sands_cull_done(gone);
}
/* A mesh that came with its own positions (mesh.h). */
static int sands_cull_mesh(const SandsMeshDraw *m)
{
    float box[6];
    if (!nv2a_hw_cull_mode()) return 0;
    sands_cull_points(box, m->position, m->mesh->count);       /* from the first one used */
    memcpy(s_cull.mesh, box, sizeof box);
    const int gone = sands_cull_gone(box, (SandsCullPast *)&m->mesh->past, NULL);
    return gone && sands_cull_done(gone);
}
/* The smaller boxes of a list in the GPU's store, worked out once. budget: how
 * many may be worked out in one view for whoever can do without; 0: for whom
 * there is no other way. */
static const SandsCullParts *sands_cull_parts(const NvDirectResident *r, uint32_t budget)
{
    enum { KNOWN = 1024 };
    static struct { uint32_t cut; SandsCullParts parts; } known[KNOWN];
    static uint32_t view, done;
    const VertexAttr *at = &s_gpu.attr[0];
    if (!r->cut || s_gpu.idx_count < 12 || (s_gpu.prim != 5 && s_gpu.prim != 6) || at->type != 2 || at->size != 3 || !at->stride || !at->offset) return NULL;
    const uint32_t k = r->cut % KNOWN;
    if (known[k].cut != r->cut) {
        if (view != s_cull.view) { view = s_cull.view; done = 0; }
        if (budget && done >= budget) return NULL;
        done++;
        sands_cull_cut(&known[k].parts, r->box, (const uint8_t *)xbox_GetMemoryOffset() + at->offset, at->stride, s_gpu.idx, s_gpu.idx_count, s_gpu.prim == 6);
        known[k].cut = r->cut;
        s_cull.cuts++;
    }
    return &known[k].parts;
}
static void sands_cull_pane_at(const SandsCullRows *rows, const float *box)
{
    int16_t cells[4];
    float near, far;
    sands_cull_cells(rows, box, cells, &near, &far);
    if (cells[0] > cells[2] || cells[1] > cells[3] || !(far > 0)) return;       /* beyond the edges */
    if (s_cull.panes < SANDS_HID_PANES) s_cull.pane[s_cull.panes] = (SandsHidPane){cells[0], cells[1], cells[2], cells[3], near, far};
    if (s_cull.panes <= SANDS_HID_PANES) s_cull.panes++;
}
/* A draw without a box or without rows: its vertices are run through the
 * program itself, up to 400 a view, and every few triangles give a box
 * of their own. Without this one shaft of light whose object is as large as
 * the hall made the whole object transparent: when the puzzle of the rods was
 * solved nothing was hidden any more, 870 draws instead of some 600 (25
 * December 2026). */
enum { SANDS_CULL_RUNS = 400, SANDS_CULL_GROUP = 12 };
/* Most such programs place a vertex with a matrix all the same, only not as
 * sands_cull_program expects it. The patches of a pool are 46 draws in a row
 * under one of them (map 3301): six points tell the matrix, once for all. */
static int sands_cull_fitted(SandsCullRows *rows, const float *at)
{
    static struct { uint32_t program, constants; int known; SandsCullRows rows; } last = {.known = -1};
    const uint32_t program = nv2a_vsh_program_generation(), constants = nv2a_vsh_constant_generation();
    if (last.known < 0 || last.program != program || last.constants != constants) {
        float to[6][3], pos[6][4], in[NV2A_VSH_INPUTS][4] = {{0}};
        last.program = program; last.constants = constants;
        last.known = nv2a_vsh_place_inputs() == 1;              /* of nothing but its position */
        if (last.known) {
            sands_cull_probe(to, at, 8);
            for (int k = 0; k < 6 && last.known; k++) {
                memcpy(in[0], to[k], 12); in[0][3] = 1;
                last.known = nv2a_vsh_place((const float (*)[4])in, pos[k]);
            }
            s_cull.runs += 6;
        }
        if (last.known) last.known = sands_cull_fit(&last.rows, at, 8, (const float (*)[4])pos);
    }
    *rows = last.rows;
    return last.known;
}
static int sands_cull_pane_run(void)
{
    static uint16_t where[65536];                           /* by index less the least one: 1 + its place in `at` */
    static float at[SANDS_CULL_RUNS][3];
    const uint32_t n = s_gpu.idx_count;
    uint32_t inputs[NV2A_VSH_INPUTS], ninputs = 0, lo = UINT32_MAX, hi = 0, v[3], ran = 0, t = 0;
    const uint32_t *words; const uint8_t *used;
    /* An object that took more than a view's share is transparent as a whole for a while. */
    static uint32_t rest[SANDS_HID_OBJECTS + 1];
    uint32_t *const until = &rest[s_hidden.owner <= SANDS_HID_OBJECTS ? s_hidden.owner : 0];
    if ((int32_t)(*until - s_cull.view) > 0) return 0;
    /* What follows bones and is no larger than a man or a horse: the whole of
     * it is known as well. The Prince alone took 350 vertices a view. */
    if (s_hidden.owner && s_hidden.owner <= SANDS_HID_OBJECTS && nv2a_vsh_place_inputs() != 1) {
        const float size = nv2a_hw_hidden_want[s_hidden.owner].size;     /* half the sum of its box's sides; 0: not asked yet */
        if (size > 0 && size < 12) return 0;
    }
    if (n < 3 || n > 6 * SANDS_CULL_RUNS || !sands_cull_triangle(s_gpu.prim, n, 0, v)) return 0;
    if (!nv2a_vsh_pack_gpu(&words, &used, &ninputs) || !ninputs || ninputs > NV2A_VSH_INPUTS) return 0;
    for (uint32_t i = 0; i < ninputs; i++) inputs[i] = used[i];
    for (uint32_t i = 0; i < n; i++) { const uint32_t k = s_gpu.idx[i]; if (k < lo) lo = k; if (k > hi) hi = k; }
    if (hi - lo >= 65536) return 0;
    memset(where, 0, (hi - lo + 1) * sizeof *where);
    SandsCullRows rows;
    float first[4] = {0};
    fetch_attr(&s_gpu.attr[0], s_gpu.idx[0], first);
    const int fitted = !s_sands_mesh && !s_gpu.inline_active && s_gpu.attr[0].type == 2 && s_gpu.attr[0].size == 3 && s_gpu.attr[0].stride && s_gpu.attr[0].offset && sands_cull_fitted(&rows, first);
    for (int more = 1; more;) {
        SandsCullSpan s = SANDS_CULL_NOTHING;
        int16_t cells[4];
        for (uint32_t g = 0; g < SANDS_CULL_GROUP && (more = sands_cull_triangle(s_gpu.prim, n, t, v)); g++, t++) {
            const float *corner[3];
            for (int k = 0; k < 3; k++) {
                const uint32_t index = s_gpu.idx[v[k]];
                uint16_t *known = &where[index - lo];
                if (!*known) {
                    float in[NV2A_VSH_INPUTS][4], o[4];
                    if (ran >= SANDS_CULL_RUNS) return 0;
                    if (fitted) {
                        fetch_attr(&s_gpu.attr[0], index, in[0]);
                        const float *p = in[0], w = rows.w[0] * p[0] + rows.w[1] * p[1] + rows.w[2] * p[2] + rows.w[3];
                        if (!(fabsf(w) > 1e-6f && fabsf(w) < 1e6f)) return 0;
                        at[ran][0] = (rows.x[0] * p[0] + rows.x[1] * p[1] + rows.x[2] * p[2] + rows.x[3]) / w;
                        at[ran][1] = (rows.y[0] * p[0] + rows.y[1] * p[1] + rows.y[2] * p[2] + rows.y[3]) / w;
                        at[ran][2] = w;
                        *known = (uint16_t)++ran;
                        corner[k] = at[ran - 1];
                        continue;
                    }
                    if (s_cull.runs >= SANDS_CULL_RUNS) { *until = s_cull.view + 100; return 0; }
                    s_cull.runs++;
                    memset(in, 0, sizeof in);
                    for (uint32_t a = 0; a < ninputs; a++) fetch_attr(&s_gpu.attr[inputs[a]], index, in[inputs[a]]);
                    if (!nv2a_vsh_place((const float (*)[4])in, o)) return 0;
                    const float w = fabsf(o[3]);
                    if (!(w > 1e-6f && w < 1e6f) || !(fabsf(o[0]) * w < 1e9f) || !(fabsf(o[1]) * w < 1e9f)) return 0;
                    at[ran][0] = o[0]; at[ran][1] = o[1]; at[ran][2] = o[3];
                    *known = (uint16_t)++ran;
                }
                corner[k] = at[*known - 1];
            }
            sands_cull_corners(&s, corner);
        }
        sands_cull_span(s.lx, s.ly, s.hx, s.hy, cells);
        if (cells[0] > cells[2] || cells[1] > cells[3]) continue;       /* behind the eye or beyond the edges */
        s_cull.ran++;
        if (s_cull.panes < SANDS_HID_PANES) s_cull.pane[s_cull.panes] = (SandsHidPane){cells[0], cells[1], cells[2], cells[3], s.near, s.far};
        if (s_cull.panes <= SANDS_HID_PANES) s_cull.panes++;
    }
    return 1;
}
/* The draw just queued is transparent and writes its depth: its place on the
 * screen. 0: it has none that is known. */
static int sands_cull_pane(void)
{
    const NvDirectDraw *direct = g_nv2a_direct_draw;
    const float *box = s_sands_mesh ? s_cull.mesh : direct && direct->resident.boxed == 1 ? direct->resident.box : NULL;
    float now[6];
    SandsCullRows rows;
    if (!nv2a_hw_cull_mode()) return 0;
    if (s_cull.ended || s_cull.unmapped) return 1;          /* after the depth map was taken */
    if (!box && direct && !direct->resident.boxed && sands_cull_vertices(now, direct->lo, direct->hi)) box = now;   /* not stored: they move */
    if (!box || !sands_cull_known(sands_cull_running(), box, &rows)) { s_cull.glass++; return sands_cull_pane_run(); }
    const SandsCullParts *parts = !s_sands_mesh && box == direct->resident.box ? sands_cull_parts(&direct->resident, 0) : NULL;
    s_cull.glass++;
    if (!parts) sands_cull_pane_at(&rows, box);
    else for (uint32_t i = 0; i < parts->n; i++) sands_cull_pane_at(&rows, parts->box[i]);
    return 1;
}
/* Where the draw just queued is on the screen, for the check of hidden.inc. */
static int sands_cull_place(int16_t cells[4], float *near)
{
    const NvDirectDraw *direct = g_nv2a_direct_draw;
    const float *box = s_sands_mesh ? s_cull.mesh : direct && direct->resident.boxed == 1 ? direct->resident.box : NULL;
    SandsCullRows rows;
    float far;
    if (!box || !sands_cull_known(sands_cull_running(), box, &rows)) return 0;
    sands_cull_cells(&rows, box, cells, near, &far);
    return 1;
}
/* The title's question about a piece (elems.h): its draws lie between two
 * marks. Every one of them has to be a list whose vertices rest in closed
 * pages, drawn by a program that puts them where the title says. */
SandsElem nv2a_hw_elems[SANDS_ELEMS];
SandsCullParts nv2a_hw_elem_parts[SANDS_ELEMS];
char nv2a_hw_elem_why[SANDS_ELEMS][320];
static SandsElem *s_elem_now;
static uint32_t s_elem_learned, s_elem_empty, s_elem_why, s_elem_result[SANDS_ELEM_WHYS];
static void sands_elem_mark(uint32_t place)
{
    SandsElem *e = s_elem_now;
    if (e) {
        e->why = (uint8_t)(s_elem_why ? s_elem_why : !s_elem_learned ? s_elem_empty ? SANDS_ELEM_EMPTY : SANDS_ELEM_NO_DRAW : s_elem_queued > s_elem_learned ? SANDS_ELEM_OTHER_DRAW : 0);
        s_elem_result[e->why]++;
        sands_elem_place(e->box, e->mid, e->half);      /* of what lies in the chip's memory; the title adds the rest */
        __atomic_store_n(&e->state, e->why ? SANDS_ELEM_REFUSED : SANDS_ELEM_KNOWN, __ATOMIC_RELEASE);
    }
    e = place < SANDS_ELEMS ? &nv2a_hw_elems[place] : NULL;
    s_elem_now = e && __atomic_load_n(&e->state, __ATOMIC_ACQUIRE) == SANDS_ELEM_ASKED ? e : NULL;
    s_elem_learned = s_elem_empty = s_elem_queued = s_elem_why = 0;
    if (s_elem_now) { e->ranges = 0; e->tested = 1; e->mesh = 0; e->faced = 0; e->cut = 0; e->stamp = SANDS_TRACK_LOAD(&g_sands_track.clock); }
}
static uint32_t s_elem_list[2];
/* The rows of the program that runs, and that they are the title's. */
static int sands_elem_rows_same(SandsElem *e, const float *box, SandsCullRows *rows)
{
    if (!sands_cull_known(sands_cull_running(), box, rows)) { s_elem_why = SANDS_ELEM_NO_ROWS; return 0; }
    const int agree = sands_elem_agree(&e->mine, rows, box);
    if (agree != 1) { s_elem_why = agree ? SANDS_ELEM_OPEN : SANDS_ELEM_ROWS; return 0; }        /* too near to tell: again later */
    if (s_gpu.zeta_offset != s_cull.zeta || !s_gpu.depth_test || s_gpu.depth_func < 0x201 || s_gpu.depth_func > 0x203) e->tested = 0;
    return 1;
}
static int sands_elem_oneside(void) { return s_hw.cull_enable && !s_hw.nocull && (s_hw.cull_face == 0x404 || s_hw.cull_face == 0x405); }
static void sands_elem_learn(const NvDirectDraw *direct)
{
    SandsElem *e = s_elem_now;
    const VertexAttr *at = &s_gpu.attr[0];
    SandsCullRows rows;
    float box[6];
    uint32_t from, bytes, i;
    s_elem_learned++;
    if (s_elem_why) return;
    if (s_sands_mesh) {                     /* the title knows where these corners are kept */
        sands_cull_points(box, s_sands_mesh->position, s_sands_mesh->mesh->count);
        if (sands_elem_rows_same(e, box, &rows)) e->mesh = 1;
        return;
    }
    if (!direct) { s_elem_why = s_gpu.inline_active ? SANDS_ELEM_LOOSE : SANDS_ELEM_OTHER_DRAW; return; }
    if (at->type != 2 || at->size != 3 || !at->stride || !at->offset || s_hw.widen != 1.0f) { s_elem_why = SANDS_ELEM_LAYOUT; return; }
    from = at->offset + (uint32_t)direct->lo * at->stride; bytes = (uint32_t)(direct->hi - direct->lo) * at->stride + 12;
    for (i = from >> SANDS_TRACK_SHIFT; i <= (from + bytes - 1) >> SANDS_TRACK_SHIFT; i++) {      /* closed, and not written to since the mark */
        const uint32_t page = i - (g_sands_track.base >> SANDS_TRACK_SHIFT);
        if (!g_sands_track.view[0] || page >= SANDS_TRACK_PAGES || e->stamp & 1 || !SANDS_TRACK_LOAD(&g_sands_track.closed[page]) ||
            (int32_t)(SANDS_TRACK_LOAD(&g_sands_track.wrote[page]) - e->stamp) > 0) { s_elem_why = SANDS_ELEM_OPEN; return; }
    }
    if (!sands_cull_vertices(box, direct->lo, direct->hi)) { s_elem_why = SANDS_ELEM_LAYOUT; return; }
    if (!sands_elem_rows_same(e, box, &rows)) return;
    /* one more pass over the same triangles, or others: then which way they look is not known */
    if (e->ranges && (!sands_elem_oneside() || s_elem_list[0] != s_gpu.idx_count || s_elem_list[1] != (s_gpu.idx[0] | (uint32_t)s_gpu.idx[s_gpu.idx_count - 1] << 16))) e->faced = 0;
    if (e->ranges && (s_elem_list[0] != s_gpu.idx_count || s_elem_list[1] != (s_gpu.idx[0] | (uint32_t)s_gpu.idx[s_gpu.idx_count - 1] << 16))) e->cut = 0;
    for (i = 0; i < e->ranges && (e->range[i][0] != from || e->range[i][1] != bytes); i++) ;
    if (i < e->ranges) return;
    if (i == SANDS_ELEM_RANGES) {            /* one stretch over both */
        const uint32_t end = from + bytes, old = e->range[--i][0] + e->range[i][1];
        const uint32_t lo = from < e->range[i][0] ? from : e->range[i][0], hi = end > old ? end : old;
        if (hi - lo > 1u << 18) { s_elem_why = SANDS_ELEM_SPREAD; return; }
        from = lo; bytes = hi - lo;
        for (int k = 0; k < 3; k++) { box[k] = fminf(box[k], e->box[k]); box[k + 3] = fmaxf(box[k + 3], e->box[k + 3]); }
        e->faced = 0;
    }
    for (int k = 0; k < 3; k++) {
        e->box[k] = i ? fminf(e->box[k], box[k]) : box[k]; e->box[k + 3] = i ? fmaxf(e->box[k + 3], box[k + 3]) : box[k + 3];
    }
    e->range[i][0] = from; e->range[i][1] = bytes; e->ranges = i + 1;
    if (i) e->cut = 0;
    else if ((s_gpu.prim == 5 || s_gpu.prim == 6) && s_gpu.idx_count >= 12) {
        SandsCullParts *parts = &nv2a_hw_elem_parts[e - nv2a_hw_elems];
        sands_cull_cut(parts, box, (const uint8_t *)xbox_GetMemoryOffset() + at->offset, at->stride, s_gpu.idx, s_gpu.idx_count, s_gpu.prim == 6);
        e->cut = parts->n > 1;
    }
    if (i) e->faced = 0;
    else if (sands_elem_oneside() && (s_gpu.prim == 5 || s_gpu.prim == 6))
        sands_elem_face(e, &rows, (const uint8_t *)xbox_GetMemoryOffset() + at->offset, at->stride, s_gpu.idx, s_gpu.idx_count, s_gpu.prim == 6,
                        (s_hw.front_face == 0x901) == (s_hw.cull_face == 0x405) ? -1 : 1);
    s_elem_list[0] = s_gpu.idx_count; s_elem_list[1] = s_gpu.idx_count ? s_gpu.idx[0] | (uint32_t)s_gpu.idx[s_gpu.idx_count - 1] << 16 : 0;
}
static void sands_cull_stats(void)
{
    fprintf(stderr, "[SANDS] pieces asked about: %u known; no draw %u, other draws %u, layout %u, no rows %u, rows differ %u, open pages %u, spread %u, neither colour nor depth %u, written out %u\n",
            s_elem_result[0], s_elem_result[1], s_elem_result[2], s_elem_result[3], s_elem_result[4], s_elem_result[5], s_elem_result[6], s_elem_result[7], s_elem_result[8], s_elem_result[9]);
    const double n = s_hw.frame ? (double)s_hw.frame : 1;
    fprintf(stderr, "[SANDS] objects looked at while drawn: %u where their box is, %u elsewhere; lamps out of reach %u, on what is seen %u\n", s_hidden_all[0], s_hidden_all[1], s_hidden_unlit[0], s_hidden_unlit[1]);
    fprintf(stderr, "[SANDS] draws that cannot be seen, a frame: %.1f asked, %.1f beyond the edges, %.1f from behind, %.1f behind something, %.1f kept, %.1f by a program without rows, %.1f with other vertices\n",
            (double)s_cull.asked / n, (double)s_cull.beyond / n, (double)s_cull.backs / n, (double)s_cull.behind / n, (double)s_cull.kept / n, (double)s_cull.unknown / n, (double)s_cull.stale / n);
    fprintf(stderr, "[SANDS] of those kept, a frame: no map %.1f, an older map %.1f, another depth %.1f, not the whole screen %.1f, no depth test %.1f, seen %.1f; maps %.2f, dropped by a clear %.2f\n", (double)s_cull.why[0] / n, (double)s_cull.why[1] / n,
            (double)s_cull.why[2] / n, (double)s_cull.why[3] / n, (double)s_cull.why[4] / n, (double)s_cull.why[5] / n, (double)s_cull.views / n, (double)s_cull.cleared / n);
    fprintf(stderr, "[SANDS] transparent ones with depth, a frame: %.1f, as %.1f boxes, %.1f of them by running the program; %llu cut; %.1f draws hidden piece by piece\n", (double)s_cull.glass / n, (double)s_cull.published / n, (double)s_cull.ran / n, (unsigned long long)s_cull.cuts, (double)s_cull.parted / n);
    for (int k = 1; k < 5 && s_cull.mode == 3; k++)
        fprintf(stderr, "[SANDS] counted, %s: %llu queries, %llu with pixels, %llu pixels, at most %llu\n", k == 1 ? "beyond the edges" : k == 2 ? "behind something" : k == 3 ? "from behind" : "behind something that may be drawn later",
                (unsigned long long)s_cull_counted[k].draws, (unsigned long long)s_cull_counted[k].bad, (unsigned long long)s_cull_counted[k].pixels, (unsigned long long)s_cull_counted[k].most);
    fprintf(stderr, "[SANDS] boxes: %llu, none %llu; not asked: counting %llu/%llu, wide %llu, no surface %llu\n", (unsigned long long)s_cull.boxes[1], (unsigned long long)s_cull.boxes[2],
            (unsigned long long)s_cull.refused[1], (unsigned long long)s_cull.refused[2], (unsigned long long)s_cull.refused[3], (unsigned long long)s_cull.refused[4]);
}
