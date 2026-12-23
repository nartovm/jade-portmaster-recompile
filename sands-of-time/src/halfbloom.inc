// The Reduced preset's two bloom composites at half size. Each composite
// (composite.h) adds a clamped, non-negative sum of bloom levels to the
// frame with ONE/ONE blending: fb' = min(1, min(1, fb + q4) + q2), which is
// min(1, fb + min(1, q4 + q2)). So both are drawn, unchanged, into a
// cleared image of half the width and height, and one bilinear pass adds
// that image to the frame. At 640x480 the two full-size draws took about
// 18 ms of the Mali-G31's frame at 400 MHz (17 December, street scene);
// they now shade a quarter of the pixels, and the addition reads one
// texel per pixel. The levels themselves are 320x239 and smaller, so the
// half-size sum loses little; it is filtered twice instead of once.
// SANDS_HALF_BLOOM=0 keeps the full-size draws.

static int sands_half_same(const NgDraw *a, const NgDraw *b)
{
    return a->color == b->color && a->depth == b->depth &&
        a->key.format == b->key.format && a->key.blend == b->key.blend &&
        a->key.src == b->key.src && a->key.dst == b->key.dst &&
        a->key.op == b->key.op && a->key.mask == b->key.mask &&
        (a->key.depth & 2) == (b->key.depth & 2) &&
        !memcmp(&a->vp, &b->vp, sizeof a->vp) && !memcmp(&a->sc, &b->sc, sizeof a->sc);
}

/* At order index oi: the four-level composite directly followed by the
 * two-level one, both adding into the same frame. Sends both to the
 * half-size image; the encoder adds it after the second (sands_half.at). */
static void sands_half_redirect(NgBatch *B, const uint16_t *order, uint32_t oi,
                                SDL_GPUGraphicsPipeline *const *ready, uint32_t next_event,
                                int frame_pass_open)
{
    NgDraw *a, *b;
    NgPipelineKey key;
    SDL_GPUViewport vp;
    SDL_Rect sc;
    uint32_t w, h, k, div;
    int x1, y1;
    div = (uint32_t)sands_gfx_bloom_divisor(hw_post_quality());
    if (sands_half.enabled != (int)div) {
        sands_half.enabled = (int)div;
        fprintf(stderr, "[SANDS] bloom composite scale: %s\n",
                div == 4 ? "quarter (1/4)" : div == 2 ? "half (1/2)" : "full (1x)");
    }
    if (!div || oi + 1 >= B->queued_count) return;
    a = &B->queued[order[oi]];
    b = &B->queued[order[oi + 1]];
    if (a->key.composite != 4 || b->key.composite != 2 || a->sands_host || b->sands_host) return;
    /* Additive into one frame, full viewport from the origin, no counting. */
    if (!ready[order[oi + 1]] || !sands_half_same(a, b) || !a->key.blend ||
        a->key.src != 1 || a->key.dst != 1 ||
        a->key.op == 0x800A || a->key.op == 0x800B || a->key.op == 0x8007 || a->key.op == 0x8008 ||
        a->vp.x != 0 || a->vp.y != 0 || a->vp.w < 2 || a->vp.h < 2 ||
        s_ng_visibility.enabled ||
        (next_event < B->vis_event_count && B->vis_events[next_event].draw == oi + 1)) {
        sands_half.skipped++;
        return;
    }
    w = ((uint32_t)a->vp.w + div - 1) / div;
    h = ((uint32_t)a->vp.h + div - 1) / div;
    if (w < 1) w = 1;
    if (h < 1) h = 1;
    if (!sands_half.image || sands_half.w != w || sands_half.h != h || sands_half.format != a->key.format) {
        sands_half_release(s_ng.device);
        sands_half.image = ng_image(w, h, 0, 1,
            SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER, a->key.format);
        sands_half.w = w; sands_half.h = h; sands_half.format = a->key.format;
    } else if (sands_half.lent) {   /* late_pass.inc still reads it */
        sands_half.image = sands_half.nspare ? sands_half.spare[--sands_half.nspare] :
            ng_image(w, h, 0, 1, SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER, a->key.format);
        sands_half.lent = 0;
    }
    /* The composites' pipelines name a depth format; their pass needs one. */
    if ((a->key.depth & 2) && !sands_half.depth)
        sands_half.depth = ng_image(w, h, 0, 1, SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET, s_ng.depth_format);
    /* The addition: vs_blit's full-viewport triangle, ps_debug's plain read
     * (alpha included), the composites' blend and write mask. */
    key = b->key;
    key.composite = 0; key.shader = 3; key.sands_fast = 0;
    key.specialized_ps = NULL; key.translated_vs = NULL;
    key.small_vsh = 0; key.vertex_stride = 0; key.clear_stencil = 0;
    key.depth = sands_tile_opt_enabled() ? 0 : (key.depth & 2); key.write = 0; key.cull = 0; key.ccw = 0;
    sands_half.add_key = key;
    sands_half.add = ng_pipeline(&key, 1);
    if (!sands_half.add) { sands_half.skipped++; return; } /* compiling */
    sands_half.pending = 1;
    sands_half.at = oi + 1;
    sands_half.color = a->color;
    sands_half.frame_depth = a->depth;
    sands_half.vp = a->vp;
    sands_half.sc = a->sc;
    sands_half.runs++;
    if (frame_pass_open) sands_half.split++;
    vp = a->vp;
    vp.w = a->vp.w / (float)div; vp.h = a->vp.h / (float)div;
    x1 = a->sc.x + a->sc.w; y1 = a->sc.y + a->sc.h;
    sc.x = a->sc.x > 0 ? a->sc.x / (int)div : 0;
    sc.y = a->sc.y > 0 ? a->sc.y / (int)div : 0;
    x1 = (x1 + (int)div - 1) / (int)div; y1 = (y1 + (int)div - 1) / (int)div;
    if (x1 > (int)w) x1 = (int)w;
    if (y1 > (int)h) y1 = (int)h;
    sc.w = x1 > sc.x ? x1 - sc.x : 0;
    sc.h = y1 > sc.y ? y1 - sc.y : 0;
    for (k = 0; k < 2; k++) {
        NgDraw *d = k ? b : a;
        d->color = sands_half.image;
        d->depth = (a->key.depth & 2) ? sands_half.depth : NULL;
        d->vp = vp;
        d->sc = sc;
    }
}

/* The half-size pass starts from zero; its depth is never read. */
static void sands_half_clear(SDL_GPUColorTargetInfo *ct, SDL_GPUDepthStencilTargetInfo *ds)
{
    ct->load_op = SDL_GPU_LOADOP_CLEAR;
    ct->clear_color = (SDL_FColor){0, 0, 0, 0};
    ds->load_op = ds->stencil_load_op = SDL_GPU_LOADOP_CLEAR;
    ds->clear_depth = 1;
    ds->store_op = ds->stencil_store_op = SDL_GPU_STOREOP_DONT_CARE;
}

/* The frame's pass that takes the addition, loaded and stored as any other. */
static void sands_half_targets(SDL_GPUColorTargetInfo *ct, SDL_GPUDepthStencilTargetInfo *ds)
{
    ct->texture = sands_half.color;
    ct->load_op = SDL_GPU_LOADOP_LOAD; ct->store_op = SDL_GPU_STOREOP_STORE;
    ds->texture = sands_tile_opt_enabled() ? NULL : sands_half.frame_depth;
    ds->load_op = ds->stencil_load_op = SDL_GPU_LOADOP_LOAD;
    ds->store_op = ds->stencil_store_op = SDL_GPU_STOREOP_STORE;
}

static void sands_half_draw(SDL_GPURenderPass *pass)
{
    SDL_GPUTextureSamplerBinding image = {sands_half.image, s_ng.linear};
    SDL_BindGPUGraphicsPipeline(pass, sands_half.add);
    SDL_SetGPUViewport(pass, &sands_half.vp);
    SDL_SetGPUScissor(pass, &sands_half.sc);
    SDL_BindGPUFragmentSamplers(pass, 0, &image, 1);
    SDL_DrawGPUPrimitives(pass, 3, 1, 0, 0);
    sands_half.pending = 0;
}
