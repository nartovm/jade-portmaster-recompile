/* Wave H follow-up instrumentation (included by the native renderer right
 * after NgDraw; prepare.py, followup.py).
 *
 * The SDL render pass, sampler and copy calls below this point go
 * through these wrappers:
 *   - CPU time of render pass begin/end, for the encoder split in [SPIKE];
 *   - discard.h: loads or samples of images whose store was discarded, and
 *     the frame-scratch depth/stencil proof;
 *   - SANDS_DRAW_LOG=1: the passes and draws of a slow frame;
 *   - SANDS_PROBE_DRAWS=<frames>: what each draw costs the GPU. */
#include "discard.h"

/* ---- SANDS_DRAW_LOG ------------------------------------------------------
 * The encoder records each frame's passes and draws (only while enabled).
 * When a frame took longer than SANDS_DRAW_LOG_MS (default 100) on the
 * encoder thread, from one frame start to the next, its record is printed,
 * at most once per SANDS_DRAW_LOG_GAP_MS (default 2000) and 64 times a run.
 * A GPU-bound frame shows its wait at acquisition, two or three frames after
 * the work that caused it; in a steady scene the record is representative.
 * Target ids are the low 32 bits of SDL texture handles, as in [GPUtime]
 * and [PASS] lines. */
enum { SANDS_DL_PASSES = 96, SANDS_DL_DRAWS = 1536 };
typedef struct {
    uint32_t color, depth, w, h, batch;
    int8_t load, store, zload, zstore, sload, sstore;
} SandsDlPass;
typedef struct {
    uint32_t pass, shader, composite, vs, ps, blend, src, dst, op, mask, depth, write, cmp, cull;
    uint32_t count, indices, samplers, tex[4];
    uint8_t full, post, host, ref, full_zs;
} SandsDlDraw;
static struct {
    int mode;                   /* -1 unread, 0 off, 1 on */
    double slow_ms, gap_ms;
    uint64_t frame, frame_start_ns, last_dump_ns;
    uint32_t dumps, batches, npass, ndraw, lost;
    SandsDlPass pass[SANDS_DL_PASSES];
    SandsDlDraw draw[SANDS_DL_DRAWS];
} s_dl = { .mode = -1 };

static int sands_drawlog_on(void)
{
    if (s_dl.mode < 0) {
        const char *e = getenv("SANDS_DRAW_LOG"), *ms = getenv("SANDS_DRAW_LOG_MS"), *gap = getenv("SANDS_DRAW_LOG_GAP_MS");
        s_dl.mode = e && *e && *e != '0';
        s_dl.slow_ms = ms && *ms ? atof(ms) : 100.0;
        s_dl.gap_ms = gap && *gap ? atof(gap) : 2000.0;
        if (s_dl.mode)
            fprintf(stderr, "[DRAWLOG] on: frames slower than %.0f ms, at most every %.0f ms\n",
                    s_dl.slow_ms, s_dl.gap_ms);
    }
    return s_dl.mode;
}

static uint32_t sands_dl_id(const void *p) { return (uint32_t)(uintptr_t)p; }

static void sands_drawlog_pass(const SDL_GPUColorTargetInfo *ct, Uint32 n, const SDL_GPUDepthStencilTargetInfo *ds)
{
    SandsDlPass *p;
    if (!s_dl.mode) return;
    if (s_dl.npass == SANDS_DL_PASSES) { s_dl.lost++; return; }
    p = &s_dl.pass[s_dl.npass++];
    memset(p, 0, sizeof *p);
    p->batch = s_dl.batches;
    p->load = p->store = p->zload = p->zstore = p->sload = p->sstore = -1;
    if (n && ct) { p->color = sands_dl_id(ct->texture); p->load = (int8_t)ct->load_op; p->store = (int8_t)ct->store_op; }
    if (ds && ds->texture) {
        p->depth = sands_dl_id(ds->texture);
        p->zload = (int8_t)ds->load_op; p->zstore = (int8_t)ds->store_op;
        p->sload = (int8_t)ds->stencil_load_op; p->sstore = (int8_t)ds->stencil_store_op;
    }
}

/* After the draw is encoded. ref: drawn with the reference pipeline. */
static void sands_drawlog_draw(const NgDraw *d, int ref, uint32_t samplers)
{
    SandsDlDraw *r;
    if (!s_dl.mode || !s_dl.npass) return;
    if (s_dl.ndraw == SANDS_DL_DRAWS) { s_dl.lost++; return; }
    if (!s_dl.pass[s_dl.npass - 1].w) {
        s_dl.pass[s_dl.npass - 1].w = (uint32_t)d->vp.w;
        s_dl.pass[s_dl.npass - 1].h = (uint32_t)d->vp.h;
    }
    r = &s_dl.draw[s_dl.ndraw++];
    r->pass = s_dl.npass - 1;
    r->shader = d->key.shader; r->composite = d->key.composite;
    r->vs = sands_dl_id(d->key.translated_vs); r->ps = d->key.sands_fast ? d->key.sands_fast : sands_dl_id(d->key.specialized_ps);
    r->blend = d->key.blend; r->src = d->key.src; r->dst = d->key.dst; r->op = d->key.op;
    r->mask = d->key.mask; r->depth = d->key.depth; r->write = d->key.write; r->cmp = d->key.cmp;
    r->cull = d->key.cull;
    r->count = d->count; r->indices = d->index_count;
    r->samplers = samplers;
    for (uint32_t k = 0; k < 4; k++)
        r->tex[k] = k < samplers ? sands_dl_id(d->textures[k].texture) : 0;
    r->full = d->sands_full_overwrite; r->post = d->sands_post_chain; r->host = d->sands_host != 0;
    r->full_zs = d->sands_full_zs; r->ref = (uint8_t)ref;
}

static void sands_drawlog_dump(double wall_ms)
{
    uint32_t i, k = 0, verts = 0;
    for (i = 0; i < s_dl.ndraw; i++) verts += s_dl.draw[i].indices ? s_dl.draw[i].indices : s_dl.draw[i].count;
    fprintf(stderr, "[DRAWLOG] frame=%llu wall=%.1f ms batches=%u passes=%u draws=%u verts=%u lost=%u\n",
            (unsigned long long)s_dl.frame, wall_ms, s_dl.batches, s_dl.npass, s_dl.ndraw, verts, s_dl.lost);
    for (i = 0; i < s_dl.npass; i++) {
        const SandsDlPass *p = &s_dl.pass[i];
        uint32_t n = 0, v = 0, full = 0, post = 0, blended = 0;
        for (uint32_t j = k; j < s_dl.ndraw && s_dl.draw[j].pass == i; j++) {
            n++; v += s_dl.draw[j].indices ? s_dl.draw[j].indices : s_dl.draw[j].count;
            full += s_dl.draw[j].full; post += s_dl.draw[j].post; blended += s_dl.draw[j].blend != 0;
        }
        /* Later passes of this frame that sample this pass's colour before
         * another pass writes it again: "-" means no reader in the frame. */
        char readers[96] = "-";
        size_t used = 0;
        for (uint32_t q = i + 1; p->color && q < s_dl.npass && used < sizeof readers - 8; q++) {
            int hit = 0;
            for (uint32_t j = 0; j < s_dl.ndraw && !hit; j++)
                if (s_dl.draw[j].pass == q)
                    for (int s = 0; s < 4; s++) hit |= s_dl.draw[j].tex[s] == p->color;
            if (hit) used += (size_t)snprintf(readers + used, sizeof readers - used, "%s%u", used ? "," : "", q + 1);
            if (s_dl.pass[q].color == p->color) break;
        }
        fprintf(stderr, "[DRAWLOG] p=%u b=%u %ux%u c=%x ops=%d/%d z=%x ops=%d/%d s=%d/%d draws=%u verts=%u blended=%u full=%u post=%u read_by=%s\n",
                i + 1, p->batch, p->w, p->h, p->color, p->load, p->store, p->depth, p->zload, p->zstore,
                p->sload, p->sstore, n, v, blended, full, post, readers);
        for (; k < s_dl.ndraw && s_dl.draw[k].pass == i; k++) {
            const SandsDlDraw *d = &s_dl.draw[k];
            fprintf(stderr, "[DRAWLOG]   d=%u sh=%u comp=%u vs=%x ps=%x blend=%u:%x/%x/%x mask=%x z=%u/%u/%x cull=%u"
                            " n=%u idx=%u tex=%u:%x%s%s%s%s%s\n",
                    k, d->shader, d->composite, d->vs, d->ps, d->blend, d->src, d->dst, d->op, d->mask,
                    d->depth, d->write, d->cmp, d->cull, d->count, d->indices, d->samplers, d->tex[0],
                    d->full ? " full" : "", d->full_zs ? " full_zs" : "", d->post ? " post" : "",
                    d->host ? " host" : "", d->ref ? " ref" : "");
        }
    }
}

/* At the start of each frame's first batch on the encoder. */
static void sands_probe_frame(void);
static void sands_drawlog_frame(uint64_t now_ns)
{
    if (!sands_drawlog_on()) return;
    sands_probe_frame();
    if (s_dl.frame_start_ns) {
        double wall = (now_ns - s_dl.frame_start_ns) / 1e6;
        if (wall >= s_dl.slow_ms && s_dl.dumps < 64 &&
            (!s_dl.last_dump_ns || (now_ns - s_dl.last_dump_ns) / 1e6 >= s_dl.gap_ms)) {
            s_dl.dumps++;
            s_dl.last_dump_ns = now_ns;
            sands_drawlog_dump(wall);
        }
    }
    s_dl.frame++;
    s_dl.frame_start_ns = now_ns;
    s_dl.batches = s_dl.npass = s_dl.ndraw = s_dl.lost = 0;
}

/* ---- SANDS_PROBE_DRAWS ---------------------------------------------------
 * In a scene that stands still: leaves out one draw after another, each for
 * this many frames, and says which. The numbers are the draw log's, which it
 * needs. SANDS_GPU_PASS_TIME=1 then shows what a frame saves without it. */
static struct { int frames, left; uint32_t at; } s_probe = { .frames = -1 };
static void sands_probe_frame(void)
{
    if (s_probe.frames < 0) {
        const char *e = getenv("SANDS_PROBE_DRAWS");
        s_probe.frames = e && *e && sands_drawlog_on() ? atoi(e) : 0;
        s_probe.at = UINT32_MAX;
        s_probe.left = s_probe.frames;
    }
    if (!s_probe.frames || --s_probe.left > 0) return;
    s_probe.left = s_probe.frames;
    s_probe.at = s_probe.at == UINT32_MAX ? 0 : s_probe.at + 1 < s_dl.ndraw ? s_probe.at + 1 : UINT32_MAX;
    fprintf(stderr, "[PROBE] without draw %d of %u\n", (int)s_probe.at, s_dl.ndraw);
}
static int sands_probe_skips(void) { return s_probe.frames > 0 && s_dl.ndraw == s_probe.at; }

/* ---- encoder split ----------------------------------------------------------
 * Uploads, vertex staging, render pass begin/end (SDL and driver, any
 * thread), the early submission and the present blit: per frame in [SPIKE]
 * (encx) and as five-second totals (sands_split_stats, encoder.inc). */
enum { SANDS_ENC_UPLOAD, SANDS_ENC_STAGE, SANDS_ENC_PASS, SANDS_ENC_EARLY, SANDS_ENC_BLIT };
static uint64_t s_split_ns[5];
static void sands_enc_time(int slot, uint64_t t0)
{
    static _Atomic uint64_t *const spike[] = {
        &s_spike.enc_upload_ns, &s_spike.enc_stage_ns, &s_spike.enc_pass_ns,
        &s_spike.enc_early_ns, &s_spike.enc_blit_ns };
    uint64_t ns = sands_mono_ns() - t0;
    sands_spike_add_ns(spike[slot], ns);
    __atomic_fetch_add(&s_split_ns[slot], ns, __ATOMIC_RELAXED);
}

/* ---- guest file reads ---------------------------------------------------- */
void sands_io_account(uint64_t ns, uint32_t bytes)
{
    sands_spike_add_ns(&s_spike.io_ns, ns);
    sands_spike_add_ns(&s_spike.io_bytes, bytes);
    sands_spike_inc(&s_spike.io_n);
}

/* ---- SDL call wrappers ----------------------------------------------------- */
static SDL_GPURenderPass *sands_begin_pass(SDL_GPUCommandBuffer *cmd, const SDL_GPUColorTargetInfo *ct,
                                           Uint32 n, const SDL_GPUDepthStencilTargetInfo *ds)
{
    uint64_t t0 = sands_mono_ns();
    SDL_GPURenderPass *pass;
    for (Uint32 i = 0; i < n; i++) sands_dt_color_pass(ct[i].texture, ct[i].load_op, ct[i].store_op);
    SDL_GPUDepthStencilTargetInfo repaired;
    if (ds && ds->texture) {
        if (sands_dt_zs_pass(ds->texture, ds->load_op, ds->stencil_load_op, ds->store_op, ds->stencil_store_op)) {
            /* Loading would read undefined depth: clear, this once. */
            float depth;
            uint8_t stencil;
            sands_dt_clear_values(ds->texture, &depth, &stencil);
            repaired = *ds;
            if (repaired.load_op == SDL_GPU_LOADOP_LOAD) {
                repaired.load_op = SDL_GPU_LOADOP_CLEAR;
                repaired.clear_depth = depth;
            }
            if (repaired.stencil_load_op == SDL_GPU_LOADOP_LOAD) {
                repaired.stencil_load_op = SDL_GPU_LOADOP_CLEAR;
                repaired.clear_stencil = stencil;
            }
            ds = &repaired;
        }
        sands_dt_cleared(ds->texture, ds->load_op == SDL_GPU_LOADOP_CLEAR ? &ds->clear_depth : NULL,
                         ds->stencil_load_op == SDL_GPU_LOADOP_CLEAR ? &ds->clear_stencil : NULL);
    }
    pass = SDL_BeginGPURenderPass(cmd, ct, n, ds);
    sands_drawlog_pass(ct, n, ds);
    sands_enc_time(SANDS_ENC_PASS, t0);
    return pass;
}

static void sands_end_pass(SDL_GPURenderPass *pass)
{
    uint64_t t0 = sands_mono_ns();
    SDL_EndGPURenderPass(pass);
    sands_enc_time(SANDS_ENC_PASS, t0);
}

static void sands_bind_samplers(SDL_GPURenderPass *pass, Uint32 first,
                                const SDL_GPUTextureSamplerBinding *b, Uint32 n)
{
    for (Uint32 i = 0; i < n; i++) sands_dt_sample(b[i].texture);
    SDL_BindGPUFragmentSamplers(pass, first, b, n);
}

static void sands_copy_texture(SDL_GPUCopyPass *copy, const SDL_GPUTextureLocation *from,
                               const SDL_GPUTextureLocation *to, Uint32 w, Uint32 h, Uint32 d, bool cycle)
{
    sands_dt_sample(from->texture);
    SDL_CopyGPUTextureToTexture(copy, from, to, w, h, d, cycle);
}

static void sands_draw(SDL_GPURenderPass *pass, Uint32 count, Uint32 instances, Uint32 first, Uint32 instance)
{
    if (!sands_probe_skips()) SDL_DrawGPUPrimitives(pass, count, instances, first, instance);
}

static void sands_draw_indexed(SDL_GPURenderPass *pass, Uint32 count, Uint32 instances, Uint32 first, Sint32 vertex, Uint32 instance)
{
    if (!sands_probe_skips()) SDL_DrawGPUIndexedPrimitives(pass, count, instances, first, vertex, instance);
}

#define SDL_DrawGPUPrimitives sands_draw
#define SDL_DrawGPUIndexedPrimitives sands_draw_indexed
#define SDL_BeginGPURenderPass sands_begin_pass
#define SDL_EndGPURenderPass sands_end_pass
#define SDL_BindGPUFragmentSamplers sands_bind_samplers
#define SDL_CopyGPUTextureToTexture sands_copy_texture
/* Releases forget the image in encoder.h's SDL_ReleaseGPUTexture. */

static void sands_followup_stats(uint32_t frames)
{
    static uint64_t violations, drops;
    if (frames && (s_dt.violations != violations || s_dt.scratch_drops != drops || s_dt.mode > 0))
        fprintf(stderr, "[SANDS] discarded stores: %llu loads/samples after discard; frame-scratch depth %s,"
                        " %.2f stores dropped per frame\n",
                (unsigned long long)(s_dt.violations - violations),
                s_dt.mode <= 0 ? "off" : s_dt.depth_violations ? "on (re-armed after violations)" : "on",
                (double)(s_dt.scratch_drops - drops) / frames);
    violations = s_dt.violations; drops = s_dt.scratch_drops;
}
