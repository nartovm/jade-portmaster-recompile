// late_pass.inc against random frames: every picture shown, copied, read back
// or sampled must be the one the renderer without a held pass produces. An
// image is modelled by the history of what was done to it; the display shows
// no alpha, so its history leaves alpha-only and depth-only draws out. The
// frames go into one to five pictures in turn, as the game uses three.
#include <assert.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef uint8_t Uint8;
typedef int32_t Sint32;
typedef struct SDL_GPUTexture { uint64_t rgb, all; } SDL_GPUTexture;
typedef struct { SDL_GPUTexture *texture; void *sampler; } SDL_GPUTextureSamplerBinding;
typedef struct { uint64_t content; } SDL_GPUBuffer;
typedef struct { SDL_GPUBuffer *buffer; uint32_t offset; } SDL_GPUBufferBinding;
typedef struct { float x, y, w, h, min_depth, max_depth; } SDL_GPUViewport;
typedef struct { int x, y, w, h; } SDL_Rect;
typedef struct { float r, g, b, a; } SDL_FColor;
typedef int SDL_GPUTextureFormat;
enum { SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM = 4, SDL_GPU_TEXTUREFORMAT_B8G8R8A8_UNORM = 12 };
enum { SDL_GPU_LOADOP_LOAD, SDL_GPU_LOADOP_CLEAR, SDL_GPU_LOADOP_DONT_CARE };
enum { SDL_GPU_STOREOP_STORE, SDL_GPU_STOREOP_DONT_CARE };
enum { SDL_GPU_INDEXELEMENTSIZE_16BIT };
typedef struct { SDL_GPUTexture *texture; int load_op, store_op; SDL_FColor clear_color; } SDL_GPUColorTargetInfo;
typedef struct { SDL_GPUTexture *texture; int load_op, store_op, stencil_load_op, stencil_store_op; } SDL_GPUDepthStencilTargetInfo;
typedef struct { uint32_t shader, mask, depth, composite, reads_alpha, sum, format; } SDL_GPUGraphicsPipeline;
typedef struct { int open; } SDL_GPURenderPass;
typedef struct { int unused; } SDL_GPUCommandBuffer;

#define NV2A_VSH_CONSTANTS 192
#define NG_DRAW_QUEUE 1024
enum { SANDS_HOST_SUM = 1 };
typedef struct { float v[32]; } HwVertex;
typedef struct { float f[4]; } HwPsConst;
typedef struct { int shader; uint32_t cbytes; } NgTranslatedVertex;
typedef struct {
    uint32_t composite, shader, mask, blend, src, dst, op, depth, write, cmp, cull, ccw, vertex_stride, clear_stencil, sands_fast;
    NgTranslatedVertex *translated_vs;
    SDL_GPUTextureFormat format;
} NgPipelineKey;
typedef struct {
    NgPipelineKey key;
    SDL_GPUTexture *color, *depth;
    SDL_GPUTextureSamplerBinding textures[8];
    struct { float x[16]; } vc;
    SDL_GPUViewport vp;
    SDL_Rect sc;
    SDL_FColor blend;
    uint32_t offset, count, reused_geometry, resident, first_index, index_count, cslot;
    uint32_t sands_host, sands_stencil;
    uint8_t sands_full_overwrite, sands_full_zs;
    HwPsConst *pc;
    uint32_t id;
} NgDraw;
typedef struct { uint32_t draw, method, value; } NgVisEvent;
typedef struct { uint32_t vertex_offset, index_offset; } NgResidentUpload;
typedef struct { SDL_GPUTexture *texture; int depth; } SandsClear;
typedef struct { SDL_GPUTexture *image; uint64_t content; } SandsUpload;
typedef struct {
    NgDraw *queued;
    uint64_t cycled;   /* the model's: this batch starts the vertex and index rings again */
    float (*cpool)[NV2A_VSH_CONSTANTS][4];
    uint32_t queued_count, queued_bytes, queued_index_bytes, vertex_offset, index_offset, vis_event_count, res_upload_count, nclears, nuploads, copy_w, copy_h;
    NgResidentUpload res_uploads[2];
    SandsClear clears[4];
    SandsUpload uploads[2];
    NgVisEvent vis_events[4];
    uint32_t hid_frame, hid_draw;
    SDL_GPUTexture *copy_from, *copy_to, *present_from, *late_front;
} NgBatch;
typedef struct { int unused; } SDL_GPUDevice;
static struct {
    SDL_GPUDevice *device;
    SDL_GPUTextureFormat depth_format;
    SDL_GPUCommandBuffer *cmd;
    SDL_GPUBuffer *vertices, *indices, *res_vertices, *res_indices;
    void *linear, *sum_ps;
    int vc_valid, pc_valid, last_cslot, last_pslot;
    uint32_t pushed_cbytes, pushed_pcbytes, command_samplers, stat_passes;
} s_ng;
static struct { int enabled; } s_ng_visibility;
static struct { int mode; } s_dl;
static void SDL_ReleaseGPUTexture(SDL_GPUDevice *d, SDL_GPUTexture *t);
#define SDL_arraysize(a) (sizeof (a) / sizeof (a)[0])
#include "halfbloom.h"
#define ng_fail(x) (fprintf(stderr, "%s\n", x), abort())

/* ---- the model of the GPU ------------------------------------------------ */
static uint64_t mix(uint64_t h, uint64_t v) { h ^= v + 0x9E3779B97F4A7C15ull + (h << 6) + (h >> 2); return h * 0xFF51AFD7ED558CCDull; }
static uint64_t garbage(void) { static uint64_t n; return mix(0xBADull, ++n); }
static SDL_GPUCommandBuffer command;
static SDL_GPURenderPass the_pass;
static struct {
    SDL_GPUTexture *color, *depth; int color_store, depth_store;
    const SDL_GPUGraphicsPipeline *pipeline;
    uint64_t samples, vertex, constants, fragment, state;
    const SDL_GPUTexture *first, *second;
    SDL_GPUBuffer *vb, *ib;
} gpu;
static uint32_t passes;
enum { PICTURES = 5 };
static SDL_GPUTexture picture[PICTURES], zs, small[3], texture[3], composed, screen;
static SDL_GPUTexture *front;   /* this frame's */
/* Images made by the code under test: a released one must not be used again. */
static struct { SDL_GPUTexture t; int alive; } made[16];
enum { SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET = 1, SDL_GPU_TEXTUREUSAGE_COLOR_TARGET = 2, SDL_GPU_TEXTUREUSAGE_SAMPLER = 4 };
static SDL_GPUTexture *ng_image(uint32_t w, uint32_t h, int cube, uint32_t levels, int usage, SDL_GPUTextureFormat format)
{
    assert(w && h && !cube && levels == 1 && usage && format);
    for (int i = 0; i < 16; i++)
        if (!made[i].alive) { made[i].alive = 1; made[i].t.rgb = garbage(); made[i].t.all = garbage(); return &made[i].t; }
    abort();
}
static void SDL_ReleaseGPUTexture(SDL_GPUDevice *d, SDL_GPUTexture *t)
{
    (void)d;
    for (int i = 0; i < 16; i++) if (t == &made[i].t) { assert(made[i].alive); made[i].alive = 0; return; }
    abort();
}
static void usable(const SDL_GPUTexture *t) { for (int i = 0; i < 16; i++) if (t == &made[i].t) assert(made[i].alive); }
static SDL_GPUTextureFormat screen_format;   /* pictures are B8G8R8A8 */
#define FULL ((uint64_t)(640 * 1000) << 32 | (uint32_t)(480 * 1000))
static SDL_GPURenderPass *SDL_BeginGPURenderPass(SDL_GPUCommandBuffer *c, const SDL_GPUColorTargetInfo *ct, uint32_t n, const SDL_GPUDepthStencilTargetInfo *ds)
{
    assert(c == &command && n == 1 && !the_pass.open);
    memset(&gpu, 0, sizeof gpu);
    usable(ct->texture); if (ds) usable(ds->texture);
    gpu.color = ct->texture; gpu.color_store = ct->store_op;
    if (ct->load_op == SDL_GPU_LOADOP_CLEAR) gpu.color->rgb = gpu.color->all = 1;
    if (ct->load_op == SDL_GPU_LOADOP_DONT_CARE) { gpu.color->rgb = garbage(); gpu.color->all = garbage(); }
    if (ds) {
        gpu.depth = ds->texture; gpu.depth_store = ds->store_op;
        if (ds->load_op == SDL_GPU_LOADOP_CLEAR) ds->texture->all = 1;
        if (ds->load_op == SDL_GPU_LOADOP_DONT_CARE) ds->texture->all = garbage();
    }
    the_pass.open = 1; passes++; gpu.state = FULL;   /* a pass starts with the target's own */
    return &the_pass;
}
static void SDL_EndGPURenderPass(SDL_GPURenderPass *p)
{
    assert(p->open); p->open = 0;
    if (gpu.color_store == SDL_GPU_STOREOP_DONT_CARE) { gpu.color->rgb = garbage(); gpu.color->all = garbage(); }
    if (gpu.depth && gpu.depth_store == SDL_GPU_STOREOP_DONT_CARE) gpu.depth->all = garbage();
}
static void SDL_BindGPUGraphicsPipeline(SDL_GPURenderPass *p, SDL_GPUGraphicsPipeline *g)
{
    assert(p->open && g);
    assert(!!(g->depth & 2) == (gpu.depth != NULL));   /* pipeline and pass agree on the attachments */
    assert((int)g->format == (gpu.color == &screen ? screen_format : SDL_GPU_TEXTUREFORMAT_B8G8R8A8_UNORM));
    gpu.pipeline = g;
}
static void SDL_BindGPUVertexBuffers(SDL_GPURenderPass *p, uint32_t f, const SDL_GPUBufferBinding *b, uint32_t n) { assert(p->open && !f && n == 1); gpu.vb = b->buffer; }
static void SDL_BindGPUIndexBuffer(SDL_GPURenderPass *p, const SDL_GPUBufferBinding *b, int s) { assert(p->open && !s); gpu.ib = b->buffer; }
static void SDL_SetGPUViewport(SDL_GPURenderPass *p, const SDL_GPUViewport *v) { assert(p->open); gpu.state = (gpu.state & 0xFFFFFFFF) | (uint64_t)(v->x + v->w * 1000) << 32; }
static void SDL_SetGPUScissor(SDL_GPURenderPass *p, const SDL_Rect *r) { assert(p->open && r->w > 0); gpu.state = (gpu.state & ~0xFFFFFFFFull) | (uint32_t)(r->y + r->h * 1000); }
static void SDL_SetGPUBlendConstants(SDL_GPURenderPass *p, SDL_FColor c) { assert(p->open); (void)c; }
static void SDL_SetGPUStencilReference(SDL_GPURenderPass *p, Uint8 r) { assert(p->open); (void)r; }
static void SDL_BindGPUFragmentSamplers(SDL_GPURenderPass *p, uint32_t f, const SDL_GPUTextureSamplerBinding *b, uint32_t n)
{
    assert(p->open && !f);
    gpu.samples = 7; gpu.first = b[0].texture; gpu.second = n > 1 ? b[1].texture : NULL;
    for (uint32_t i = 0; i < n; i++) usable(b[i].texture);
    for (uint32_t i = 0; i < n; i++) if (b[i].texture) { assert(b[i].texture != gpu.color); gpu.samples = mix(gpu.samples, b[i].texture->rgb); }
}
static uint64_t bytes_of(const void *data, uint32_t n) { uint64_t h = n; for (uint32_t i = 0; i < n; i++) h = mix(h, ((const uint8_t *)data)[i]); return h; }
static void SDL_PushGPUVertexUniformData(SDL_GPUCommandBuffer *c, uint32_t slot, const void *data, uint32_t n) { assert(c == &command); if (slot) gpu.constants = bytes_of(data, n); else gpu.vertex = bytes_of(data, n); }
static void SDL_PushGPUFragmentUniformData(SDL_GPUCommandBuffer *c, uint32_t slot, const void *data, uint32_t n) { assert(c == &command && !slot); gpu.fragment = bytes_of(data, n); }
static uint64_t added(uint64_t rgb, const SDL_GPUTexture *bloom) { return mix(mix(13, rgb), bloom->rgb); }
static uint32_t sums;
static void drawn(uint64_t what)
{
    const SDL_GPUGraphicsPipeline *g = gpu.pipeline;
    SDL_GPUTexture *c = gpu.color;
    assert(the_pass.open && g);
    if (g->shader == 1) {   /* the copy writes alpha 1 */
        assert(gpu.first && gpu.first != c && !g->sum == !gpu.second && gpu.state == FULL);
        c->rgb = g->sum ? added(gpu.first->rgb, gpu.second) : gpu.first->rgb; c->all = 55; sums += g->sum;
        return;
    }
    if (g->shader == 3) {   /* the bloom: how much of the picture gets it is part of the result */
        c->rgb = added(c->rgb, gpu.first); if (gpu.state != FULL) c->rgb = mix(c->rgb, gpu.state);
        c->all = mix(c->all, c->rgb);
        return;
    }
    if (g->shader == 2) {   /* the renderer's own clears: whole planes, whatever was there */
        if (g->depth & 1) gpu.depth->all = 99;
        if (g->mask == 15) c->rgb = c->all = mix(77, gpu.fragment);
        if (g->mask == 8) c->all = mix(88, c->rgb);
        return;
    }
    what = mix(mix(mix(mix(what, gpu.samples), g->shader), g->mask), gpu.state);
    if (g->reads_alpha) what = mix(what, c->all);
    if (g->depth & 1) { assert(gpu.depth); what = mix(what, gpu.depth->all); gpu.depth->all = mix(gpu.depth->all, what); }
    if (g->mask & 7) c->rgb = mix(c->rgb, what);
    if (g->mask) c->all = mix(c->all, what);
}
static void SDL_DrawGPUIndexedPrimitives(SDL_GPURenderPass *p, uint32_t n, uint32_t inst, uint32_t first, Sint32 vertex, uint32_t base)
{
    assert(p->open && inst == 1 && !base);
    drawn(mix(mix(mix(mix(mix(mix(mix(3, n), first), (uint64_t)vertex), gpu.vb->content), gpu.ib->content), gpu.constants), mix(gpu.vertex, gpu.fragment)));
}
static void SDL_DrawGPUPrimitives(SDL_GPURenderPass *p, uint32_t n, uint32_t inst, uint32_t first, uint32_t base)
{
    assert(p->open && inst == 1 && !base);
    drawn(mix(mix(5, n), first));
}

static int joined_reader, compiling;
static void sands_late_settle(void);
static SDL_GPUCommandBuffer *ng_cmd(void) { sands_late_settle(); s_ng.cmd = &command; return &command; }
static SDL_GPUGraphicsPipeline *ng_pipeline(const NgPipelineKey *key, int defer)
{
    static SDL_GPUGraphicsPipeline all[128];
    static int n;
    SDL_GPUGraphicsPipeline want = {key->shader, key->mask, key->depth, key->composite, key->blend && key->src == 0x304, key->shader == 1 && key->sands_fast, (uint32_t)key->format};
    if (defer && compiling) return NULL;
    for (int i = 0; i < n; i++) if (!memcmp(&all[i], &want, sizeof want)) return &all[i];
    assert(n < 128);
    all[n] = want;
    return &all[n++];
}
static int sands_tile_opt_enabled(void) { return 1; }
static uint32_t sands_vl_stride(uint32_t s) { return s; }
static uint32_t sands_ps_bytes(uint32_t shader) { (void)shader; return sizeof(HwPsConst); }
static void sands_drawlog_draw(const NgDraw *d, int ref, uint32_t samplers) { (void)d; (void)ref; (void)samplers; }

#include "passes.inc"
#include "late_pass.inc"

static void sands_draw_meter(SDL_GPURenderPass *pass, SDL_GPUTexture *meter, float width)
{
    SDL_GPUTextureSamplerBinding binding = {meter, s_ng.linear};
    assert(pass->open && width == 640 && gpu.pipeline->shader == 1);
    (void)binding;
}

/* ---- a small encoder ------------------------------------------------------ */
static SDL_GPUBuffer buffer[4];
static NgTranslatedVertex program = {1, 64};
static uint64_t log_a[4096], log_b[4096], *seen;
static uint32_t nseen;
static void see(uint64_t v) { assert(nseen < 4096); seen[nseen++] = v; }
static uint64_t kept;   /* new contents that both runs of a stream agree on */
static uint64_t garbage_kept(void) { return mix(0xC0DE, ++kept); }

static uint32_t moved_behind, held_with_events, aside;
static void encode(NgBatch *B)
{
    static SandsBrief brief[NG_DRAW_QUEUE];
    static uint16_t order[NG_DRAW_QUEUE];
    SDL_GPUGraphicsPipeline *ready[NG_DRAW_QUEUE];
    uint8_t reference[NG_DRAW_QUEUE] = {0}, plan[NG_DRAW_QUEUE] = {0};
    SDL_GPURenderPass *pass = NULL;
    const SDL_GPUTexture *color = NULL, *depth = NULL;
    uint32_t n = B->queued_count, at, i;
    int may, bloom = 0;
    s_late.encoding = 1;
    B->queued_bytes = B->queued_index_bytes = n ? 64 : 0;
    if (B->cycled) B->vertex_offset = B->index_offset = 0;
    else if (n && (!B->vertex_offset || !B->index_offset)) B->vertex_offset = B->index_offset = 3200;
    sands_late_before(B);
    for (i = 0; i < B->nuploads; i++) B->uploads[i].image->rgb = B->uploads[i].image->all = B->uploads[i].content;
    if (n && B->cycled) for (i = 0; i < 2; i++) buffer[i].content = B->cycled + i;
    for (i = 0; i < B->res_upload_count; i++) {
        if (!B->res_uploads[i].vertex_offset) buffer[2].content = garbage_kept();
        if (!B->res_uploads[i].index_offset) buffer[3].content = garbage_kept();
    }
    for (i = 0; i < n; i++) { sands_brief(&brief[i], &B->queued[i]); ready[i] = ng_pipeline(&B->queued[i].key, 0); }
    if (n) {
        SDL_GPUTexture *seed[1] = {&zs};
        sands_late_queue(B, brief);
        uint8_t *counted = sands_flush_counted(B->vis_events, B->vis_event_count, n, s_ng_visibility.enabled);
        sands_flush_order(brief, B->queued, n, B->vis_events, B->vis_event_count, order);
        if (counted) moved_behind += sands_flush_sink(brief, B->queued, n, B->vis_events, B->vis_event_count, order, counted);
        const uint32_t before = B->queued_count;
        aside += sands_late_aside(B, brief, order, ready, reference, counted);
        assert(B->queued_count <= before && (s_late.mode || B->queued_count == before));
        n = B->queued_count;
        sands_pass_lifetime_seeded(brief, B->queued, n, order, plan, 0, counted, seed, B->late_front != NULL);
    }
    at = sands_late_start(B, brief, order, ready, reference, plan, &may);
    if (may && B->vis_event_count) held_with_events++;
    for (i = 0; i < at; i++) {
        NgDraw *d = &B->queued[order[i]];
        if (d->key.composite) {   /* the pair goes to the small image and is added once */
            assert(d->key.composite == 4 && B->queued[order[i + 1]].key.composite == 2);
            if (pass) SDL_EndGPURenderPass(pass);
            pass = NULL; color = NULL;
            {   /* sands_half_redirect's choice of the image */
                uint32_t w = d->id % 97 ? 160 : 320;
                if (!sands_half.image || sands_half.w != w) {
                    sands_half_release(s_ng.device);
                    sands_half.image = ng_image(w, w, 0, 1, 6, 12); sands_half.w = w;
                } else if (sands_half.lent) {
                    sands_half.image = sands_half.nspare ? sands_half.spare[--sands_half.nspare] : ng_image(w, w, 0, 1, 6, 12);
                    sands_half.lent = 0;
                }
            }
            sands_half.image->rgb = sands_half.image->all = mix(mix(11, d->id), d->textures[0].texture->rgb);
            sands_half.color = d->color; sands_half.pending = 1;
            sands_half.add_key = (NgPipelineKey){.shader = 3, .mask = 7, .format = SDL_GPU_TEXTUREFORMAT_B8G8R8A8_UNORM};
            sands_half.add = ng_pipeline(&sands_half.add_key, 0);
            sands_half.vp = d->vp; sands_half.sc = d->sc;
            i++;
            if (may && i + 1 == at) bloom = sands_late_bloom(B, brief, order, at);
            if (sands_half.pending) {
                SDL_GPUColorTargetInfo ct = {.texture = sands_half.color};
                SDL_GPUTextureSamplerBinding image = {sands_half.image, NULL};
                pass = SDL_BeginGPURenderPass(ng_cmd(), &ct, 1, NULL);
                SDL_BindGPUGraphicsPipeline(pass, sands_half.add);
                SDL_SetGPUViewport(pass, &sands_half.vp); SDL_SetGPUScissor(pass, &sands_half.sc);
                SDL_BindGPUFragmentSamplers(pass, 0, &image, 1);
                SDL_DrawGPUPrimitives(pass, 3, 1, 0, 0);
                SDL_EndGPURenderPass(pass);
                pass = NULL; sands_half.pending = 0;
            }
            continue;
        }
        if (!pass || color != d->color || depth != d->depth) {
            SDL_GPUColorTargetInfo ct = {.texture = d->color};
            SDL_GPUDepthStencilTargetInfo ds = {.texture = d->depth};
            if (pass) SDL_EndGPURenderPass(pass);
            for (uint32_t c = 0; c < B->nclears; c++) {
                if (B->clears[c].texture == d->color) { ct.load_op = SDL_GPU_LOADOP_CLEAR; B->clears[c].texture = NULL; }
                else if (d->depth && B->clears[c].texture == d->depth) { ds.load_op = SDL_GPU_LOADOP_CLEAR; B->clears[c].texture = NULL; }
            }
            if (d->sands_full_zs) ds.load_op = SDL_GPU_LOADOP_DONT_CARE;
            if (plan[i] & SANDS_DROP_ZS) ds.store_op = SDL_GPU_STOREOP_DONT_CARE;
            pass = SDL_BeginGPURenderPass(ng_cmd(), &ct, 1, d->depth ? &ds : NULL);
            color = d->color; depth = d->depth;
        }
        {   /* one held draw, by the code under test's own rules of offsets */
            uint32_t samplers = d->sands_host ? 0 : d->key.shader >= 5 ? 1 : 8;
            SDL_GPUBufferBinding vb = {d->resident ? s_ng.res_vertices : s_ng.vertices, 0}, ib = {d->resident ? s_ng.res_indices : s_ng.indices, 0};
            SDL_BindGPUGraphicsPipeline(pass, ready[order[i]]);
            SDL_BindGPUVertexBuffers(pass, 0, &vb, 1);
            SDL_SetGPUViewport(pass, &d->vp); SDL_SetGPUScissor(pass, &d->sc);
            if (samplers) SDL_BindGPUFragmentSamplers(pass, 0, d->textures, samplers);
            SDL_PushGPUVertexUniformData(&command, 0, &d->vc, 64);
            SDL_PushGPUFragmentUniformData(&command, 0, d->pc, sizeof *d->pc);
            if (d->index_count) {
                SDL_BindGPUIndexBuffer(pass, &ib, 0);
                SDL_PushGPUVertexUniformData(&command, 1, B->cpool[d->cslot], d->key.translated_vs->cbytes);
                SDL_DrawGPUIndexedPrimitives(pass, d->index_count, 1, d->first_index + (d->reused_geometry ? 0 : B->index_offset / 2),
                    (Sint32)((d->offset + (d->reused_geometry ? 0 : B->vertex_offset)) / d->key.vertex_stride), 0);
            } else SDL_DrawGPUPrimitives(pass, d->count, 1, d->sands_host ? 0 : (B->vertex_offset + d->offset) / (uint32_t)sizeof(HwVertex), 0);
        }
    }
    if (pass) SDL_EndGPURenderPass(pass);
    if (bloom || at < n) sands_late_hold(B, brief, order, at, ready, plan);
    for (uint32_t c = 0; c < B->nclears; c++)
        if (B->clears[c].texture) B->clears[c].texture->rgb = B->clears[c].texture->all = 1;
    for (i = 0; i < B->vis_event_count; i++) {
        assert(!may || B->vis_events[i].draw <= at);
        if (B->vis_events[i].method == 0x17CC) s_ng_visibility.enabled = B->vis_events[i].value != 0;
    }
    assert(!may || !s_ng_visibility.enabled);
    if (B->copy_from) { B->copy_to->rgb = B->copy_from->rgb; B->copy_to->all = B->copy_from->all; see(B->copy_to->rgb); see(B->copy_to->all); }
    if (B->present_from) {
        if (!sands_late_present(B->present_from, &screen, screen_format, 640, 480, &texture[0])) {
            for (int k = 0; k < SANDS_LATE_PICTURES; k++) assert(s_late.pass[k].front != B->present_from);
            screen.rgb = B->present_from->rgb;
            passes++;   /* the plain copy */
        }
        see(screen.rgb);
    }
    s_late.encoding = 0;
}

static uint32_t rnd(uint32_t n) { return (uint32_t)rand() % n; }
static uint32_t ids;
static uint64_t dropped, redrawn;
/* Something that disturbs a held pass: often in one half of the streams, about
 * as rarely as in the game in the other. */
static int quiet;
static int now_and_then(uint32_t n) { return !rnd(quiet ? 20 * n : n); }
static NgDraw make(SDL_GPUTexture *color, SDL_GPUTexture *depth, int test)
{
    NgDraw d = {0};
    d.id = ++ids;
    d.color = color; d.depth = depth;
    d.key.format = SDL_GPU_TEXTUREFORMAT_B8G8R8A8_UNORM;
    d.key.shader = 5 + rnd(3); d.key.mask = rnd(8) ? 7 : 8; d.key.depth = (depth ? 2 : 0) | (depth && test);
    d.key.vertex_stride = 32; d.key.translated_vs = &program;
    if (!rnd(20)) { d.key.blend = 1; d.key.src = 0x304; d.key.dst = 1; }
    for (int k = 0; k < 8; k++) d.textures[k].texture = &texture[rnd(3)];
    d.vc.x[0] = (float)ids; d.pc = (HwPsConst *)calloc(1, sizeof *d.pc); d.pc->f[0] = (float)rnd(9);
    d.vp = (SDL_GPUViewport){(float)rnd(2), 0, 640, 480, 0, 1}; d.sc = (SDL_Rect){0, (int)rnd(2), 640, 479};
    d.offset = 32 * rnd(50); d.first_index = rnd(50); d.count = 6; d.cslot = rnd(4);
    d.index_count = rnd(4) ? 6 * (1 + rnd(5)) : 0;
    d.reused_geometry = rnd(2); d.resident = d.reused_geometry && rnd(2);
    return d;
}

/* A level or the menus: the held pass is for the menus only. */
static int level;
static uint32_t switched;
int resot_scene_level(void) { return level; }

/* One random stream of batches; the same seed gives the same stream. */
static void stream(unsigned seed, int mode, uint64_t *out, uint32_t *held, uint32_t *passes_used)
{
    static NgDraw queue[NG_DRAW_QUEUE];
    static float cpool[8][NV2A_VSH_CONSTANTS][4];
    const uint32_t pictures = seed % 4 ? 3 : 1 + seed / 4 % PICTURES;
    srand(seed); level = 0; ids = 0; kept = 0; quiet = seed / 2 % 2;
    screen_format = seed & 1 ? SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM : SDL_GPU_TEXTUREFORMAT_B8G8R8A8_UNORM;
    s_ng.depth_format = 1;
    sands_late_forget(); sands_half_release(NULL);
    for (int i = 0; i < 16; i++) assert(!made[i].alive);   /* nothing is left behind */
    memset(&s_late, 0, sizeof s_late); s_late.mode = mode;
    memset(&sands_half, 0, sizeof sands_half); s_ng_visibility.enabled = 0;
    for (int i = 0; i < PICTURES; i++) picture[i] = (SDL_GPUTexture){1 + (unsigned)i, 1 + (unsigned)i};
    zs = picture[0]; composed = zs; screen = zs; front = &picture[0];
    for (int i = 0; i < 3; i++) { small[i] = (SDL_GPUTexture){2, 2}; texture[i] = (SDL_GPUTexture){20 + (unsigned)i, 20 + (unsigned)i}; }
    for (int i = 0; i < 4; i++) buffer[i].content = 100 + (unsigned)i;
    s_ng.sum_ps = &buffer; s_ng.vertices = &buffer[0]; s_ng.indices = &buffer[1]; s_ng.res_vertices = &buffer[2]; s_ng.res_indices = &buffer[3];
    seen = out; nseen = 0; passes = 0;
    for (int frame = 0; frame < 40; frame++) {
        NgBatch b = {.queued = queue, .cpool = cpool, .copy_w = 640, .copy_h = 480};
        uint32_t n = 0, i, late = rnd(6);
        int calm = !now_and_then(4), whole = rnd(4) != 0;
        SDL_GPUTexture *before = front;   /* the last frame's picture */
        front = &picture[(uint32_t)frame % pictures];
        if (seed % 4 == 1 && !rnd(12)) { level = !level; switched++; }   /* a level is loaded, or left */
        for (i = 0; i < 8; i++) for (int k = 0; k < 16; k++) cpool[i][k / 4][k % 4] = (float)(frame * 100 + (int)i * 10 + k);
        compiling = !rnd(30);
        /* The frame: sometimes a look at the last picture, sometimes no clear. */
        if (!calm && !rnd(3)) { queue[n] = make(&small[2], NULL, 0); queue[n++].textures[0].texture = before; }
        if (calm || rnd(3)) b.clears[b.nclears++] = (SandsClear){front, 0};
        b.clears[b.nclears++] = (SandsClear){&zs, 1};   /* the depth is scratch: discard.h proved it */
        for (i = 1 + rnd(5); i--;) queue[n++] = make(front, &zs, 1);
        if (!rnd(5)) {   /* the frame in two batches: the second one needs the first one's depth */
            NgBatch first = b;
            first.queued_count = n; n = 0; b.nclears = 0;
            first.vertex_offset = first.index_offset = 3200;
            if (now_and_then(6)) first.cycled = 7000 + 2 * (unsigned)frame;
            if (now_and_then(6)) { first.nuploads = 1; first.uploads[0] = (SandsUpload){&texture[rnd(3)], 3000 + (unsigned)frame}; }
            encode(&first);
            if (now_and_then(3)) ng_cmd();   /* the executor records something in between */
            if (!rnd(3)) { NgBatch again = {.queued = queue, .copy_w = 640, .copy_h = 480, .present_from = before}; if (before != front) encode(&again); }
            for (i = 1 + rnd(5); i--;) queue[n++] = make(front, &zs, 1);
        }
        if (!rnd(3)) {  /* a shadow that comes late, then more of the picture */
            if (rnd(4)) { b.clears[b.nclears++] = (SandsClear){&small[2], 0}; queue[n++] = make(&small[2], NULL, 0); }
            if (rnd(4)) { queue[n] = make(front, &zs, 1); queue[n++].textures[0].texture = &small[2]; }
            for (i = 1 + rnd(2); i--;) queue[n++] = make(&small[2], NULL, 0);
            for (i = 1 + rnd(3); i--;) queue[n++] = make(front, &zs, 1);
        }
        if (rnd(5)) {   /* the bloom levels, then the composite pair */
            for (i = 0; i < 2; i++) { queue[n] = make(&small[i], NULL, 0); queue[n++].textures[0].texture = i ? &small[0] : front; }
            if (rnd(5)) for (i = 0; i < 2; i++) {
                queue[n] = make(front, NULL, 0); queue[n].textures[0].texture = &small[1]; queue[n].key.mask = 7; queue[n].key.composite = i ? 2 : 4;
                if (whole) { queue[n].vp.x = 0; queue[n].sc = (SDL_Rect){0, 0, 640, 480}; }
                n++;
            }
            if (!rnd(4)) { queue[n] = make(&small[2], NULL, 0); queue[n++].textures[0].texture = front; }
        }
        if (late && rnd(6)) {   /* the depth and alpha clears before the HUD */
            NgDraw d = make(front, &zs, 1);
            d.sands_host = 1; d.key.shader = 2; d.key.mask = 0; d.index_count = 0; d.count = 3; d.sands_full_zs = 1; queue[n++] = d;
            d = make(front, &zs, 0); d.sands_host = 1; d.key.shader = 2; d.key.mask = 8; d.index_count = 0; d.count = 3;
            if (!rnd(12)) { d.key.mask = 15; d.sands_full_overwrite = 1; }   /* the picture starts over */
            if (rnd(4)) queue[n++] = d;
        }
        for (i = 0; i < late; i++) queue[n++] = make(front, &zs, !rnd(4));
        if (!calm && !rnd(4) && n) queue[n - 1].textures[0].texture = front == queue[n - 1].color ? &small[1] : front;
        if (now_and_then(9) && n && before != queue[n - 1].color) queue[n - 1].textures[1].texture = before;   /* the last frame, blended in */
        b.queued_count = n;
        b.vertex_offset = 3200 * (1 + rnd(3)); b.index_offset = 600 * (1 + rnd(3));
        if (now_and_then(9)) b.cycled = 9000 + 2 * (unsigned)frame;
        if (now_and_then(15)) { b.res_upload_count = 1; b.res_uploads[0] = (NgResidentUpload){64 * rnd(2), 64 * rnd(2)}; }
        if (now_and_then(12)) { b.nuploads = 1; b.uploads[0] = (SandsUpload){&texture[rnd(3)], 1000 + (unsigned)frame}; }
        b.late_front = front;
        if (!rnd(3)) {   /* a lamp's halo is asked about */
            uint32_t e = 0;
            for (i = 0; i < 3; i++) { e += rnd(3); if (e > n) e = n; b.vis_events[i] = (NgVisEvent){e, rnd(2) ? 0x17CC : 0x17D0, !rnd(4)}; }
            b.vis_events[i] = (NgVisEvent){rnd(5) ? e : n, 0x17CC, !rnd(9)};
            b.vis_event_count = 4;
        }
        encode(&b);
        memset(cpool, 0x55, sizeof cpool);   /* the executor fills the set again */
        if (!calm && !rnd(3)) {              /* the executor reads a picture itself */
            const SDL_GPUTexture *t = &picture[rnd(pictures)];
            ng_cmd(); joined_reader++;
            see(t->rgb); see(t->all);
        }
        NgBatch p = {.queued = queue, .cpool = cpool, .copy_w = 640, .copy_h = 480};
        if (!calm && !rnd(3)) { p.copy_from = front; p.copy_to = &composed; encode(&p); p.copy_from = NULL; p.present_from = &composed; }
        else p.present_from = front;
        if (seed % 8 == 5 && !rnd(6)) p.present_from = &small[2];   /* an image whose last pass is held aside (Warrior Within's films) */
        if (now_and_then(10)) { p.nuploads = 1; p.uploads[0] = (SandsUpload){&texture[rnd(3)], 5000 + (unsigned)frame}; }
        for (i = 1 + !rnd(6); i--;) { encode(&p); p.nuploads = 0; }   /* the idle repaint shows it again */
    }
    ng_cmd();
    for (uint32_t i = 0; i < pictures; i++) { see(picture[i].rgb); see(picture[i].all); }
    for (int i = 0; i < 3; i++) { see(small[i].rgb); see(small[i].all); }
    *held = (uint32_t)s_late.shown; *passes_used = passes;
    dropped += s_late.dropped; redrawn += s_late.redrawn;
}

int main(void)
{
    uint64_t shown = 0, with = 0, without = 0;
    for (unsigned seed = 1; seed <= 4000; seed++) {
        uint32_t h, off, pa, pb, na;
        stream(seed, 0, log_a, &off, &pa);
        na = nseen;
        assert(!off);
        stream(seed, 1, log_b, &h, &pb);
        if (na != nseen || memcmp(log_a, log_b, na * sizeof *log_a)) {
            uint32_t i = 0;
            while (i < na && log_a[i] == log_b[i]) i++;
            fprintf(stderr, "seed %u: view %u of %u differs\n", seed, i, na);
            return 1;
        }
        shown += h; without += pa; with += pb;
    }
    assert(joined_reader);
    (void)sands_pass_stats; (void)sands_pass_lifetime; (void)sands_late_stats;
    assert(held_with_events > 5000 && moved_behind > 500 && aside > 5000);
    printf("late pass: %u held with halos, %u runs moved, %u of other images held; 160000 frames, %llu shown with the held pass, %llu never needed in the picture, %llu put back, passes %llu -> %llu\n",
           held_with_events, moved_behind, aside, (unsigned long long)shown, (unsigned long long)dropped, (unsigned long long)redrawn, (unsigned long long)without, (unsigned long long)with);
    fflush(stdout);
    assert(shown > 60000 && dropped > 30000 && with < without && sums > 20000 && switched > 5000);
    return 0;
}
