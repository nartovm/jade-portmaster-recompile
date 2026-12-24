/* The frame's last pass, drawn on the screen (included by the native renderer
 * before ng_encode_batch).
 *
 * After the bloom levels the game goes back to its 640x480 picture: the bloom
 * is added, the HUD is drawn, and the picture is then copied to the display's
 * image. On the Mali-G31 those are three passes that load and store the whole
 * picture, about 3 ms a frame (main menu, 22 December). Without a HUD the
 * second one only clears depth and alpha, which the display never shows.
 *
 * Nobody looks at the picture after that: the game draws into three pictures
 * in turn, and clears each when its turn comes. So the encoder holds the last
 * pass instead of recording it, and the pass that shows the frame draws it
 * over the copy: the same draws, the same programs and blending, on an image
 * of the same size. The console's display wants its bytes in another order
 * (R8G8B8A8), so each pipeline has a twin for it.
 *
 * The picture itself then lacks that pass until it is cleared. Before a batch
 * sands_late_before decides about each picture:
 *   - the batch clears it before anything reads it: the held pass is dropped;
 *   - the batch reads it, draws on, copies it, or changes something the held
 *     pass uses (a texture, the start of a geometry ring): the pass is
 *     recorded into the picture first, as if it had never been held;
 *   - otherwise it stays held. A second present draws it again.
 * Whatever the executor records or releases itself comes after
 * sands_late_settle: every held pass is recorded. So every reader sees the
 * pixels it always saw.
 *
 * It helps where the GPU is the limit: with the plain bloom composites the
 * title screen went from 48 to 53-55 FPS, the main menu from 45 to 46-52. In
 * the levels (23 December, the same build with 1 and with 2): the fight on
 * 3401 from 41.9 to 43.1 FPS, the one on 7201 from 39.8 to 41.2, the flight
 * over the water of 3301 from 33.7 to 34.6. On 2201, where the processor is
 * the limit, two runs of each gave 26.6 and 26.7 without, 26.9 and 27.4 with
 * it. SANDS_LATE_PASS=1 keeps it to the menus, 0 turns it off.
 *
 * Encoder state: the encoder thread owns it while it has a batch, whoever
 * joined the encoder otherwise. */
enum { SANDS_LATE_DRAWS = 48, SANDS_LATE_CONSTANTS = 12, SANDS_LATE_PICTURES = 5 };

typedef struct {
    NgDraw d;
    HwPsConst pc;              /* its constants: the batch's pool is used again */
    SDL_GPUGraphicsPipeline *pipeline, *screen;
    uint32_t first, vertex;    /* index (or vertex) range in its buffer, absolute */
    uint32_t constants;        /* slot in the pass's constants */
} SandsLateDraw;

typedef struct {
    SDL_GPUTexture *front;     /* the picture that lacks the pass; NULL: this place is free */
    SDL_GPUTexture *depth;     /* the pass's depth image, if it has one */
    int aged;                  /* a later batch may have put its own depth there */
    uint64_t number;           /* the oldest gives way when every place is taken */
    int bloom;                 /* the bloom goes on first */
    SDL_GPUTexture *bloom_image;                        /* lent by halfbloom.h */
    uint32_t bloom_size;                                /* which size of it */
    SDL_GPUGraphicsPipeline *bloom_add;                 /* into the picture */
    SDL_GPUGraphicsPipeline *screen_copy, *screen_add;  /* in the screen's pass */
    SDL_GPUGraphicsPipeline *screen_sum;                /* both in one draw, or NULL */
    SDL_GPUViewport bloom_vp;
    SDL_Rect bloom_sc;
    int tested;                /* a held draw tests depth: draw them all */
    int ring, resident;        /* a held draw reads the ring, the resident geometry */
    uint64_t reads;            /* sands_image_bit of every texture of the draws */
    uint32_t w, h;             /* the picture's size */
    uint32_t n, nconstants;
    SandsLateDraw draw[SANDS_LATE_DRAWS];
    float constants[SANDS_LATE_CONSTANTS][NV2A_VSH_CONSTANTS][4];
    uint32_t bytes[SANDS_LATE_CONSTANTS];
} SandsLatePass;

static struct {
    int mode;                  /* -1 unread, 0 off, 1 on */
    int encoding;              /* a batch or a held pass is being recorded */
    SDL_GPUTextureFormat format;   /* the display's image; 0: not shown yet */
    SDL_GPUTexture *scratch;   /* depth for a held pass that comes after other batches */
    uint32_t scratch_w, scratch_h;
    SandsLatePass pass[SANDS_LATE_PICTURES];
    uint64_t held, shown, redrawn, dropped, aside;
} s_late = { .mode = -1 };

/* Why a held pass went back into the picture, once for each reason. */
static void sands_late_why(int reason, const char *text, uint32_t a, uint32_t b)
{
    static uint32_t said;
    if (said & 1u << reason) return;
    said |= 1u << reason;
    fprintf(stderr, "[SANDS] the last pass goes back into the picture: %s (%u, %u)\n", text, a, b);
}

int resot_scene_level(void);
static int sands_late_on(void)
{
    if (s_late.mode < 0) {
        const char *e = getenv("SANDS_LATE_PASS");
        s_late.mode = !e || !*e ? 2 : *e == '0' ? 0 : *e == '1' ? 1 : 2;
        fprintf(stderr, "[SANDS] the frame's last pass: %s\n",
                s_late.mode == 2 ? "drawn on the screen" : s_late.mode ? "drawn on the screen in the menus, into the picture in a level"
                                                                      : "drawn into the picture");
    }
    return s_late.mode == 2 || (s_late.mode && !resot_scene_level());
}

/* The copy of the picture (`sum`: with the bloom, ps_sum) and the bloom's
 * addition as the screen's pass needs them: with the held pass's depth
 * attachment, never tested. NULL while they compile. */
static SDL_GPUGraphicsPipeline *sands_late_pipeline(int sum, const NgPipelineKey *like, int depth)
{
    NgPipelineKey key = {0};
    if (like) key = *like;
    else { key.shader = 1; key.mask = 15; }
    key.format = s_late.format;
    if (sum) key.sands_fast = SANDS_HOST_SUM;
    key.depth = depth ? 2 : 0;
    key.write = 0;
    return ng_pipeline(&key, 1);
}

/* A held draw's pipeline for the display's image, or NULL while it compiles. */
static SDL_GPUGraphicsPipeline *sands_late_twin(const NgDraw *d, SDL_GPUGraphicsPipeline *ready)
{
    NgPipelineKey key = d->key;
    if (key.format == s_late.format) return ready;
    key.format = s_late.format;
    return ng_pipeline(&key, 1);
}

/* Whether a draw can be held: its program is final, its state is only what
 * sands_late_draws binds, and it does not blend with the picture's alpha: the
 * copy on the screen has alpha 1 (ps_blit). */
static int sands_late_can_hold(const NgDraw *d, SDL_GPUGraphicsPipeline *ready, int reference, const SDL_GPUTexture *front)
{
    if (!ready || reference || d->key.composite || d->key.format != SDL_GPU_TEXTUREFORMAT_B8G8R8A8_UNORM) return 0;
    if (d->key.blend && (d->key.src == 0x304 || d->key.src == 0x305 || d->key.src == 0x308 ||
                         d->key.dst == 0x304 || d->key.dst == 0x305)) return 0;
    if (d->index_count && (!d->key.translated_vs || !d->key.translated_vs->shader)) return 0;
    if (!d->sands_host)
        for (unsigned k = 0; k < 8; k++)
            if (d->textures[k].texture == front) return 0;
    return 1;
}

/* Depth testing: then the draws that only write depth matter to the ones
 * after them. The renderer's own clears do not test. */
static int sands_late_tests(const NgDraw *d) { return !d->sands_host && (d->key.depth & 1); }

/* The place the next held pass takes: sands_late_queue has made sure of one. */
static SandsLatePass *sands_late_place(void)
{
    for (int k = 0; k < SANDS_LATE_PICTURES; k++)
        if (!s_late.pass[k].front) return &s_late.pass[k];
    return NULL;
}

/* Whether visibility has anything to do with the draws from `at` on: reports
 * for a lamp's halo come before the menu and the health circle. */
static int sands_late_counted(const NgBatch *B, uint32_t at)
{
    int counting = s_ng_visibility.enabled != 0;
    for (uint32_t i = 0; i < B->vis_event_count; i++) {
        if (B->vis_events[i].draw > at) return 1;
        if (B->vis_events[i].method == 0x17CC) counting = B->vis_events[i].value != 0;
    }
    return counting;
}

/* The order index at which the pass to hold starts, or the queue's length:
 * the last run of draws on the picture and one depth image, when it would
 * open a pass of its own that loads the picture. *may: the pass can be held,
 * even when no draw is in it (the bloom can come last). */
static uint32_t sands_late_start(const NgBatch *B, const SandsBrief *v, const uint16_t *order,
                                 SDL_GPUGraphicsPipeline *const *ready, const uint8_t *reference, const uint8_t *plan, int *may)
{
    const uint32_t n = B->queued_count;
    const SDL_GPUTexture *front = B->late_front;
    const SandsBrief *last;
    SandsLatePass *into;
    uint32_t at = n, i, constants = 0, slot[SANDS_LATE_CONSTANTS];
    int tested = 0, depth;
    *may = 0;
    if (!front || !n || !sands_late_on() || !s_late.format || !sands_tile_opt_enabled()) return n;
    last = &v[order[n - 1]];
    if (last->color != front) return n;
    while (at > 0 && !v[order[at - 1]].composite && v[order[at - 1]].color == front && v[order[at - 1]].depth == last->depth) at--;
    if (n - at > SANDS_LATE_DRAWS) return n;
    if ((B->vis_event_count || s_ng_visibility.enabled) && sands_late_counted(B, at)) return n;
    /* A clear waiting for one of its images must have an earlier taker. */
    for (i = 0; i < B->nclears; i++) {
        const SDL_GPUTexture *t = B->clears[i].texture;
        uint32_t k = 0;
        if (t != front && (at == n || t != last->depth)) continue;
        while (k < at && v[order[k]].color != t && v[order[k]].depth != t) k++;
        if (k == at) return n;
    }
    for (i = at; i < n; i++) {
        const NgDraw *d = &B->queued[order[i]];
        uint32_t k = 0;
        if (plan[i] & SANDS_SKIP_DRAW) continue;
        if (!sands_late_can_hold(d, ready[order[i]], reference[order[i]], front) || !sands_late_twin(d, ready[order[i]])) return n;
        tested |= sands_late_tests(d);
        if (!d->index_count) continue;
        while (k < constants && slot[k] != d->cslot) k++;
        if (k < constants) continue;
        if (constants == SANDS_LATE_CONSTANTS) return n;
        slot[constants++] = d->cslot;
    }
    depth = at < n && last->depth != NULL;
    if (at < n) {
        const SandsBrief *first = &v[order[at]];
        if (first->full_overwrite) return n;                         /* the picture starts over here */
        if (depth && !(plan[at] & SANDS_DROP_ZS)) return n;          /* somebody may read its depth later */
        if (depth && tested && !first->full_zs) return n;            /* it needs the picture's depth */
    }
    into = sands_late_place();
    if (!into) return n;
    into->screen_copy = sands_late_pipeline(0, NULL, depth);
    *may = into->screen_copy != NULL;
    return *may ? at : n;
}

/* The bloom's addition (halfbloom.inc) directly before the held pass is held
 * with it. Its image stays with the pass; the next bloom gets another one. */
static int sands_late_bloom(const NgBatch *B, const SandsBrief *v, const uint16_t *order, uint32_t at)
{
    SandsLatePass *p = sands_late_place();
    int depth = at < B->queued_count && v[order[at]].depth != NULL;
    if (sands_half.color != B->late_front || sands_half.add_key.format != SDL_GPU_TEXTUREFORMAT_B8G8R8A8_UNORM) return 0;
    p->screen_add = sands_late_pipeline(0, &sands_half.add_key, depth);
    if (!p->screen_add) return 0;
    p->bloom = 1;
    p->bloom_image = sands_half_lend(); p->bloom_size = sands_half.size;
    p->bloom_add = sands_half.add;
    p->bloom_vp = sands_half.vp; p->bloom_sc = sands_half.sc;
    /* Over the whole picture, every colour: one draw reads both images. */
    p->screen_sum = NULL;
    if (s_ng.sum_ps && (sands_half.add_key.mask & 7) == 7 &&
        p->bloom_vp.x == 0 && p->bloom_vp.y == 0 &&
        p->bloom_vp.w == (float)B->copy_w && p->bloom_vp.h == (float)B->copy_h &&
        p->bloom_sc.x <= 0 && p->bloom_sc.y <= 0 &&
        p->bloom_sc.x + p->bloom_sc.w >= (int)B->copy_w && p->bloom_sc.y + p->bloom_sc.h >= (int)B->copy_h)
        p->screen_sum = sands_late_pipeline(1, NULL, depth);
    sands_half.pending = 0;
    return 1;
}

/* Hold order[at..end) for the picture `front`. The draws are copied: their
 * buffer set goes back to the executor with this batch. */
static void sands_late_take(const NgBatch *B, const SandsBrief *v, const uint16_t *order, uint32_t at, uint32_t end,
                            SDL_GPUTexture *front, SDL_GPUGraphicsPipeline *const *ready, const uint8_t *plan)
{
    SandsLatePass *p = sands_late_place();
    uint32_t slot[SANDS_LATE_CONSTANTS];
    p->front = front;
    if (front != B->late_front) p->screen_copy = NULL;               /* sands_late_present records it first */
    p->w = B->copy_w; p->h = B->copy_h;
    p->depth = at < end ? v[order[at]].depth : NULL;
    p->number = s_late.held++;
    p->aged = p->tested = p->ring = p->resident = 0;
    p->n = p->nconstants = 0;
    p->reads = 0;
    for (uint32_t i = at; i < end; i++) {
        const NgDraw *d = &B->queued[order[i]];
        SandsLateDraw *l = &p->draw[p->n];
        if (plan && plan[i] & SANDS_SKIP_DRAW) continue;
        p->n++;
        l->d = *d;
        l->pc = *d->pc;
        l->pipeline = ready[order[i]];
        l->screen = front == B->late_front ? sands_late_twin(d, l->pipeline) : l->pipeline;
        l->constants = 0;
        p->tested |= sands_late_tests(d);
        if (!d->sands_host) p->reads |= v[order[i]].reads;
        if (d->resident) p->resident = 1;
        else if (!d->sands_host) p->ring = 1;
        if (d->index_count) {
            uint32_t k = 0, bytes = d->key.translated_vs->cbytes;
            l->first = d->first_index + (d->reused_geometry ? 0 : B->index_offset / 2);
            l->vertex = (d->offset + (d->reused_geometry ? 0 : B->vertex_offset)) /
                (d->key.vertex_stride ? sands_vl_stride(d->key.vertex_stride) : (uint32_t)sizeof(HwVertex));
            while (k < p->nconstants && slot[k] != d->cslot) k++;
            if (k == p->nconstants) { slot[k] = d->cslot; p->bytes[k] = 0; p->nconstants++; }
            if (p->bytes[k] < bytes) {
                memcpy(p->constants[k], B->cpool[d->cslot], bytes);
                p->bytes[k] = bytes;
            }
            l->constants = k;
        } else {
            l->first = d->sands_host ? 0 : (B->vertex_offset + d->offset) / (uint32_t)sizeof(HwVertex);
            l->vertex = 0;
        }
    }
}

static void sands_late_hold(const NgBatch *B, const SandsBrief *v, const uint16_t *order, uint32_t at,
                            SDL_GPUGraphicsPipeline *const *ready, const uint8_t *plan)
{
    sands_late_take(B, v, order, at, B->queued_count, B->late_front, ready, plan);
}

/* A small image that the batch has used and that gets something more, which
 * nobody reads here: in every level the title draws two parts of the sword into
 * the Prince's shadow after it has shown it, and clears the image when the next
 * frame begins. Such a pass (150 us of the encoder, 100 of the GPU, and a hole
 * in the picture's pass) is held like the last one, by the same rules: the next
 * frame's clear drops it, and any other use has it drawn first. The runs leave
 * order[] and counted[]; the events between the other draws move with them. */
static uint32_t sands_late_aside(NgBatch *B, const SandsBrief *v, uint16_t *order, SDL_GPUGraphicsPipeline *const *ready,
                                 const uint8_t *reference, uint8_t *counted)
{
    static int on = -1;
    uint32_t n = B->queued_count, b0, b1, k, held = 0;
    if (on < 0) { const char *e = getenv("SANDS_ASIDE"); on = !e || *e != '0'; }
    if (!on || !sands_late_on() || !s_late.format || !sands_tile_opt_enabled()) return 0;
    for (b0 = 1; b0 < n; b0 = b1) {
        const SandsBrief *d = &v[order[b0]];
        SDL_GPUTexture *image = d->color;
        uint32_t slot[SANDS_LATE_CONSTANTS], constants = 0, places = 0;
        int fits;
        for (b1 = b0 + 1; b1 < n && v[order[b1]].color == image && v[order[b1]].depth == d->depth; b1++) {}
        if (v[order[b0 - 1]].color == image && v[order[b0 - 1]].depth == d->depth) continue;     /* the first run goes on */
        if (d->depth || d->full_overwrite || !image || image == B->late_front || image == B->copy_from || image == B->copy_to ||
            image == B->present_from || b1 - b0 > SANDS_LATE_DRAWS) continue;
        for (k = 0; k < b0 && v[order[k]].color != image; k++) {}
        if (k == b0) continue;                                      /* its first use: a clear may be waiting */
        for (k = 0; k < SANDS_LATE_PICTURES; k++) {
            places += !s_late.pass[k].front;
            if (s_late.pass[k].front == image) places = 0, k = SANDS_LATE_PICTURES;
        }
        fits = places > (B->late_front != NULL);
        for (k = b0; fits && k < b1; k++) {
            const NgDraw *q = &B->queued[order[k]];
            uint32_t s = 0;
            fits = !(counted && counted[k]) && !v[order[k]].composite && sands_late_can_hold(q, ready[order[k]], reference[order[k]], image) &&
                   !(B->hid_frame && B->hid_draw == order[k]);
            if (!fits || !q->index_count) continue;
            while (s < constants && slot[s] != q->cslot) s++;
            if (s < constants) continue;
            if (constants == SANDS_LATE_CONSTANTS) fits = 0;
            else slot[constants++] = q->cslot;
        }
        /* Nobody touches the image after it. */
        for (k = b1; fits && k < n; k++) {
            const SandsBrief *l = &v[order[k]];
            fits = l->color != image && l->depth != image;
            for (int s = 0; fits && s < 8 && l->reads & sands_image_bit(image); s++) fits = B->queued[order[k]].textures[s].texture != image;
        }
        /* It shows plain textures only: an image that is drawn into may lack a
         * held pass of its own when this one is recorded after all. */
        for (k = 0; fits && k < n + SANDS_LATE_PICTURES + 1; k++) {
            const SandsBrief *l = k < n ? &v[order[k]] : NULL;
            const SDL_GPUTexture *drawn[2] = {l ? l->color : k - n < SANDS_LATE_PICTURES ? s_late.pass[k - n].front : B->late_front, l ? l->depth : NULL};
            if (l && k && l->color == v[order[k - 1]].color && l->depth == v[order[k - 1]].depth) continue;
            for (uint32_t i = b0; fits && i < b1; i++)
                for (int s = 0; s < 8; s++) {
                    const SDL_GPUTexture *shown = B->queued[order[i]].textures[s].texture;
                    fits &= !shown || (shown != drawn[0] && shown != drawn[1]);
                }
        }
        if (!fits) continue;
        sands_late_take(B, v, order, b0, b1, image, ready, NULL);
        s_late.aside++; held++;
        k = b1 - b0;
        memmove(order + b0, order + b1, (n - b1) * sizeof *order);
        if (counted) memmove(counted + b0, counted + b1, n + 1 - b1);
        for (uint32_t e = 0; e < B->vis_event_count; e++)
            if (B->vis_events[e].draw >= b1) B->vis_events[e].draw -= k;
            else if (B->vis_events[e].draw > b0) B->vis_events[e].draw = b0;
        n -= k; b1 = b0;
        if (b1 >= n) break;
    }
    B->queued_count = n;
    return held;
}

/* The held draws, in an open pass. On the screen, draws that change only
 * depth or alpha are left out unless one of the draws tests depth. */
static void sands_late_draws(const SandsLatePass *p, SDL_GPURenderPass *pass, int screen)
{
    uint32_t pushed = UINT32_MAX;
    for (uint32_t i = 0; i < p->n; i++) {
        const SandsLateDraw *l = &p->draw[i];
        const NgDraw *d = &l->d;
        uint32_t samplers = d->sands_host ? 0 : d->key.shader >= 5 ? 1 : 8;
        SDL_GPUBufferBinding vb = {d->resident ? s_ng.res_vertices : s_ng.vertices, 0};
        if (screen && !p->tested && !(d->key.mask & 7)) continue;
        SDL_BindGPUGraphicsPipeline(pass, screen ? l->screen : l->pipeline);
        SDL_BindGPUVertexBuffers(pass, 0, &vb, 1);
        SDL_SetGPUViewport(pass, &d->vp);
        SDL_SetGPUScissor(pass, &d->sc);
        SDL_SetGPUBlendConstants(pass, d->blend);
        if (d->sands_host && d->key.clear_stencil) SDL_SetGPUStencilReference(pass, (Uint8)d->sands_stencil);
        if (samplers) {
            SDL_BindGPUFragmentSamplers(pass, 0, d->textures, samplers);
            s_ng.command_samplers += samplers;
        }
        SDL_PushGPUVertexUniformData(s_ng.cmd, 0, &d->vc, 64);
        SDL_PushGPUFragmentUniformData(s_ng.cmd, 0, &l->pc, sands_ps_bytes(d->key.shader));
        if (d->index_count) {
            SDL_GPUBufferBinding ib = {d->resident ? s_ng.res_indices : s_ng.indices, 0};
            SDL_BindGPUIndexBuffer(pass, &ib, SDL_GPU_INDEXELEMENTSIZE_16BIT);
            if (pushed != l->constants) SDL_PushGPUVertexUniformData(s_ng.cmd, 1, p->constants[l->constants], p->bytes[l->constants]);
            pushed = l->constants;
            SDL_DrawGPUIndexedPrimitives(pass, d->index_count, 1, l->first, (Sint32)l->vertex, 0);
        } else
            SDL_DrawGPUPrimitives(pass, d->count, 1, l->first, 0);
        if (s_dl.mode) sands_drawlog_draw(d, 0, samplers);
    }
    /* What the next draw of a batch would otherwise take for pushed. */
    s_ng.vc_valid = s_ng.pc_valid = 0;
    s_ng.last_cslot = s_ng.last_pslot = -1;
    s_ng.pushed_cbytes = s_ng.pushed_pcbytes = 0;
}

static void sands_late_add_bloom(const SandsLatePass *p, SDL_GPURenderPass *pass, SDL_GPUGraphicsPipeline *pipeline)
{
    SDL_GPUTextureSamplerBinding image = {p->bloom_image, s_ng.linear};
    SDL_BindGPUGraphicsPipeline(pass, pipeline);
    SDL_SetGPUViewport(pass, &p->bloom_vp);
    SDL_SetGPUScissor(pass, &p->bloom_sc);
    SDL_BindGPUFragmentSamplers(pass, 0, &image, 1);
    SDL_DrawGPUPrimitives(pass, 3, 1, 0, 0);
    s_ng.command_samplers++;
}

/* The pass's depth never outlives it. The game's own image serves until a
 * later batch may have put something there. */
static SDL_GPUTexture *sands_late_depth(const SandsLatePass *p)
{
    if (!p->depth || !p->aged) return p->depth;
    if (s_late.scratch && (s_late.scratch_w != p->w || s_late.scratch_h != p->h)) {
        SDL_ReleaseGPUTexture(s_ng.device, s_late.scratch);
        s_late.scratch = NULL;
    }
    if (!s_late.scratch) {
        s_late.scratch = ng_image(p->w, p->h, 0, 1, SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET, s_ng.depth_format);
        s_late.scratch_w = p->w; s_late.scratch_h = p->h;
    }
    return s_late.scratch;
}

static void sands_late_free(SandsLatePass *p)
{
    if (p->bloom) sands_half_return(s_ng.device, p->bloom_image, p->bloom_size);
    p->bloom = 0;
    p->front = NULL;
}

/* The passes as they would have been recorded: into the picture. */
static void sands_late_apply(SandsLatePass *p)
{
    int nested = s_late.encoding;
    SDL_GPUColorTargetInfo ct = {0};
    SDL_GPURenderPass *pass;
    s_late.encoding = 1;
    ct.texture = p->front; ct.load_op = SDL_GPU_LOADOP_LOAD; ct.store_op = SDL_GPU_STOREOP_STORE;
    if (p->bloom) {
        pass = SDL_BeginGPURenderPass(ng_cmd(), &ct, 1, NULL);
        if (!pass) ng_fail("held bloom pass");
        sands_late_add_bloom(p, pass, p->bloom_add);
        SDL_EndGPURenderPass(pass);
        s_ng.stat_passes++;
    }
    if (p->n) {
        SDL_GPUDepthStencilTargetInfo ds = {0};
        ds.texture = sands_late_depth(p);
        ds.load_op = ds.stencil_load_op = SDL_GPU_LOADOP_DONT_CARE;
        ds.store_op = ds.stencil_store_op = SDL_GPU_STOREOP_DONT_CARE;
        pass = SDL_BeginGPURenderPass(ng_cmd(), &ct, 1, ds.texture ? &ds : NULL);
        if (!pass) ng_fail("held pass");
        sands_late_draws(p, pass, 0);
        SDL_EndGPURenderPass(pass);
        s_ng.stat_passes++;
    }
    sands_late_free(p);
    s_late.redrawn++;
    s_late.encoding = nested;
}

/* From the executor, after ng_join: it is about to record a command of its
 * own, or to release something a held draw may name. */
static void sands_late_settle(void)
{
    if (s_late.encoding) return;
    for (int k = 0; k < SANDS_LATE_PICTURES; k++)
        if (s_late.pass[k].front) {
            sands_late_why(0, "the executor records something itself", s_late.pass[k].n, s_late.pass[k].aged);
            sands_late_apply(&s_late.pass[k]);
        }
}

/* The picture is presented: copy it to the screen's image and draw the held
 * pass over the copy. 0: nothing is held for it. */
static void sands_draw_meter(SDL_GPURenderPass *pass, SDL_GPUTexture *meter, float width);
static int sands_late_present(SDL_GPUTexture *front, SDL_GPUTexture *swap, SDL_GPUTextureFormat format,
                              uint32_t w, uint32_t h, SDL_GPUTexture *meter)
{
    SDL_GPUColorTargetInfo ct = {0};
    SDL_GPUDepthStencilTargetInfo ds = {0};
    SDL_GPUViewport vp = {0, 0, (float)w, (float)h, 0, 1};
    SDL_Rect all = {0, 0, (int)w, (int)h};
    SDL_GPUTextureSamplerBinding picture[2] = {{front, s_ng.linear}, {NULL, s_ng.linear}};
    SandsLatePass *p = NULL;
    int sum, same = format == s_late.format;
    SDL_GPURenderPass *pass;
    s_late.format = format;
    for (int k = 0; k < SANDS_LATE_PICTURES; k++)
        if (s_late.pass[k].front == front) p = &s_late.pass[k];
    if (!p) return 0;
    if (!same || w != p->w || h != p->h || !p->screen_copy) {        /* or a pass sands_late_aside holds */
        sands_late_why(1, p->screen_copy ? "the screen differs" : "its image is shown", w, h);
        sands_late_apply(p);
        return 0;
    }
    sum = p->bloom && p->screen_sum;
    picture[1].texture = p->bloom_image;
    ct.texture = swap; ct.load_op = SDL_GPU_LOADOP_DONT_CARE; ct.store_op = SDL_GPU_STOREOP_STORE;
    ds.texture = sands_late_depth(p);
    ds.load_op = ds.stencil_load_op = SDL_GPU_LOADOP_DONT_CARE;
    ds.store_op = ds.stencil_store_op = SDL_GPU_STOREOP_DONT_CARE;
    pass = SDL_BeginGPURenderPass(ng_cmd(), &ct, 1, ds.texture ? &ds : NULL);
    if (!pass) ng_fail("the screen's pass");
    s_ng.stat_passes++;
    SDL_BindGPUGraphicsPipeline(pass, sum ? p->screen_sum : p->screen_copy);
    SDL_SetGPUViewport(pass, &vp);
    SDL_BindGPUFragmentSamplers(pass, 0, picture, sum ? 2 : 1);
    SDL_DrawGPUPrimitives(pass, 3, 1, 0, 0);
    s_ng.command_samplers += sum ? 2 : 1;
    if (p->bloom && !sum) sands_late_add_bloom(p, pass, p->screen_add);
    sands_late_draws(p, pass, 1);
    if (meter) {
        SDL_BindGPUGraphicsPipeline(pass, p->screen_copy);
        SDL_SetGPUScissor(pass, &all);
        sands_draw_meter(pass, meter, (float)w);
    }
    SDL_EndGPURenderPass(pass);
    s_late.shown++;
    return 1;
}

/* Whether a held draw samples an image. */
static int sands_late_samples(const SandsLatePass *p, const SDL_GPUTexture *image)
{
    if (!image || !(p->reads & sands_image_bit(image))) return 0;
    for (uint32_t k = 0; k < p->n; k++)
        for (unsigned s = 0; s < 8 && !p->draw[k].d.sands_host; s++)
            if (p->draw[k].d.textures[s].texture == image) return 1;
    return 0;
}

/* Before a batch's texture uploads: record every held pass that would miss
 * what they, its geometry or its frame-end copy replace. */
static void sands_late_before(const NgBatch *b)
{
    const int ring = (b->queued_bytes && !b->vertex_offset) || (b->queued_index_bytes && !b->index_offset);
    int resident = 0;
    for (uint32_t i = 0; i < b->res_upload_count; i++)
        resident |= !b->res_uploads[i].vertex_offset || !b->res_uploads[i].index_offset;
    for (int k = 0; k < SANDS_LATE_PICTURES; k++) {
        SandsLatePass *p = &s_late.pass[k];
        int why = 0;
        if (!p->front) continue;
        if ((ring && p->ring) || (resident && p->resident)) why = 2;
        else if (b->copy_from == p->front || b->copy_to == p->front) why = 3;
        else for (uint32_t i = 0; i < b->nuploads && !why; i++)
            if (sands_late_samples(p, b->uploads[i].image)) why = 4;
        if (!why) continue;
        sands_late_why(why, why == 2 ? "its geometry buffer starts again" : why == 3 ? "the picture is copied" : "one of its textures changes",
                       p->n, b->queued_count);
        sands_late_apply(p);
    }
}

/* Before a batch's draws: the held passes whose picture they clear go, those
 * whose picture or textures they use otherwise are recorded, and one place is
 * left for the pass of this batch. */
static void sands_late_queue(const NgBatch *b, const SandsBrief *v)
{
    enum { UNTOUCHED, CLEARED, USED, CHANGED };
    int what[SANDS_LATE_PICTURES] = {0}, any = 0;
    uint64_t fronts = 0;
    SandsLatePass *oldest = NULL;
    for (int k = 0; k < SANDS_LATE_PICTURES; k++)
        if (s_late.pass[k].front) { any++; fronts |= sands_image_bit(s_late.pass[k].front); }
    if (!any) return;
    for (uint32_t i = 0; i < b->queued_count; i++) {
        const int target = !i || v[i].color != v[i - 1].color || v[i].depth != v[i - 1].depth;
        if (!target && !(v[i].reads & fronts)) continue;
        for (int k = 0; k < SANDS_LATE_PICTURES; k++) {
            const SandsLatePass *p = &s_late.pass[k];
            if (!p->front || what[k] == CLEARED || what[k] == USED) continue;
            if (v[i].reads & sands_image_bit(p->front) && !b->queued[i].sands_host)
                for (unsigned s = 0; s < 8; s++)
                    if (b->queued[i].textures[s].texture == p->front) what[k] = USED;
            if (!target || what[k] == USED) continue;
            if (v[i].color == p->front) {
                what[k] = v[i].full_overwrite ? CLEARED : USED;
                for (uint32_t c = 0; c < b->nclears; c++)
                    if (!b->clears[c].depth && b->clears[c].texture == p->front) what[k] = CLEARED;
            } else if (sands_late_samples(p, v[i].color) || sands_late_samples(p, v[i].depth)) what[k] = CHANGED;
        }
    }
    for (int k = 0; k < SANDS_LATE_PICTURES; k++) {
        SandsLatePass *p = &s_late.pass[k];
        if (!p->front) continue;
        if (what[k] == CLEARED) { sands_late_free(p); s_late.dropped++; }
        else if (what[k] != UNTOUCHED) {
            sands_late_why(4 + what[k], what[k] == USED ? "a later draw uses the picture" : "a picture it shows changes", p->n, b->queued_count);
            sands_late_apply(p);
        } else p->aged = 1;
    }
    if (!b->late_front || sands_late_place()) return;
    for (int k = 0; k < SANDS_LATE_PICTURES; k++)
        if (!oldest || s_late.pass[k].number < oldest->number) oldest = &s_late.pass[k];
    sands_late_why(8, "too many pictures", oldest->n, b->queued_count);
    sands_late_apply(oldest);
}

/* The renderer goes away, with every image. */
static void sands_late_forget(void)
{
    for (int k = 0; k < SANDS_LATE_PICTURES; k++)
        if (s_late.pass[k].front) sands_late_free(&s_late.pass[k]);
    if (s_late.scratch) SDL_ReleaseGPUTexture(s_ng.device, s_late.scratch);
    s_late.scratch = NULL;
}

static void sands_late_stats(uint32_t frames)
{
    static uint64_t held, shown, redrawn, dropped, aside;
    if (frames && s_late.held != held)
        fprintf(stderr, "[SANDS] last pass per frame: %.2f held (%.2f of other images), %.2f drawn on the screen, %.2f put back into the picture, %.2f never needed there\n",
                (double)(s_late.held - held) / frames, (double)(s_late.aside - aside) / frames, (double)(s_late.shown - shown) / frames,
                (double)(s_late.redrawn - redrawn) / frames, (double)(s_late.dropped - dropped) / frames);
    held = s_late.held; shown = s_late.shown; redrawn = s_late.redrawn; dropped = s_late.dropped; aside = s_late.aside;
}
