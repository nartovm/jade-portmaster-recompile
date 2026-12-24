/* level.h in the renderer. The executor recognises the draws as it queues
 * them, the encoder thread replaces them. A draw stays the title's until the
 * new program's pipeline is ready. */
static uint64_t s_level_blurred, s_level_first, s_level_refused;

/* The title sends these quads as inline vertices, which the runtime transforms
 * itself (shaders 0 and 6); 4 and 5 are the same with a program on the GPU. */
static int sands_level_simple(const NgPipelineKey *k) { return k->shader == 6 || (k->shader == 5 && k->translated_vs); }

/* The first level at half its size, from a frame of the title's own size. */
static int sands_level_first(const NgDraw *d)
{
    const Texture *t = &s_gpu.texs[0];
    if (!d->key.blend || d->key.src != 0x302 || d->key.dst != 0 || d->key.op != 0x8006 ||
        (d->key.mask & 7) != 7 || !sands_level_simple(&d->key) || !sands_level_copies(d->pc)) return 0;
    for (unsigned i = 0; i < HW_MAX_SURFACES; i++) {
        const NgSurface *s = &s_ng.surfaces[i];
        if (s->color && s->color == d->textures[0].texture)
            return (uint32_t)ng_px(s->w, s->sc) == t->width && d->vp.w * 4 == (float)t->width && d->vp.h * 4 == (float)t->height;
    }
    return 0;
}

/* After a guest draw is queued: a quad of the bloom chain, and at the end of
 * a blur the two draws before it. Nothing else reads the picture between the
 * blur's two passes: the title draws all of it again before it samples it. */
static void sands_level_queued(void)
{
    const uint32_t n = s_ng.queued_count;
    NgDraw *v = &s_ng.queued[n - 1], *h, *d;
    float k, e, k2, e2;
    uint32_t kind = 0;
    if (!v->sands_level) return;
    if (!sands_level_on()) { v->sands_level = 0; return; }
    if (v->sands_level == SANDS_LEVEL_HALF && v->key.blend) {
        v->sands_level = sands_level_first(v) ? SANDS_LEVEL_FIRST : 0;
        if (v->sands_level) v->pc = sands_pc_own(v->pc);
        return;
    }
    if (v->sands_level != SANDS_LEVEL_DOWN || n < 3) return;
    h = v - 1; d = v - 2;
    if (h->sands_level != SANDS_LEVEL_ACROSS || d->sands_level != SANDS_LEVEL_HALF ||
        d->key.blend || h->key.blend || v->key.blend || (d->key.mask & 7) != 7 || h->key.mask != d->key.mask || v->key.mask != d->key.mask ||
        !sands_level_simple(&d->key) || (h->key.shader != 4 && h->key.shader) || (v->key.shader != 4 && v->key.shader) ||
        h->color == d->color || v->color != d->color || memcmp(&v->vp, &d->vp, sizeof d->vp) ||
        !sands_level_copies(d->pc) || !sands_level_blurs(h->pc, &k, &e) || !sands_level_blurs(v->pc, &k2, &e2) ||
        k != k2 || e != e2 || h->pc->border_info[0][2] != v->pc->border_info[0][2] ||
        h->pc->border_info[0][3] != v->pc->border_info[0][3]) return;
    for (unsigned i = 0; i < 3; i++)
        if (h->textures[i].texture != d->color || v->textures[i].texture != h->color) return;
    /* The title's levels are black beyond their edges, which the sampler
     * knows. Another way to address them would need its own edge texels. */
    if (v->pc->border_info[0][2] != 0 && v->pc->border_info[0][3] != 0 && sands_border_on())
        kind = sands_border_kind(s_gpu.texs[0].border_color, 0);
    if (kind != 1) {
        if (!s_level_refused++)
            fprintf(stderr, "[SANDS] a bloom level keeps its three passes: address %u,%u border %08x\n",
                    s_gpu.texs[0].addr_u, s_gpu.texs[0].addr_v, s_gpu.texs[0].border_color);
        return;
    }
    v->textures[7].sampler = ng_sampler_border(&s_gpu.texs[0], kind);   /* a stage the blur leaves alone */
    /* ps_level's constants, in a place the copy's own program does not read. */
    d->pc = sands_pc_own(d->pc);
    d->pc->fac0[1][0] = k; d->pc->fac0[1][1] = e;
    d->pc->fac0[1][2] = 2.0f * (float)s_gpu.clip_h * d->pc->tscale[0][1];
    d->sands_level = SANDS_LEVEL_BLURRED;
}

/* Encoder thread, before anything else looks at draw i of the batch. */
static void sands_level_apply(NgBatch *B, uint32_t i)
{
    NgDraw *d = &B->queued[i];
    const int blur = d->sands_level == SANDS_LEVEL_BLURRED;
    NgPipelineKey key;
    if ((!blur && d->sands_level != SANDS_LEVEL_FIRST) || s_ng_visibility.enabled) return;
    if (blur && i + 2 >= B->queued_count) return;
    for (uint32_t e = 0; blur && e < B->vis_event_count; e++)
        if (B->vis_events[e].draw > i && B->vis_events[e].draw <= i + 2) return;
    key = d->key;
    key.composite = blur ? SANDS_COMPOSITE_LEVEL : SANDS_COMPOSITE_BRIGHT;
    key.shader = key.shader == 5 ? 4 : 0; key.specialized_ps = NULL; key.sands_fast = SANDS_COMPOSITE_PLAIN;
    key.blend = 0; key.src = 1; key.dst = 0;
    if (!s_ng.level_ps || !s_ng.bright_ps || !ng_pipeline(&key, 1)) return;
    d->key = key;
    if (!blur) { s_level_first++; return; }
    d->textures[0].sampler = d[2].textures[7].sampler;
    for (unsigned j = 1; j < 3; j++) {
        d[j].sands_level = SANDS_LEVEL_GONE;
        d[j].color = d->color; d[j].depth = d->depth;
        d[j].sands_full_overwrite = d[j].sands_full_zs = 0;
        memset(d[j].textures, 0, sizeof d[j].textures);
    }
    s_level_blurred++;
}

static void sands_level_stats(uint32_t frames)
{
    static uint64_t blurred, first;
    if (frames && (s_level_blurred != blurred || s_level_first != first))
        fprintf(stderr, "[SANDS] bloom levels blurred in one pass: %.1f a frame, first level by four samples: %.1f\n",
                (double)(s_level_blurred - blurred) / frames, (double)(s_level_first - first) / frames);
    blurred = s_level_blurred; first = s_level_first;
}
