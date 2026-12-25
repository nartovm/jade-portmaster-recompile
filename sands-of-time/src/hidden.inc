/* The depth map for hidden.h: 640x480 depth to 80x60 distances, read by the
 * title. Included by the native renderer before ng_encode_batch; ng_submit_encoded
 * comes earlier and sees the declarations in hidden.py.
 *
 * The title marks the end of a scene in its command stream (0x110 with its own
 * number, hidden_title.inc). The executor notes the depth image of the draws
 * so far; the encoder records the reduction right after the pass that holds
 * the last of them. Later draws in that pass only add things that are nearer.
 *
 * Threads: marks and batches belong to the executor and then the encoder, as
 * the queue does. A slot goes free -> recorded -> submitted -> free on the thread
 * that records and submits; the title only takes finished maps.
 *
 * SANDS_HIDDEN=2 draws what the title would leave out after everything else and
 * counts its pixels that pass the depth test: the check that nothing is lost.
 * (Drawn in their places they would count pixels that a wall covers later.) */
#include "hidden.h"
enum { SANDS_HID_SLOTS = 8, SANDS_HID_MAPS = 4, SANDS_HID_CHECKS = 256 };
enum { SANDS_HID_FREE, SANDS_HID_RECORDED, SANDS_HID_SENT };

typedef struct {
    SDL_GPUTransferBuffer *buffer;
    SDL_GPUFence *fence;
    SDL_AtomicInt state;
    uint32_t frame;                     /* 0: no depth map in it */
    uint64_t number;
    void *query[SANDS_HID_CHECKS];
    uint16_t whose[SANDS_HID_CHECKS];   /* the object of each query */
    uint8_t ends[SANDS_HID_CHECKS];     /* asked in the batch that ends the walls: only there is what should be hidden drawn last */
    uint32_t queries;
} SandsHidSlot;

static struct {
    int mode;                           /* -1 unread, 0 off, 1 on, 2 check */
    int ready, broken;
    uint16_t checking;                  /* executor: the draws belong to this hidden object */
    uint16_t owner;                     /* executor: the draws belong to this object */
    uint32_t unowned;
    uint32_t frame, draw;               /* executor: the last mark, the draws before it */
    SDL_GPUTexture *depth;
    SDL_GPUTexture *cells;
    SDL_GPUGraphicsPipeline *pipeline;
    SandsHidSlot slot[SANDS_HID_SLOTS];
    SandsHidSlot *check;                /* encoder: the batch's queries go here */
    uint16_t open;                      /* encoder: a query is running for this object */
    uint64_t number, recorded, full;
    uint64_t lost, lost_frames, checked;
    float map[SANDS_HID_MAPS][SANDS_HID_CELLS];
    uint32_t map_frame[SANDS_HID_MAPS], published;
} s_hidden = { .mode = -1 };

/* The check of cull.inc: its draws' pixels, by the reason they were found to have none. */
/* 40000 on: pieces of an object that the title would leave out (elems.inc); those behind something from 45000 on. */
enum { SANDS_ELEM_BEHIND = 45000 };
enum { SANDS_CULL_COUNTED = 60000, SANDS_CULL_NOTED = 61000, SANDS_CULL_NOTES = 4096 };        /* in place of an object's number; from 61000 on: draws behind something, each with its own note */
static uint16_t s_cull_counting;            /* the draw at hand should show nothing */
static struct { uint64_t draws, bad, pixels, most; } s_cull_counted[5];
static char s_cull_note[SANDS_CULL_NOTES][240];
static int s_hid_ends;

static int sands_hid_on(void)
{
    if (s_hidden.mode < 0) {
        const char *e = getenv("SANDS_HIDDEN");
        s_hidden.mode = s_ng.active != 100 ? 0 : !e || !*e ? 1 : *e == '0' ? 0 : *e == '2' ? 2 : 1;
        fprintf(stderr, "[SANDS] objects behind walls: %s\n",
                s_hidden.mode == 2 ? "drawn and counted" : s_hidden.mode ? "left out" : "drawn");
    }
    return s_hidden.mode;
}

/* Executor. The objects with transparent surfaces that write their depth, for
 * sands_hid_glass: known before the depth map that shows them is. */
uint8_t nv2a_hw_hidden_glass[SANDS_HID_OBJECTS + 1];       /* 1 glass, 2 writes depth, 4 drawn without, 8 strays from its box, 16 is in it */
SandsHidWant nv2a_hw_hidden_want[SANDS_HID_OBJECTS + 1];
static uint32_t s_hidden_unlit[2];       /* the check: lamps that do not reach what is seen of an object: drawn unseen, drawn seen */
static uint32_t s_hidden_looked, s_hidden_draws, s_hidden_strays, s_hidden_all[2];
/* The check: why the title left an object out, for the line that says it can be seen. */
char nv2a_hw_hidden_why[SANDS_HID_OBJECTS + 1][240];
int16_t nv2a_hw_hidden_rect[SANDS_HID_OBJECTS + 1][4];       /* and the cells of its box, one of rim on each side */
static void sands_cull_view(uint32_t map), sands_cull_zeta(uint32_t view), sands_elem_mark(uint32_t place); /* cull.inc */
static uint32_t s_elem_queued;
#include "elems.h"
extern char nv2a_hw_elem_why[SANDS_ELEMS][320];
static int sands_cull_pane(void), sands_cull_place(int16_t cells[4], float *near);
void nv2a_hw_hidden_mark(uint32_t param)
{
    const uint32_t kind = param >> 16 & 15;
    if (!ng_active() || !sands_hid_on()) return;
    if (kind == 4) { sands_cull_view(param & 0xFFFF); return; }
    if (kind == 6) { sands_elem_mark(param & 0xFFFF); return; }
    if (s_hidden_looked) {                                  /* the draws of the object that was asked about are over */
        if (s_hidden_draws) {
            __atomic_fetch_or(&nv2a_hw_hidden_glass[s_hidden_looked], s_hidden_strays ? 8 : 16, __ATOMIC_RELAXED);
            s_hidden_all[s_hidden_strays != 0]++;
        }
        __atomic_store_n(&nv2a_hw_hidden_want[s_hidden_looked].asked, 0, __ATOMIC_RELEASE);
        s_hidden_looked = 0;
    }
    if (kind == 5 && (param & 0xFFFF) && (param & 0xFFFF) <= SANDS_HID_OBJECTS) { s_hidden_looked = param & 0xFFFF; s_hidden_draws = s_hidden_strays = 0; }
    s_hidden.checking = kind == 1 ? param & 0xFFFF : 0;
    s_hidden.owner = kind == 1 || kind == 3 || kind == 5 ? param & 0xFFFF : 0;
    if (kind) return;
    s_hidden.frame = 0;
    for (uint32_t i = s_ng.queued_count; i-- > 0;) {
        const NgDraw *d = &s_ng.queued[i];
        int whole = 0;
        if (!d->depth || d->sands_host) continue;
        for (int k = 0; k < HW_MAX_DEPTHS; k++)
            whole |= s_ng.depths[k].image == d->depth && s_ng.depths[k].w == 640 && s_ng.depths[k].h == 480;
        if (whole && d->vp.x > -1 && d->vp.x <= 0 && d->vp.y > -1 && d->vp.y <= 0 && d->vp.w == 640 && d->vp.h == 480) {
            s_hidden.frame = 0x10000 | (param & 0xFFFF);
            s_hidden.draw = i;
            s_hidden.depth = d->depth;
            sands_cull_zeta(param & 0xFFFF);
        }
        return;
    }
}
static void sands_hid_queued(void)
{
    NgDraw *d = &s_ng.queued[s_ng.queued_count - 1];
    s_elem_queued++;
    if (s_hidden.checking && !(d->key.depth & 1)) s_hidden.checking = 0;   /* its last mark found no room */
    d->sands_hid = s_hidden.checking;
    if (d->sands_hid >= SANDS_ELEM_BEHIND && d->sands_hid < 50000) s_cull_counted[0].draws = 1;
    if (s_hidden.checking && s_hidden.checking <= SANDS_HID_OBJECTS) {     /* the check: does it stay in the box the title gives it */
        static uint8_t told[SANDS_HID_OBJECTS + 1];
        static uint32_t in, out, unknown;
        const int16_t *r = nv2a_hw_hidden_rect[s_hidden.checking];
        int16_t c[4];
        float near;
        if (!sands_cull_place(c, &near)) unknown++;
        else if (c[0] > c[2] || c[1] > c[3] || (c[0] >= r[0] && c[1] >= r[1] && c[2] <= r[2] && c[3] <= r[3])) in++;
        else if (out++, told[s_hidden.checking] < 2 && ++told[s_hidden.checking])
            fprintf(stderr, "[HID] object %u is drawn at %d %d %d %d near %.2f, its box is at %d %d %d %d; draws so far: %u inside, %u outside, %u without a place; %s\n",
                    s_hidden.checking, c[0], c[1], c[2], c[3], near, r[0], r[1], r[2], r[3], in, out, unknown, nv2a_hw_hidden_why[s_hidden.checking]);
    }
    if (s_cull_counting) { d->sands_hid = s_cull_counting; s_cull_counting = 0; s_cull_counted[0].draws = 1; }
    if (s_hidden.owner && s_hidden.owner <= SANDS_HID_OBJECTS && d->depth) {       /* does the object write depth at all */
        uint8_t *seen = &nv2a_hw_hidden_glass[s_hidden.owner], bit = d->key.write && d->key.depth & 1 ? 2 : 4;
        if (!(__atomic_load_n(seen, __ATOMIC_RELAXED) & bit)) __atomic_fetch_or(seen, bit, __ATOMIC_RELAXED);
    }
    if (s_hidden_looked) {
        const SandsHidWant *w = &nv2a_hw_hidden_want[s_hidden_looked];
        int16_t c[4];
        float near;
        if (d->depth && sands_cull_place(c, &near) && c[0] <= c[2] && c[1] <= c[3]) {     /* the box of its corners is wide: a cell more, half a size nearer */
            s_hidden_draws++;
            s_hidden_strays += c[0] < w->cell[0] - 1 || c[1] < w->cell[1] - 1 || c[2] > w->cell[2] + 1 || c[3] > w->cell[3] + 1 || near < 0.98f * w->near - 0.5f * w->size - 0.1f;
        }
    }
    if (d->key.blend && d->key.write && d->depth) {
        if (sands_cull_pane()) return;                  /* known by its own place on the screen */
        if (s_hidden.owner && s_hidden.owner <= SANDS_HID_OBJECTS) __atomic_fetch_or(&nv2a_hw_hidden_glass[s_hidden.owner], 1, __ATOMIC_RELAXED);
        else s_hidden.unowned++;
    }
}
static void sands_hid_handoff(NgBatch *b)
{
    b->hid_frame = s_hidden.frame; b->hid_draw = s_hidden.draw; b->hid_depth = s_hidden.depth;
    s_hidden.frame = 0;
}

/* Encoder. */
static int sands_hid_ready(void)
{
    SDL_GPUGraphicsPipelineCreateInfo ci = {0};
    SDL_GPUColorTargetDescription target = {.format = SDL_GPU_TEXTUREFORMAT_R16_FLOAT};
    SDL_GPUTransferBufferCreateInfo ti = {SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD, SANDS_HID_CELLS * sizeof(__fp16), 0};
    if (s_hidden.ready || s_hidden.broken) return s_hidden.ready;
    s_hidden.broken = 1;
    if (!s_ng.far_ps || !SDL_GPUTextureSupportsFormat(s_ng.device, target.format, SDL_GPU_TEXTURETYPE_2D, SDL_GPU_TEXTUREUSAGE_COLOR_TARGET)) {
        fprintf(stderr, "[SANDS] no depth map on this GPU: every object is drawn\n");
        return 0;
    }
    ci.vertex_shader = s_ng.blit_vs; ci.fragment_shader = s_ng.far_ps;
    ci.primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
    ci.target_info.color_target_descriptions = &target; ci.target_info.num_color_targets = 1;
    s_hidden.pipeline = SDL_CreateGPUGraphicsPipeline(s_ng.device, &ci);
    s_hidden.cells = ng_image(SANDS_HID_W, SANDS_HID_H, 0, 1, SDL_GPU_TEXTUREUSAGE_COLOR_TARGET, target.format);
    for (int k = 0; k < SANDS_HID_SLOTS; k++)
        if (!(s_hidden.slot[k].buffer = SDL_CreateGPUTransferBuffer(s_ng.device, &ti))) return 0;
    if (!s_hidden.pipeline || !s_hidden.cells) return 0;
    s_hidden.broken = 0;
    return s_hidden.ready = 1;
}

static SandsHidSlot *sands_hid_slot(void)
{
    for (int k = 0; k < SANDS_HID_SLOTS; k++) {
        SandsHidSlot *s = &s_hidden.slot[k];
        if (SDL_GetAtomicInt(&s->state) != SANDS_HID_FREE) continue;
        s->frame = 0; s->queries = 0; s->number = ++s_hidden.number;
        return s;
    }
    s_hidden.full++;
    return NULL;
}

/* The check of cull.inc again: what should be behind something is drawn after
 * all that may be before it, or it would be counted where it is drawn over later. */
static void sands_cull_last(const NgBatch *B, const SandsBrief *v, uint16_t *order)
{
    static uint16_t moved[NG_DRAW_QUEUE];
    uint32_t at = 0, kept = 0, n = 0;
    if (!B->hid_frame || !s_cull_counted[0].draws) return;
    while (at < B->queued_count && order[at] != B->hid_draw) at++;
    if (at == B->queued_count) return;
    for (uint32_t i = 0; i <= at; i++) {
        const uint16_t d = order[i];
        if (d != B->hid_draw && (B->queued[d].sands_hid >= SANDS_CULL_NOTED || (B->queued[d].sands_hid >= SANDS_ELEM_BEHIND && B->queued[d].sands_hid < 50000)) && v[d].color == v[B->hid_draw].color && v[d].depth == v[B->hid_draw].depth) moved[n++] = d;
        else order[kept++] = d;
    }
    memcpy(order + kept, moved, n * sizeof *order);
}

/* Whether the pass that starts at order[oi] ends with the marked scene's depth. */
static int sands_hid_here(const NgBatch *B, const SandsBrief *v, const uint16_t *order, uint32_t oi, uint32_t end)
{
    const SandsBrief *d = &v[order[oi]];
    int found = 0;
    if (!B->hid_frame || d->depth != B->hid_depth || !sands_hid_ready()) return 0;
    for (uint32_t k = oi; k < end && v[order[k]].color == d->color && v[order[k]].depth == d->depth; k++) {
        const NgDraw *q = &B->queued[order[k]];
        if (order[k] == B->hid_draw) found = 1;
        else if (found && (q->sands_full_zs || (q->sands_host && q->key.write))) return 0;   /* cleared for something else */
    }
    return found;
}

static void sands_hid_record(NgBatch *B)
{
    SDL_GPUColorTargetInfo target = {0};
    SDL_GPUTextureSamplerBinding depth = {B->hid_depth, s_ng.linear};
    SDL_GPUTextureRegion from = {0};
    SDL_GPUTextureTransferInfo to = {0};
    SDL_GPURenderPass *pass;
    SDL_GPUCopyPass *copy;
    SandsHidSlot *s = s_hidden.check ? s_hidden.check : sands_hid_slot();
    const uint32_t frame = B->hid_frame;
    B->hid_frame = 0;
    if (!s) return;
    target.texture = s_hidden.cells; target.load_op = SDL_GPU_LOADOP_DONT_CARE; target.store_op = SDL_GPU_STOREOP_STORE;
    pass = SDL_BeginGPURenderPass(ng_cmd(), &target, 1, NULL);
    if (!pass) ng_fail("depth map pass");
    SDL_BindGPUGraphicsPipeline(pass, s_hidden.pipeline);
    SDL_BindGPUFragmentSamplers(pass, 0, &depth, 1);
    SDL_DrawGPUPrimitives(pass, 3, 1, 0, 0);
    SDL_EndGPURenderPass(pass);
    s_ng.command_samplers++; s_ng.stat_passes++;
    from.texture = s_hidden.cells; from.w = SANDS_HID_W; from.h = SANDS_HID_H; from.d = 1;
    to.transfer_buffer = s->buffer;
    copy = SDL_BeginGPUCopyPass(ng_cmd());
    SDL_DownloadFromGPUTexture(copy, &from, &to);
    SDL_EndGPUCopyPass(copy);
    s->frame = frame;
    s_hidden.recorded++;
    SDL_SetAtomicInt(&s->state, SANDS_HID_RECORDED);
}

/* Encoder, at the start of a batch: the newest finished depth map goes from the
 * GPU's memory, which reads slowly, to where the title finds it. */
static void sands_hid_collect(void)
{
    uint64_t newest = 0;
    if (!s_hidden.ready) return;
    for (int k = 0; k < SANDS_HID_SLOTS; k++) {
        SandsHidSlot *s = &s_hidden.slot[k];
        uint64_t lost = 0, pixels;
        if (SDL_GetAtomicInt(&s->state) != SANDS_HID_SENT || !SDL_QueryGPUFence(s_ng.device, s->fence)) continue;
        SDL_ReleaseGPUFence(s_ng.device, s->fence);
        s->fence = NULL;
        for (uint32_t i = 0; i < s->queries; i++)
            if (s_ng_visibility.api->read(s_ng.device, s->query[i], &pixels)) {
                if (s->whose[i] > SANDS_CULL_COUNTED) {
                    const int noted = s->whose[i] >= SANDS_CULL_NOTED;
                    __typeof__(&s_cull_counted[0]) c = &s_cull_counted[!noted ? s->whose[i] - SANDS_CULL_COUNTED : s->ends[i] ? 2 : 4];
                    static int notes;
                    if (noted && pixels && s->ends[i] && notes < 40 && ++notes)
                        fprintf(stderr, "[HID] draw behind something: %llu pixels can be seen; %s\n", (unsigned long long)pixels, s_cull_note[s->whose[i] - SANDS_CULL_NOTED]);
                    c->draws++; c->bad += pixels != 0; c->pixels += pixels; if (pixels > c->most) c->most = pixels;
                    continue;
                }
                if (s->whose[i] >= SANDS_ELEM_BEHIND && s->whose[i] < 50000 && !s->ends[i]) continue;
                if (s->whose[i] >= 20000 && s->whose[i] < 30000) { s_hidden_unlit[pixels != 0]++; continue; }
                if (!pixels) continue;
                static uint8_t told[65536];
                lost += pixels;
                if (told[s->whose[i]] < 3 && ++told[s->whose[i]])
                    fprintf(stderr, "[HID] object %u: %llu pixels can be seen; %s\n", s->whose[i], (unsigned long long)pixels,
                            s->whose[i] <= SANDS_HID_OBJECTS ? nv2a_hw_hidden_why[s->whose[i]] : s->whose[i] >= 40000 && s->whose[i] < 50000 ? nv2a_hw_elem_why[(s->whose[i] - 40000) % 5000 % SANDS_ELEMS] : "");
            }
        if (s->queries) { s_hidden.checked++; s_hidden.lost += lost; s_hidden.lost_frames += lost != 0; }
        if (s->frame && s->number > newest) {
            const __fp16 *data = SDL_MapGPUTransferBuffer(s_ng.device, s->buffer, false);
            const uint32_t next = (s_hidden.published + 1) % SANDS_HID_MAPS;
            if (data) {
                for (int i = 0; i < SANDS_HID_CELLS; i++) s_hidden.map[next][i] = 1.0f - (float)data[i] * (1.0f / 64);
                SDL_UnmapGPUTransferBuffer(s_ng.device, s->buffer);
                s_hidden.map_frame[next] = s->frame; newest = s->number;
            }
        }
        SDL_SetAtomicInt(&s->state, SANDS_HID_FREE);
    }
    if (newest) __atomic_store_n(&s_hidden.published, s_hidden.published + 1, __ATOMIC_RELEASE);
}

/* Before a batch's passes: queries for the draws of hidden objects. */
static void sands_hid_check_begin(const NgBatch *B)
{
    sands_hid_collect();
    s_hidden.check = NULL; s_hidden.open = 0; s_hid_ends = B->hid_frame != 0;
    if (s_hidden.mode != 2 || !sands_hid_ready()) return;
    for (uint32_t i = 0; i < B->queued_count; i++) {
        SandsHidSlot *s;
        if (!B->queued[i].sands_hid) continue;
        s = sands_hid_slot();
        for (int k = 0; s && k < SANDS_HID_CHECKS; k++) {
            if (!s->query[k] && !(s->query[k] = s_ng_visibility.api->create(s_ng.device))) return;
            s_ng_visibility.api->reset(ng_cmd(), s->query[k]);
        }
        s_hidden.check = s;
        return;
    }
}
static void sands_hid_check_draw(uint16_t object)
{
    SandsHidSlot *s = s_hidden.check;
    if (!s || object == s_hidden.open) return;
    if (s_hidden.open) s_ng_visibility.api->end(s_ng.cmd, s->query[s->queries++]);
    s_hidden.open = 0;
    if (!object || s->queries == SANDS_HID_CHECKS) return;
    s->whose[s->queries] = object; s->ends[s->queries] = (uint8_t)s_hid_ends;
    s_ng_visibility.api->begin(s_ng.cmd, s->query[s->queries]);
    s_hidden.open = object;
}
static void sands_hid_check_end(void)
{
    if (s_hidden.check && s_hidden.check->queries) SDL_SetAtomicInt(&s_hidden.check->state, SANDS_HID_RECORDED);
    s_hidden.check = NULL;
}

/* The command buffer is about to go: does it carry a slot? Then its fence,
 * which also covers everything submitted before it. */
static int sands_hid_recorded(void)
{
    for (int k = 0; k < SANDS_HID_SLOTS && s_hidden.ready; k++)
        if (SDL_GetAtomicInt(&s_hidden.slot[k].state) == SANDS_HID_RECORDED) return 1;
    return 0;
}
static int sands_hid_submitted(SDL_GPUFence *fence)
{
    SandsHidSlot *last = NULL;
    if (!fence) return 0;
    for (int k = 0; k < SANDS_HID_SLOTS; k++) {
        SandsHidSlot *s = &s_hidden.slot[k];
        if (SDL_GetAtomicInt(&s->state) != SANDS_HID_RECORDED) continue;
        if (last) SDL_SetAtomicInt(&(s->number > last->number ? last : s)->state, SANDS_HID_FREE);
        if (!last || s->number > last->number) last = s;
    }
    last->fence = fence;
    SDL_SetAtomicInt(&last->state, SANDS_HID_SENT);
    return 1;
}

/* The title's thread: the last map, if it is a new one. The title is done with
 * it long before SANDS_HID_MAPS - 1 further frames are drawn. */
const float *nv2a_hw_hidden_take(uint32_t *frame)
{
    static uint32_t taken;
    const uint32_t now = __atomic_load_n(&s_hidden.published, __ATOMIC_ACQUIRE);
    if (now == taken) return NULL;
    taken = now;
    *frame = s_hidden.map_frame[now % SANDS_HID_MAPS] & 0xFFFF;
    return s_hidden.map[now % SANDS_HID_MAPS];
}
int nv2a_hw_hidden_mode(void) { return ng_active() ? sands_hid_on() : 0; }
void nv2a_hw_hidden_checked(uint64_t *views, uint64_t *bad, uint64_t *pixels, uint32_t *unowned)
{
    *unowned = s_hidden.unowned; s_hidden.unowned = 0;
    *views = s_hidden.checked; *bad = s_hidden.lost_frames; *pixels = s_hidden.lost;
}

/* The device goes; every submission has finished. */
static void sands_hid_destroy(void)
{
    s_hidden.ready = 0; s_hidden.broken = 1;
    for (int k = 0; k < SANDS_HID_SLOTS; k++) {
        SandsHidSlot *s = &s_hidden.slot[k];
        if (s->fence) SDL_ReleaseGPUFence(s_ng.device, s->fence);
        if (s->buffer) SDL_ReleaseGPUTransferBuffer(s_ng.device, s->buffer);
        for (int i = 0; i < SANDS_HID_CHECKS; i++)
            if (s->query[i]) s_ng_visibility.api->destroy(s_ng.device, s->query[i]);
        s->fence = NULL; s->buffer = NULL;
        memset(s->query, 0, sizeof s->query);
    }
    if (s_hidden.cells) SDL_ReleaseGPUTexture(s_ng.device, s_hidden.cells);
    if (s_hidden.pipeline) SDL_ReleaseGPUGraphicsPipeline(s_ng.device, s_hidden.pipeline);
    s_hidden.cells = NULL; s_hidden.pipeline = NULL;
}
