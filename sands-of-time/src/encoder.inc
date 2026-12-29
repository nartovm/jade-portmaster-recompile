/* The encoder thread (types in encoder.h). Included by the native renderer
 * right after ng_encode_batch, the former body of ng_flush_draws.
 *
 * On the first street the executor spent ~20% of its time encoding queued
 * draws (SDL and the Mali driver) while it could already be decoding the
 * next ones. Flushes the executor makes before a clear, before sampling a
 * target or changing a texture and when the queue is full go to this
 * thread, and so do the frame's end (snapshot and present) and texture
 * uploads; every other flush, and any flush with visibility events or
 * counting on, is encoded at once on the calling thread, as before.
 * SANDS_ASYNC_ENCODE=0 encodes all at once. */

enum { SANDS_SETS = 4 };   /* buffer sets: the executor runs up to three batches ahead */

static struct {
    SDL_Mutex *lock;
    SDL_Condition *cond;
    SDL_Thread *thread;
    SDL_AtomicInt busy;   /* batches posted and not encoded yet */
    int queue[SANDS_SETS], head, count;   /* posted batches, oldest first */
    int pending[SANDS_SETS];              /* this set's batch is not encoded yet */
    int mode;             /* -1 not read yet, 0 off, 1 on */
    int cur;              /* the buffer set the executor fills */
    struct {
        NgDraw *queued;
        uint8_t *vertices, *indices, *res_upload;
        float (*cpool)[NV2A_VSH_CONSTANTS][4];
        uint32_t (*ppool)[NV2A_VSH_SLOTS][4];
        HwPsConst *pcpool;
        uint32_t res_upload_cap;
        SandsUpload *uploads;   /* texture uploads for this set's batch */
        uint32_t nuploads, upload_cap;
    } set[SANDS_SETS];
    NgBatch batch[SANDS_SETS];
    uint64_t async_flushes, sync_flushes, async_presents, queued_uploads, upload_bytes;
    uint64_t acquire_ns, submit_ns, encode_ns;   /* encoder thread time in these */
    /* Frame-end work for the next batch (sands_compose_async, sands_present_async). */
    SDL_GPUTexture *op_copy_from, *op_copy_to, *op_present, *op_meter;
    SDL_GPUTexture *pending_front; /* executor only, until presentation or next surface access */
    uint64_t direct_presents;
    uint64_t segment_hits; /* resident draws whose vertices this segment already checked */
    uint32_t op_w, op_h;
    int op_vis_kick;
    int mode_ok;          /* present mode the executor last presented with, -1 none */
    int async_vis;        /* SANDS_ASYNC_VIS, -1 before reading */
    int flipping;         /* ng_flip is composing: the title ended a frame */
    int op_frame_end, next_frame_start;
    int op_late;          /* the picture has the screen's size */
} s_enc = { .mode = -1, .mode_ok = -1, .async_vis = -1 };

/* SDL's wait accounting (toolchain/gpu-trace.py). Weak: an older library
 * without it leaves the [SPIKE] field at "vk=-". */
extern int SDLCALL RESOT_GetSandsVulkanStats(Uint64 *out, int count) __attribute__((weak));
static int sands_vk_stats(uint64_t *out, int count)
{
    return RESOT_GetSandsVulkanStats ? RESOT_GetSandsVulkanStats((Uint64 *)out, count) : 0;
}
static __thread int s_enc_self;

static int sands_async_vis(void)
{
    if (s_enc.async_vis < 0) {
        const char *e = getenv("SANDS_ASYNC_VIS");
        s_enc.async_vis = !(e && *e == '0');
        fprintf(stderr, "[SANDS] async encoding with visibility queries: %s\n",
                s_enc.async_vis ? "on" : "off");
    }
    return s_enc.async_vis;
}

static int sands_encoder_is_self(void) { return s_enc_self; }
static int sands_encoder_busy(void) { return SDL_GetAtomicInt(&s_enc.busy) != 0; }
static void sands_flush(int async);
static void sands_vis_kick_async(void) { s_enc.op_vis_kick = 1; sands_flush(1); }

/* Wait until every posted batch is encoded. Any thread but the encoder. */
static void ng_join(void)
{
    Uint64 t0;
    if (s_enc_self || !SDL_GetAtomicInt(&s_enc.busy)) return;
    t0 = SDL_GetTicksNS();
    SDL_LockMutex(s_enc.lock);
    while (SDL_GetAtomicInt(&s_enc.busy)) SDL_WaitCondition(s_enc.cond, s_enc.lock);
    SDL_UnlockMutex(s_enc.lock);
    sands_spike_add_ns(&s_spike.join_ns, SDL_GetTicksNS() - t0);
}

/* Wait until buffer set k is no longer named by a posted batch. */
static void sands_wait_set(int k)
{
    if (!s_enc.lock) return;
    SDL_LockMutex(s_enc.lock);
    while (s_enc.pending[k]) SDL_WaitCondition(s_enc.cond, s_enc.lock);
    SDL_UnlockMutex(s_enc.lock);
}

#include "roompack.inc"

/* Texture uploads in queue order. The executor used to wait for the encoder
 * before each one (~17 ms a frame on the first street, mostly the texture
 * cache cycling a changed texture); now it transfers pixel ownership,
 * and the upload is recorded before the draws of the next batch, which is
 * where the executor recorded it relative to queued draws. Whatever records
 * into the command buffer on the executor first records the waiting uploads
 * (ng_cmd, ng_submit_encoded, releasing a texture). */
static void sands_run_uploads(SandsUpload *u, uint32_t n)
{
    for (uint32_t i = 0; i < n; i++) {
#if RESOT_RUNTIME_RETAIL
        if (s_pack_on && u[i].pixels) {
            uint32_t used = n-i >= 4 ? sands_pack_batch(u+i, n-i) : 0;
            if (used) { i += used-1; continue; }
            sands_pack_wait(&s_pack, u[i].pixels);
        }
#endif
        ng_upload_now(u[i].image, u[i].pixels, u[i].w, u[i].h, u[i].layers, u[i].mips, u[i].cycle, u[i].bpp);
        free(u[i].pixels);
        u[i].pixels = NULL;
    }
}

/* The executor's uploads, recorded now; after ng_join. */
static void sands_uploads_now(void)
{
    uint32_t n;
    if (s_enc_self) return;
    n = s_enc.set[s_enc.cur].nuploads;
    if (!n) return;
    s_enc.set[s_enc.cur].nuploads = 0;   /* before ng_upload_now's own ng_cmd */
    sands_run_uploads(s_enc.set[s_enc.cur].uploads, n);
}

static int sands_encoder_ready(void);
static void sands_upload_owned(SDL_GPUTexture *image, uint32_t *pixels, uint32_t w,
                               uint32_t h, uint32_t layers, int mips, int cycle, uint32_t bpp)
{
    size_t bytes = (size_t)w * h * layers * bpp;
    SandsUpload *u;
    if (s_enc_self || !sands_encoder_ready()) {
        ng_upload_now(image, pixels, w, h, layers, mips, cycle, bpp);
        free(pixels);
        return;
    }
    if (s_enc.set[s_enc.cur].nuploads == s_enc.set[s_enc.cur].upload_cap) {
        uint32_t cap = s_enc.set[s_enc.cur].upload_cap ? s_enc.set[s_enc.cur].upload_cap * 2 : 16;
        u = (SandsUpload *)realloc(s_enc.set[s_enc.cur].uploads, cap * sizeof *u);
        if (!u) ng_fail("texture upload queue");
        s_enc.set[s_enc.cur].uploads = u;
        s_enc.set[s_enc.cur].upload_cap = cap;
    }
    u = &s_enc.set[s_enc.cur].uploads[s_enc.set[s_enc.cur].nuploads];
    u->pixels = pixels;
    u->bpp = bpp;
    u->image = image; u->w = w; u->h = h; u->layers = layers; u->mips = mips; u->cycle = cycle;
    s_enc.set[s_enc.cur].nuploads++;
    s_enc.queued_uploads++;
    s_enc.upload_bytes += bytes;
}

/* White textures, overlay and counters lend their storage only for this call. */
static void ng_upload_cycle(SDL_GPUTexture *image, const uint32_t *pixels,
                            uint32_t w, uint32_t h, uint32_t layers, int mips, int cycle)
{
    if (s_enc_self || !sands_encoder_ready()) {
        ng_upload_now(image, pixels, w, h, layers, mips, cycle, 4);
        return;
    }
    size_t bytes = (size_t)w * h * layers * 4;
    uint32_t *copy = (uint32_t *)malloc(bytes);
    if (!copy) ng_fail("texture upload copy");
    memcpy(copy, pixels, bytes);
    sands_upload_owned(image, copy, w, h, layers, mips, cycle, 4);
}

/* A batch: its uploads, its draws, its frame-end work. */
static void sands_batch_post(NgBatch *b);
static void sands_encode(NgBatch *b)
{
    uint64_t t0 = sands_mono_ns();
    s_late.encoding = 1;
    sands_late_before(b);
    if (b->frame_start) {
        b->frame_start = 0;
        sands_dt_frame_end();
        sands_drawlog_frame(t0);
    }
    if (b->nuploads) {
        sands_run_uploads(b->uploads, b->nuploads);
        b->nuploads = 0;
        sands_enc_time(SANDS_ENC_UPLOAD, t0);
    }
    ng_encode_batch(b);
    sands_batch_post(b);
    s_late.encoding = 0;
}

/* The frame's rendering goes to the GPU before the wait for a swapchain
 * image, in a command buffer of its own; acquiring, the blit and the present
 * follow in a second one. With both in one buffer the GPU sat idle while the
 * encoder waited for an image (8-29 ms a frame at 640x480): it was busy
 * about 60 % of the time on the first street. SANDS_EARLY_SUBMIT=0 keeps
 * them together. */
static int sands_early_submit(void)
{
    static int on = -1;
    if (on < 0) {
        const char *e = getenv("SANDS_EARLY_SUBMIT");
        /* Always submit the frame before waiting on VSync swapchain acquire so
         * the GPU renders during the VSync wait instead of stalling 150-200 ms. */
        on = !(e && *e == '0');
        fprintf(stderr, "[SANDS] frame submitted %s the swapchain image\n", on ? "before acquiring" : "with");
    }
    return on;
}

/* The frame-end work a batch carries, after its draws. */
static void sands_batch_post(NgBatch *b)
{
    if (b->copy_from) {
        SDL_GPUTextureLocation from = {0}, to = {0};
        SDL_GPUCopyPass *copy;
        from.texture = b->copy_from; to.texture = b->copy_to;
        copy = SDL_BeginGPUCopyPass(ng_cmd());
        if (!copy) ng_fail("frame snapshot");
        SDL_CopyGPUTextureToTexture(copy, &from, &to, b->copy_w, b->copy_h, 1, true);
        SDL_EndGPUCopyPass(copy);
        b->copy_from = NULL;
    }
    if (b->present_from) {
        SDL_GPUTexture *swap = NULL;
        Uint32 w, h;
        Uint64 t0, t1;
        if (sands_early_submit()) {   /* the frame renders while we wait for an image */
            uint64_t early = sands_mono_ns();
            ng_submit_encoded();
            sands_enc_time(SANDS_ENC_EARLY, early);
        }
        t0 = SDL_GetTicksNS();
        if (!SDL_WaitAndAcquireGPUSwapchainTexture(ng_cmd(), s_ng.window, &swap, &w, &h)) ng_fail("acquire swapchain");
        t1 = SDL_GetTicksNS();
        s_enc.acquire_ns += t1 - t0;
        sands_spike_add_ns(&s_spike.enc_acquire_ns, t1 - t0);
        if (swap) {
            /* The full-viewport triangle covers every swapchain pixel: no
             * clear needed before it (load DONT_CARE, sands_blit clear=2). */
            SDL_GPUViewport vp = {0, 0, (float)w, (float)h, 0, 1};
            uint64_t blit = sands_mono_ns();
            SDL_GPUTextureFormat format = SDL_GetGPUSwapchainTextureFormat(s_ng.device, s_ng.window);
            if (!sands_late_present(b->present_from, swap, format, w, h, b->present_meter))
                sands_blit(b->present_meter, swap, format,
                           b->present_from, &vp, NULL, 1, 15, NULL, sands_tile_opt_enabled() ? 2 : 1);
            sands_enc_time(SANDS_ENC_BLIT, blit);
        }
        t0 = SDL_GetTicksNS();
        ng_submit_encoded();
        t1 = SDL_GetTicksNS();
        s_enc.submit_ns += t1 - t0;
        sands_spike_add_ns(&s_spike.enc_submit_ns, t1 - t0);
        s_ng.last_query_submit = SDL_GetPerformanceCounter();
        b->present_from = NULL;
        b->vis_kick = 0;
    } else if (b->vis_kick) {
        if (s_ng_visibility.pending) {
            Uint64 t0 = SDL_GetTicksNS();
            ng_submit_encoded();
            Uint64 dt = SDL_GetTicksNS() - t0;
            s_enc.submit_ns += dt;
            sands_spike_add_ns(&s_spike.enc_submit_ns, dt);
        }
        b->vis_kick = 0;
    }
}

static int SDLCALL sands_encoder_main(void *unused)
{
    (void)unused;
    s_enc_self = 1;
    SDL_LockMutex(s_enc.lock);
    for (;;) {
        int k;
        while (!s_enc.count) SDL_WaitCondition(s_enc.cond, s_enc.lock);
        k = s_enc.queue[s_enc.head];
        SDL_UnlockMutex(s_enc.lock);
        Uint64 t0 = SDL_GetTicksNS();
        sands_encode(&s_enc.batch[k]);
        if (sands_async_vis()) ng_visibility_poll();
        Uint64 dt = SDL_GetTicksNS() - t0;
        s_enc.encode_ns += dt;
        sands_spike_add_ns(&s_spike.enc_encode_ns, dt);
        SDL_LockMutex(s_enc.lock);
        s_enc.head = (s_enc.head + 1) % SANDS_SETS;
        s_enc.count--;
        s_enc.pending[k] = 0;
        SDL_AddAtomicInt(&s_enc.busy, -1);   /* after every write the batch made */
        SDL_BroadcastCondition(s_enc.cond);
    }
    return 0;
}

static int sands_encoder_ready(void)
{
    if (s_enc.mode < 0) {
        const char *e = getenv("SANDS_ASYNC_ENCODE");
        s_enc.mode = !(e && *e == '0');
        fprintf(stderr, "[SANDS] draw encoding: %s\n", s_enc.mode ? "encoder thread" : "executor");
        s_spike.vk_stats = sands_vk_stats;
        fprintf(stderr, "[SANDS] Vulkan wait accounting: %s\n", RESOT_GetSandsVulkanStats ? "on" : "not in this libSDL3");
    }
    if (s_enc.mode && !s_enc.thread) {
        s_enc.lock = SDL_CreateMutex();
        s_enc.cond = SDL_CreateCondition();
        if (s_enc.lock && s_enc.cond)
            s_enc.thread = SDL_CreateThread(sands_encoder_main, "sands-encode", NULL);
        if (!s_enc.thread) {
            fprintf(stderr, "[SANDS] no encoder thread (%s): encoding on the executor\n", SDL_GetError());
            s_enc.mode = 0;
        }
    }
    return s_enc.mode;
}

/* Clears waiting for a target that this batch draws to move into the batch:
 * its first pass on that target loads them (ng_take_clears_batch). */
static void sands_batch_clears(NgBatch *b)
{
    SDL_GPUTexture *used[SANDS_BATCH_CLEARS];
    uint32_t n = 0, i, j, k;
    b->nclears = 0;
    for (i = 0; i < b->queued_count; i++) {
        SDL_GPUTexture *t[2] = {b->queued[i].color, b->queued[i].depth};
        for (k = 0; k < 2; k++) {
            if (!t[k]) continue;
            for (j = 0; j < n && used[j] != t[k]; j++) {}
            if (j == n && n < SANDS_BATCH_CLEARS) used[n++] = t[k];
        }
    }
    for (i = 0; i < HW_MAX_SURFACES; i++) {
        NgSurface *s = &s_ng.surfaces[i];
        if (!s->color || !s->clear_pending) continue;
        for (j = 0; j < n && used[j] != s->color; j++) {}
        if (j == n) continue;
        b->clears[b->nclears] = (SandsClear){ .texture = s->color, .color = s->clear_color };
        b->nclears++;
        s->clear_pending = 0;
    }
    for (i = 0; i < HW_MAX_DEPTHS; i++) {
        NgDepth *d = &s_ng.depths[i];
        if (!d->image || !d->clear_mask) continue;
        for (j = 0; j < n && used[j] != d->image; j++) {}
        if (j == n) continue;
        b->clears[b->nclears] = (SandsClear){ .texture = d->image, .depth = 1, .mask = d->clear_mask,
                                              .clear_depth = d->clear_depth, .clear_stencil = d->clear_stencil };
        b->nclears++;
        d->clear_mask = 0;
    }
}

/* ng_take_clears over the batch's own clears: the first pass on a target
 * loads its clear. */
static void ng_take_clears_batch(NgBatch *b, SDL_GPUColorTargetInfo *ct, SDL_GPUDepthStencilTargetInfo *ds)
{
    for (uint32_t i = 0; i < b->nclears; i++) {
        SandsClear *c = &b->clears[i];
        if (c->used) continue;
        if (!c->depth && c->texture == ct->texture) {
            ct->load_op = SDL_GPU_LOADOP_CLEAR; ct->clear_color = c->color;
            c->used = 1;
        } else if (c->depth && ds->texture && c->texture == ds->texture) {
            ds->clear_depth = c->clear_depth; ds->clear_stencil = c->clear_stencil;
            if (c->mask & 1) ds->load_op = SDL_GPU_LOADOP_CLEAR;
            if (c->mask & 2) ds->stencil_load_op = SDL_GPU_LOADOP_CLEAR;
            c->used = 1;
        }
    }
}

/* A clear whose target got no pass (every draw on it was skipped) still
 * comes before anything the executor records later. */
static void sands_batch_leftover_clears(NgBatch *b)
{
    for (uint32_t i = 0; i < b->nclears; i++) {
        SandsClear *c = &b->clears[i];
        SDL_GPURenderPass *pass;
        if (c->used) continue;
        c->used = 1;
        if (!c->depth) {
            SDL_GPUColorTargetInfo target = {0};
            target.texture = c->texture; target.load_op = SDL_GPU_LOADOP_CLEAR;
            target.store_op = SDL_GPU_STOREOP_STORE; target.clear_color = c->color;
            pass = SDL_BeginGPURenderPass(ng_cmd(), &target, 1, NULL);
        } else {
            SDL_GPUDepthStencilTargetInfo ds = {0};
            ds.texture = c->texture; ds.clear_depth = c->clear_depth; ds.clear_stencil = c->clear_stencil;
            ds.load_op = (c->mask & 1) ? SDL_GPU_LOADOP_CLEAR : SDL_GPU_LOADOP_LOAD;
            ds.stencil_load_op = (c->mask & 2) ? SDL_GPU_LOADOP_CLEAR : SDL_GPU_LOADOP_LOAD;
            ds.store_op = ds.stencil_store_op = SDL_GPU_STOREOP_STORE;
            pass = SDL_BeginGPURenderPass(ng_cmd(), NULL, 0, &ds);
        }
        if (!pass) ng_fail("batch clear");
        SDL_EndGPURenderPass(pass);
        s_ng.stat_passes++;
    }
}

/* The processor writes a buffer of vertices or indices itself: SDL's
 * RESOT_MapVulkanBuffer (sdl-map-buffer.patch). The two share their memory on
 * this console, so the way over a transfer buffer copied every vertex of a
 * frame once more, on the GPU: 1 to 2 ms a frame. `fresh`: the writes start
 * at the buffer's beginning again, which a frame in flight may still read.
 * NULL: not with this SDL or GPU; the caller uploads. SANDS_MAP_BUFFERS=0. */
static uint8_t *sands_map_buffer(SDL_GPUBuffer *buffer, int fresh)
{
    static void *(SDLCALL *map)(SDL_GPUDevice *, SDL_GPUBuffer *, bool);
    static int on = -1;
    if (on < 0) {
        const char *e = getenv("SANDS_MAP_BUFFERS");
        map = (void *(SDLCALL *)(SDL_GPUDevice *, SDL_GPUBuffer *, bool))dlsym(RTLD_DEFAULT, "RESOT_MapVulkanBuffer");
        on = !(e && *e == '0') && map && s_ng.active != 12 && !strcmp(SDL_GetGPUDeviceDriver(s_ng.device), "vulkan") &&
             map(s_ng.device, buffer, false);
        fprintf(stderr, "[SANDS] vertices %s\n", on ? "written where the GPU reads them" : "uploaded");
    }
    return on ? map(s_ng.device, buffer, fresh != 0) : NULL;
}

/* The batch's own vertices and indices into the ring, at the places it has. */
static int sands_ring_write(const NgBatch *b)
{
    uint8_t *vertices = b->queued_bytes ? sands_map_buffer(s_ng.vertices, !b->vertex_offset) : NULL;
    uint8_t *indices = b->queued_index_bytes ? sands_map_buffer(s_ng.indices, !b->index_offset) : NULL;
    if ((b->queued_bytes && !vertices) || (b->queued_index_bytes && !indices)) return 0;
    if (vertices) memcpy(vertices + b->vertex_offset, b->queued_vertices, b->queued_bytes);
    if (indices) memcpy(indices + b->index_offset, b->queued_indices, b->queued_index_bytes);
    return 1;
}

/* The same for the staged meshes that stay. */
static int sands_resident_write(const NgBatch *b)
{
    for (uint32_t i = 0; i < b->res_upload_count; i++) {
        const NgResidentUpload *u = &b->res_uploads[i];
        uint8_t *vertices = sands_map_buffer(s_ng.res_vertices, !u->vertex_offset), *indices;
        if (!vertices) return 0;
        indices = sands_map_buffer(s_ng.res_indices, !u->index_offset);
        if (!indices) return 0;
        memcpy(vertices + u->vertex_offset, b->res_upload + u->staged, u->vertex_bytes);
        memcpy(indices + u->index_offset, b->res_upload + u->staged + u->vertex_bytes, u->index_bytes);
    }
    return 1;
}

/* ng_resident_flush over the batch's staged uploads. */
static void ng_resident_flush_batch(NgBatch *b)
{
    SDL_GPUCopyPass *copy;
    SDL_GPUTransferBuffer *transfer;
    int is_temp = 0;
    uint8_t *mapped;
    if (!b->res_upload_count || sands_resident_write(b)) return;
    if (sands_xfer_classes_enabled()) {
        transfer = sands_xfer_acquire(b->res_upload_bytes, "resident transfer bucket", &is_temp);
    } else {
        if (b->res_upload_bytes > s_ng.res_transfer_size) {
            SDL_GPUTransferBufferCreateInfo ti = {SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD, s_ng.res_transfer_size, 0};
            while (ti.size < b->res_upload_bytes) ti.size *= 2;
            transfer = SDL_CreateGPUTransferBuffer(s_ng.device, &ti);
            if (!transfer) ng_fail("grow resident staging");
            SDL_ReleaseGPUTransferBuffer(s_ng.device, s_ng.res_transfer);
            s_ng.res_transfer = transfer; s_ng.res_transfer_size = ti.size;
        }
        transfer = s_ng.res_transfer;
    }
    mapped = (uint8_t *)SDL_MapGPUTransferBuffer(s_ng.device, transfer, true);
    if (!mapped) ng_fail("resident transfer mapping");
    memcpy(mapped, b->res_upload, b->res_upload_bytes);
    SDL_UnmapGPUTransferBuffer(s_ng.device, transfer);
    copy = SDL_BeginGPUCopyPass(ng_cmd());
    for (uint32_t i = 0; i < b->res_upload_count; i++) {
        const NgResidentUpload *u = &b->res_uploads[i];
        SDL_GPUTransferBufferLocation src = {transfer, u->staged};
        SDL_GPUBufferRegion dst = {s_ng.res_vertices, u->vertex_offset, u->vertex_bytes};
        /* Only offset 0 can be read by a frame in flight (see ng_resident_reserve). */
        SDL_UploadToGPUBuffer(copy, &src, &dst, u->vertex_offset == 0);
        src.offset = u->staged + u->vertex_bytes;
        dst.buffer = s_ng.res_indices; dst.offset = u->index_offset; dst.size = u->index_bytes;
        SDL_UploadToGPUBuffer(copy, &src, &dst, u->index_offset == 0);
    }
    SDL_EndGPUCopyPass(copy);
    if (is_temp) SDL_ReleaseGPUTransferBuffer(s_ng.device, transfer);
}

#include "queued.h"
static SandsQueued s_queued;            /* executor thread */

/* The queue as one batch; the executor continues in the next buffer set
 * (waiting for it to be free), with the ring positions and counts the flush
 * used to leave behind. */
static NgBatch *sands_handoff(void)
{
    int k = s_enc.cur;
    NgBatch *b = &s_enc.batch[k];
    s_enc.set[k].queued = s_ng.queued;
    s_enc.set[k].vertices = s_ng.queued_vertices;
    s_enc.set[k].indices = s_ng.queued_indices;
    s_enc.set[k].cpool = s_ng.cpool;
    s_enc.set[k].ppool = s_ng.ppool;
    s_enc.set[k].pcpool = s_ng.pcpool;
    s_enc.set[k].res_upload = s_ng.res_upload;
    s_enc.set[k].res_upload_cap = s_ng.res_upload_cap;
    b->queued = s_ng.queued;
    b->queued_vertices = s_ng.queued_vertices;
    b->queued_indices = s_ng.queued_indices;
    b->cpool = s_ng.cpool;
    b->ppool = s_ng.ppool;
    b->queued_count = s_ng.queued_count;
    b->queued_bytes = s_ng.queued_bytes;
    b->queued_index_bytes = s_ng.queued_index_bytes;
    /* As the flush aligned it: every vertex pitch divides HwVertex's 128 bytes. */
    b->vertex_offset = (s_ng.vertex_offset + sizeof(HwVertex) - 1) & ~(uint32_t)(sizeof(HwVertex) - 1);
    b->index_offset = s_ng.index_offset;
    b->vis_event_count = s_ng.vis_event_count;
    memcpy(b->vis_events, s_ng.vis_events, s_ng.vis_event_count * sizeof b->vis_events[0]);
    b->res_upload = s_ng.res_upload;
    b->res_upload_bytes = s_ng.res_upload_bytes;
    b->res_upload_count = s_ng.res_upload_count;
    memcpy(b->res_uploads, s_ng.res_uploads, s_ng.res_upload_count * sizeof b->res_uploads[0]);
    sands_batch_clears(b);
    b->copy_from = s_enc.op_copy_from; b->copy_to = s_enc.op_copy_to;
    b->copy_w = s_enc.op_w; b->copy_h = s_enc.op_h;
    b->present_from = s_enc.op_present; b->present_meter = s_enc.op_meter;
    b->vis_kick = s_enc.op_vis_kick;
    s_enc.op_copy_from = s_enc.op_copy_to = s_enc.op_present = s_enc.op_meter = NULL;
    s_enc.op_vis_kick = 0;
    b->frame_end = s_enc.op_frame_end;
    b->late_front = s_enc.op_frame_end && s_enc.op_late ? s_enc.pending_front : NULL;
    b->frame_start = s_enc.next_frame_start;
    s_enc.op_frame_end = s_enc.next_frame_start = 0;
    sands_hid_handoff(b);
    b->uploads = s_enc.set[k].uploads;
    b->nuploads = s_enc.set[k].nuploads;
    s_enc.set[k].nuploads = 0;

    s_ng.vertex_offset = b->vertex_offset + b->queued_bytes;
    s_ng.index_offset = b->index_offset + b->queued_index_bytes;
    s_ng.queued_count = s_ng.queued_bytes = s_ng.queued_index_bytes = 0;
    sands_queued_reset(&s_queued);
    s_ng.ccount = s_ng.pcount = s_ng.pccount = 0;
    s_ng.vis_event_count = 0;
    s_ng.res_upload_count = s_ng.res_upload_bytes = 0;

    k = (k + 1) % SANDS_SETS;
    s_enc.cur = k;
    sands_wait_set(k);
    if (!s_enc.set[k].queued) {
        s_enc.set[k].vertices = (uint8_t *)malloc(HW_VB_BYTES);
        s_enc.set[k].indices = (uint8_t *)malloc(HW_IB_BYTES);
        s_enc.set[k].queued = (NgDraw *)calloc(NG_DRAW_QUEUE, sizeof(NgDraw));
        s_enc.set[k].cpool = calloc(NG_DRAW_QUEUE, sizeof *s_ng.cpool);
        s_enc.set[k].ppool = calloc(NG_DRAW_QUEUE, sizeof *s_ng.ppool);
        s_enc.set[k].pcpool = calloc(NG_PC_POOL, sizeof *s_ng.pcpool);
        if (!s_enc.set[k].vertices || !s_enc.set[k].indices || !s_enc.set[k].queued ||
            !s_enc.set[k].cpool || !s_enc.set[k].ppool || !s_enc.set[k].pcpool)
            ng_fail("second draw queue allocation");
    }
    s_ng.queued = s_enc.set[k].queued;
    s_ng.queued_vertices = s_enc.set[k].vertices;
    s_ng.queued_indices = s_enc.set[k].indices;
    s_ng.cpool = s_enc.set[k].cpool;
    s_ng.ppool = s_enc.set[k].ppool;
    s_ng.pcpool = s_enc.set[k].pcpool;
    s_ng.res_upload = s_enc.set[k].res_upload;
    s_ng.res_upload_cap = s_enc.set[k].res_upload_cap;
    return b;
}

static void sands_flush(int async)
{
    NgBatch *b;
    int av = sands_async_vis();
    int ops = s_enc.op_copy_from || s_enc.op_present || s_enc.op_vis_kick;
    /* Visibility stays synchronous unless SANDS_ASYNC_VIS=1 moves ownership
     * of s_ng_visibility exclusively onto the encoder thread. */
    async = async && (av || (!s_ng.vis_event_count && !s_ng_visibility.enabled)) && sands_encoder_ready();
    if (!s_ng.queued_count && !(async && (ops || (av && s_ng.vis_event_count)))) {
        /* No draws: everything earlier is already queued in order, so only
         * events and frame-end work need the encoder done; events apply now. */
        if (!s_ng.vis_event_count && !ops) return;
        ng_join();
        for (uint32_t i = 0; i < s_ng.vis_event_count; i++)
            ng_visibility_apply(s_ng.vis_events[i].method, s_ng.vis_events[i].value, s_ng.vis_events[i].stamp);
        s_ng.vis_event_count = 0;
        if (ops) {
            sands_uploads_now();
            static NgBatch only;
            only.copy_from = s_enc.op_copy_from; only.copy_to = s_enc.op_copy_to;
            only.copy_w = s_enc.op_w; only.copy_h = s_enc.op_h;
            only.present_from = s_enc.op_present; only.present_meter = s_enc.op_meter;
            only.vis_kick = s_enc.op_vis_kick;
            s_enc.op_copy_from = s_enc.op_copy_to = s_enc.op_present = s_enc.op_meter = NULL;
            s_enc.op_vis_kick = 0;
            s_late.encoding = 1;
            sands_late_before(&only);
            sands_batch_post(&only);
            s_late.encoding = 0;
        }
        return;
    }
    if (!async) ng_join();
    b = sands_handoff();
    if (async) {
        int k = (int)(b - s_enc.batch);
        s_enc.async_flushes++;
        sands_spike_inc(&s_spike.async_fl);
        SDL_LockMutex(s_enc.lock);
        s_enc.pending[k] = 1;
        s_enc.queue[(s_enc.head + s_enc.count) % SANDS_SETS] = k;
        s_enc.count++;
        SDL_AddAtomicInt(&s_enc.busy, 1);
        SDL_BroadcastCondition(s_enc.cond);
        SDL_UnlockMutex(s_enc.lock);
    } else {
        s_enc.sync_flushes++;
        sands_spike_inc(&s_spike.sync_fl);
        sands_encode(b);
    }
}

/* The executor can present the front texture itself until the next render
 * target request. Every guest draw, clear, eviction and scale reset goes
 * through ng_surface. Preserve the snapshot before even its cache hit.
 * Synchronous presentation and a second compose also require the copy.
 * The queue keeps the original draw -> copy/present -> next write order. */
static void sands_snapshot_before_write(void)
{
    if (!s_enc.pending_front) return;
    s_enc.op_copy_from = s_enc.pending_front;
    s_enc.op_copy_to = s_ng.composed;
    s_enc.pending_front = NULL;
    sands_flush(1);
}

static SDL_GPUTexture *sands_present_source(void)
{
    SDL_GPUTexture *front = s_enc.pending_front;
    if (!front) return s_ng.composed;
    s_enc.pending_front = NULL;
    ++s_enc.direct_presents;
    return front;
}

/* ng_compose's exact snapshot (RESOT_LINUX) as frame-end work of the queue,
 * so that the executor goes on with the next frame. Anything unusual (no
 * front image, its clear waiting with no queued draw on it, a new snapshot
 * size, an overlay or the debug panel, visibility) takes the original path. */
static int sands_compose_async(void)
{
#if defined(RESOT_LINUX)
    const uint32_t *px;
    uint32_t ow, oh, orct[4], oserial, fw, fh;
    int cw = 0, ch = 0;
    NgSurface *f = s_ng.front;
    /* A waiting clear of the front image is fine when a queued draw renders
     * to it: that draw's pass loads the clear, before the snapshot. */
    if (!f || (f->clear_pending && !sands_queue_renders_to(f->color)) ||
        (!sands_async_vis() && (s_ng.vis_event_count || s_ng_visibility.enabled)) || !sands_encoder_ready()) return 0;
    SDL_GetWindowSizeInPixels(s_ng.window, &cw, &ch);
    if (cw < 16 || ch < 16) return 0;
    fw = ng_px(f->w, f->sc); fh = ng_py(f->h, f->sc);
    if (fw > (uint32_t)cw || fh > (uint32_t)ch || llabs((int64_t)fw * ch - (int64_t)fh * cw) > cw) return 0;
    if (xbox_FramebufferOverlayGet(&px, &ow, &oh, orct, &oserial) || xbox_FramebufferDebugPanelGet(&px, &ow, &oh)) return 0;
    if (!s_ng.composed || s_ng.compose_w != fw || s_ng.compose_h != fh) return 0;
    static int direct = -1;
    if (direct < 0) {
        const char *e = getenv("SANDS_DIRECT_PRESENT");
        direct = !(e && *e == '0');
    }
    s_enc.op_w = fw; s_enc.op_h = fh;
    s_enc.op_late = fw == (uint32_t)cw && fh == (uint32_t)ch;
    if (direct && s_ng.active == 100) {
        s_enc.pending_front = f->color;
    } else {
        s_enc.op_copy_from = f->color;
        s_enc.op_copy_to = s_ng.composed;
    }
    /* From ng_flip the batch this flush posts is the frame's last:
     * frame-scratch depth may drop its final store there; the next batch
     * starts a frame. The idle repaint (nv2a_hw_idle_present, 100 ms without
     * a flip) composes in the middle of a slow frame: its depth is still
     * needed, and the frame goes on. */
    s_enc.op_frame_end = s_enc.flipping;
    sands_flush(1);
    s_enc.op_frame_end = 0;
    if (s_enc.flipping) s_enc.next_frame_start = 1;
    s_ng.movie_log = 0; s_ng.movie_composes = 0;
    s_hw.pending_present = 1;
    return 1;
#else
    return 0;
#endif
}

/* ng_present's acquisition, blit and submission as frame-end work of the
 * queue, once the executor has presented in this mode (s_enc.mode_ok). */
static int sands_present_async(int requested)
{
#if defined(RESOT_LINUX)
    extern unsigned resot_android_resume_generation(void);
    if (requested != s_enc.mode_ok || s_ng.present_mode < 0 || s_ng.active == 12 ||
        (!sands_async_vis() && (s_ng_visibility.pending || s_ng_visibility.enabled || s_ng.vis_event_count)) ||
        !sands_encoder_ready())
        return 0;
    if (resot_android_resume_generation() != s_ng.resume_generation) return 0;
    if (SDL_GetWindowFlags(s_ng.window) & SDL_WINDOW_MINIMIZED) return 0;
    s_enc.op_meter = sands_update_meter();   /* its upload goes with this batch */
    s_enc.op_present = sands_present_source();
    sands_flush(1);
    s_enc.async_presents++;
    s_hw.pending_present = 0; s_hw.last_flip_ms = GetTickCount();
    return 1;
#else
    (void)requested;
    return 0;
#endif
}

/* The finished frame goes to the encoder at its flip. Deferred presentation
 * waits for the end of the submission, and since the title stopped taking
 * turns with the executor (pb_ring.h) a submission holds much of the next
 * frame too: its first draw forced a copy of the finished frame, which was
 * then shown late. Half the frames took that way.
 * Only when nothing waits here: the queued present, and no pause left to make
 * for the FPS limit. Otherwise the end of the submission, as before, so that
 * the title's fences never wait for the host. SANDS_FLIP_PRESENT=0 turns it
 * off. */
static void sands_present_at_flip(void)
{
    extern int xbox_FramebufferLimitDue(void);
    static int on = -1;
    if (on < 0) {
        const char *e = getenv("SANDS_FLIP_PRESENT");
        on = !(e && *e == '0');
    }
    if (!on || !s_hw.pending_present || !s_enc.pending_front || s_enc.mode_ok < 0) return;
    if (xbox_FramebufferLimitDue()) ng_present(1);
}

/* The queue's images, up to now (queued.h). 0: too many of them. */
static int sands_queue_known(void)
{
    SandsQueued *q = &s_queued;
    for (; q->draws < s_ng.queued_count; q->draws++) {
        const NgDraw *d = &s_ng.queued[q->draws];
        int room = sands_queued_image(q, 0, d->color) & sands_queued_image(q, 1, d->depth);
        if (!d->sands_host) for (unsigned k = 0; k < 8; k++) room &= sands_queued_image(q, 2 + k, d->textures[k].texture);
        if (!room) return 0;
    }
    return 1;
}

/* Whether a queued draw renders to, or samples, either image. A clear of a
 * target no queued draw touches needs no flush: held as a load op, it waits
 * for the target's next pass, and recorded at once it comes before draws
 * that cannot see it. Flushing anyway ended the main target's render pass in
 * the middle of the frame two or three times a frame (16 December). */
static int sands_queue_touches(SDL_GPUTexture *a, SDL_GPUTexture *b)
{
    if (sands_queue_known()) return (sands_queued_use(&s_queued, a) | sands_queued_use(&s_queued, b)) != 0;
    for (uint32_t i = 0; i < s_ng.queued_count; i++) {
        const NgDraw *d = &s_ng.queued[i];
        if ((a && (d->color == a || d->depth == a)) || (b && (d->color == b || d->depth == b))) return 1;
        if (d->sands_host) continue;
        for (unsigned k = 0; k < 8; k++)
            if (d->textures[k].texture && (d->textures[k].texture == a || d->textures[k].texture == b)) return 1;
    }
    return 0;
}

/* Whether a queued draw renders to this colour image. Every such draw came
 * after the image's waiting clear: ng_clear flushes or queues the clear when
 * a queued draw touches its target. */
static int sands_queue_renders_to(SDL_GPUTexture *color)
{
    if (sands_queue_known()) return sands_queued_use(&s_queued, color) & SANDS_QUEUED_COLOR;
    for (uint32_t i = 0; i < s_ng.queued_count; i++)
        if (s_ng.queued[i].color == color) return 1;
    return 0;
}

static void ng_flush_draws(void) { sands_flush(0); }
static void ng_flush_draws_async(void) { sands_flush(1); }

/* With the renderer: the other buffer sets go too. */
static void sands_encoder_forget(void)
{
    s_enc.pending_front = NULL;
    ng_join();
    sands_late_forget();
    if (s_pack.count) sands_pack_stop(&s_pack);
    for (int k = 0; k < SANDS_SETS; k++) {
        for (uint32_t i = 0; i < s_enc.set[k].nuploads; i++) free(s_enc.set[k].uploads[i].pixels);
        free(s_enc.set[k].uploads);
        s_enc.set[k].uploads = NULL; s_enc.set[k].nuploads = s_enc.set[k].upload_cap = 0;
        if (k == s_enc.cur) continue;
        free(s_enc.set[k].queued); free(s_enc.set[k].vertices); free(s_enc.set[k].indices);
        free(s_enc.set[k].cpool); free(s_enc.set[k].ppool); free(s_enc.set[k].pcpool); free(s_enc.set[k].res_upload);
    }
    memset(s_enc.set, 0, sizeof s_enc.set);
    s_enc.cur = 0;
}

/* Where the encoder's non-acquire time goes, and SDL's waits, per frame.
 * pass: render pass begin/end calls (SDL and driver), any thread. */
static void sands_split_stats(uint32_t frames)
{
    static uint64_t last[5], vk_last[SANDS_VK_STATS];
    uint64_t now[5], vk[SANDS_VK_STATS] = {0};
    double per = 1.0 / frames / 1e6;
    for (int i = 0; i < 5; i++) now[i] = __atomic_load_n(&s_split_ns[i], __ATOMIC_RELAXED);
    fprintf(stderr, "[SANDS] encoder split per frame: uploads %.2f, staging %.2f, pass begin/end %.2f,"
                    " early submit %.2f, present blit %.2f ms\n",
            (now[0] - last[0]) * per, (now[1] - last[1]) * per, (now[2] - last[2]) * per,
            (now[3] - last[3]) * per, (now[4] - last[4]) * per);
    memcpy(last, now, sizeof last);
    if (sands_vk_stats(vk, SANDS_VK_STATS) >= SANDS_VK_MIN_STATS) {
        uint64_t samples = vk[SANDS_VK_SAMPLES] - vk_last[SANDS_VK_SAMPLES];
        uint64_t gaps = vk[SANDS_VK_GAPS] - vk_last[SANDS_VK_GAPS];
        fprintf(stderr, "[SANDS] Vulkan waits per frame: in-flight fence %.2f, acquire image %.2f, previous present %.2f,"
                        " vkQueuePresentKHR %.2f, submission room %.2f, vkQueueSubmit %.2f, cleanup %.2f ms\n",
                (vk[SANDS_VK_FENCE] - vk_last[SANDS_VK_FENCE]) * per, (vk[SANDS_VK_IMAGE] - vk_last[SANDS_VK_IMAGE]) * per,
                (vk[SANDS_VK_PRESENT] - vk_last[SANDS_VK_PRESENT]) * per, (vk[SANDS_VK_QPRESENT] - vk_last[SANDS_VK_QPRESENT]) * per,
                (vk[SANDS_VK_ROOM] - vk_last[SANDS_VK_ROOM]) * per, (vk[SANDS_VK_QSUBMIT] - vk_last[SANDS_VK_QSUBMIT]) * per,
                (vk[SANDS_VK_CLEANUP] - vk_last[SANDS_VK_CLEANUP]) * per);
        fprintf(stderr, "[SANDS] present thread per frame: waiting for the frame's rendering %.2f, for the blit and"
                        " the compositor's image %.2f ms before vkQueuePresentKHR\n",
                (vk[SANDS_VK_PGPU] - vk_last[SANDS_VK_PGPU]) * per, (vk[SANDS_VK_PIMG] - vk_last[SANDS_VK_PIMG]) * per);
        if (samples)
            fprintf(stderr, "[SANDS] GPU timeline: %llu sampled submissions, per submission busy %.2f, span %.2f,"
                            " present pass %.2f ms; idle gap %.2f ms over %llu measured\n",
                    (unsigned long long)samples,
                    (vk[SANDS_VK_BUSY] - vk_last[SANDS_VK_BUSY]) / 1e6 / samples,
                    (vk[SANDS_VK_SPAN] - vk_last[SANDS_VK_SPAN]) / 1e6 / samples,
                    (vk[SANDS_VK_PRESENT_PASS] - vk_last[SANDS_VK_PRESENT_PASS]) / 1e6 / samples,
                    gaps ? (vk[SANDS_VK_GAP] - vk_last[SANDS_VK_GAP]) / 1e6 / gaps : 0.0,
                    (unsigned long long)gaps);
        memcpy(vk_last, vk, sizeof vk_last);
    }
}

static void sands_encoder_stats(uint32_t frames)
{
    static uint64_t a, s, p, u, ub, aq, sb, en, direct, seg;
    if (frames) {
        sands_memory_stats(s_hw.frame);
        fprintf(stderr, "[SANDS] flushes per frame: %.1f on the encoder thread, %.1f at once; %.2f presents queued;"
                " %.1f texture uploads queued, %.0f KiB, %.2f direct presents\n",
                (double)(s_enc.async_flushes - a) / frames, (double)(s_enc.sync_flushes - s) / frames,
                (double)(s_enc.async_presents - p) / frames, (double)(s_enc.queued_uploads - u) / frames,
                (double)(s_enc.upload_bytes - ub) / frames / 1024,
                (double)(s_enc.direct_presents - direct) / frames);
        fprintf(stderr, "[SANDS] encoder thread per frame: %.1f ms on batches, of which %.1f ms acquiring"
                " the swapchain image and %.1f ms submitting\n",
                (double)(s_enc.encode_ns - en) / frames / 1e6, (double)(s_enc.acquire_ns - aq) / frames / 1e6,
                (double)(s_enc.submit_ns - sb) / frames / 1e6);
        fprintf(stderr, "[SANDS] resident draws already checked in their pushbuffer segment: %.1f per frame\n",
                (double)(s_enc.segment_hits - seg) / frames);
        sands_split_stats(frames);
        sands_followup_stats(frames);
        sands_dead_stats(frames);
        sands_level_stats(frames);
        sands_screen_stats(frames);
        sands_late_stats(frames);
    }
    direct = s_enc.direct_presents; seg = s_enc.segment_hits;
    a = s_enc.async_flushes; s = s_enc.sync_flushes; p = s_enc.async_presents;
    u = s_enc.queued_uploads; ub = s_enc.upload_bytes;
    aq = s_enc.acquire_ns; sb = s_enc.submit_ns; en = s_enc.encode_ns;
}

/* Only after five seconds without a flip. The owner of either queue
 * may have stopped with its lock held. Read the fixed slots in place. */
void sands_freeze_queues(void)
{
    extern uint32_t sands_freeze_word(const volatile void *);
    fprintf(stderr, "[FREEZE] frame=%u draws=%u resident=%u vis=%u vb=%u ib=%u"
            " cur=%u head=%u batches=%u s_enc.busy=%d sands_room_bytes=%u\n",
            sands_freeze_word(&s_hw.frame), sands_freeze_word(&s_ng.queued_count),
            sands_freeze_word(&s_ng.res_upload_count), sands_freeze_word(&s_ng.vis_event_count),
            sands_freeze_word(&s_ng.vertex_offset), sands_freeze_word(&s_ng.index_offset),
            sands_freeze_word(&s_enc.cur), sands_freeze_word(&s_enc.head), sands_freeze_word(&s_enc.count),
            SDL_GetAtomicInt(&s_enc.busy), atomic_load_explicit(&s_room_bytes, memory_order_relaxed));
    for (int k = 0; k < SANDS_SETS; k++)
        fprintf(stderr, "[FREEZE] set=%d uploads=%u pending=%u batch_uploads=%u batch_draws=%u\n",
                k, sands_freeze_word(&s_enc.set[k].nuploads), sands_freeze_word(&s_enc.pending[k]),
                sands_freeze_word(&s_enc.batch[k].nuploads), sands_freeze_word(&s_enc.batch[k].queued_count));
}
