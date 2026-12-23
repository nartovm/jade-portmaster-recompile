/* The bloom composites (composite.h) without a border and a division for every
 * pixel: the sampler mixes the border in, as it does for light maps
 * (border.inc), and q is 1 for every vertex. All of a draw's levels or none.
 * The two draws took 37 cycles a pixel, 1.2 ms of every frame with bloom
 * (main menu, 22 December). SANDS_PLAIN_BLOOM=0 keeps the general programs. */
static uint64_t s_plain_composites, s_plain_refused;

/* A linear texture's coordinates count texels. They were divided by the size
 * the game declares, but a render target's image is as wide as its pitch: the
 * bloom levels of 40x30, 20x15 and 10x7 lie in images 48, 32 and 16 texels
 * wide. Each was squeezed to the left, the widest glow into the left third of
 * the screen. Beyond the declared width such an image stays black, as its
 * border is. SANDS_TEXEL_SCALE=0 keeps the old picture. */
static void sands_texel_scale(HwPsConst *pc, unsigned k, const Texture *t, const SDL_GPUTexture *image)
{
    static int on = -1;
    uint32_t w = t->width, h = t->height;
    if (on < 0) on = sands_env_on("SANDS_TEXEL_SCALE");
    for (unsigned i = 0; on && image && i < HW_MAX_SURFACES; i++) {
        const NgSurface *s = &s_ng.surfaces[i];
        if (s->color != image) continue;
        if (s->w > w) w = s->w;
        if (s->h > h) h = s->h;
        break;
    }
    pc->tscale[k][0] = 1.0f / w; pc->tscale[k][1] = 1.0f / h;
    if (pc->border_info[k][2] != 0 || pc->border_info[k][3] != 0) {
        pc->border_info[k][0] = (float)w; pc->border_info[k][1] = (float)h;
    }
}

/* The sampler fades to the border over one texel of the image, the program
 * over one of the level: the same, except at a reduced bloom size, where the
 * fade is as coarse as the level itself. */
static int sands_border_size(const SDL_GPUTexture *image, const float *info)
{
    for (unsigned i = 0; i < HW_MAX_SURFACES; i++) {
        const NgSurface *s = &s_ng.surfaces[i];
        if (s->color == image) return (float)s->w == info[0] && (float)s->h == info[1];
    }
    return 0;
}

/* q of one level for the whole draw: by its vertex program, or in the vertices
 * that the runtime has transformed itself. */
static int sands_level_q_is_one(const NgDraw *d, unsigned level, const uint8_t *inputs, uint32_t ninputs,
                                const HwVertex *vertices, uint32_t count)
{
    const NgTranslatedVertex *vs = d->key.translated_vs;
    if (vs) return sands_output_is_one(sands_vs_w(vs->words, vs->count, 9 + level), inputs, ninputs);
    for (uint32_t i = 0; i < count; i++)
        if (vertices[i].tex[level][3] != 1.0f) return 0;
    return count != 0;
}

static uint32_t sands_composite_plain(NgDraw *d, const uint8_t *inputs, uint32_t ninputs, const HwVertex *vertices, uint32_t count)
{
    static int on = -1;
    uint32_t kind[4] = {0};
    if (on < 0) on = sands_env_on("SANDS_PLAIN_BLOOM") && s_ng.pair_plain_ps && s_ng.quad_plain_ps;
    if (!on) return 0;
    for (unsigned k = 0; k < d->key.composite; k++) {
        const Texture *t = &s_gpu.texs[k];
        if (!sands_level_q_is_one(d, k, inputs, ninputs, vertices, count)) goto general;
        if (d->pc.border_info[k][2] == 0 && d->pc.border_info[k][3] == 0) continue;
        kind[k] = sands_border_on() ? sands_border_kind(t->border_color, 0) : 0;
        if (!kind[k] || !sands_border_size(d->textures[k].texture, d->pc.border_info[k])) goto general;
    }
    for (unsigned k = 0; k < d->key.composite; k++)
        if (kind[k]) {
            d->textures[k].sampler = ng_sampler_border(&s_gpu.texs[k], kind[k]);
            d->pc.border_info[k][2] = d->pc.border_info[k][3] = 0;
        }
    s_plain_composites++;
    return SANDS_COMPOSITE_PLAIN;
general:
    if (!s_plain_refused++) {
        fprintf(stderr, "[SANDS] a bloom composite keeps its general program:");
        for (unsigned k = 0; k < d->key.composite; k++)
            fprintf(stderr, " %ux%u in %gx%g border %08x mode %g,%g q %d;", s_gpu.texs[k].width, s_gpu.texs[k].height,
                    d->pc.border_info[k][0], d->pc.border_info[k][1], s_gpu.texs[k].border_color,
                    d->pc.border_info[k][2], d->pc.border_info[k][3], sands_level_q_is_one(d, k, inputs, ninputs, vertices, count));
        fprintf(stderr, "\n");
    }
    return 0;
}
