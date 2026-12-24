/* faint.h for the draw being queued: after ng_constants, which looked its texture up.
 * SANDS_FAINT=0 draws everything. */
static uint64_t s_faint_draws, s_faint_vertices;
static uint32_t s_faint_textures;
/* Few draws are candidates, so only their textures are decoded a second time. */
static void sands_glow_now(NgTexture *c, const Texture *t)
{
    uint32_t *px;
    c->glow.known = 2;
    if (t->cube || c->ui || c->hd || (uint64_t)t->width * t->height > SANDS_GLOW_TEXELS ||
        hw_tex_hash(t) != c->hash || !(px = (uint32_t *)malloc((size_t)t->width * t->height * 4))) return;
    hw_decode_texture(t, 0, px);
    sands_glow_of(&c->glow, px, t->width, t->height);
    s_faint_textures++;
    free(px);
}
static int sands_faint_draw(void)
{
    static int on = -1;
    const Texture *t = &s_gpu.texs[0];
    NgTexture *c = s_ng_last_tex;
    SandsFaint s;
    if (on < 0) on = sands_env_on("SANDS_FAINT");
    if (!on || !s_gpu.blend_enable || !c || s_gpu.rc.stage_program != 1 || !t->valid ||
        (s_gpu.depth_test && s_gpu.depth_mask) || t->addr_u == 4 || t->addr_v == 4 || s_ng.vis_queue_enabled) return 0;
    s.src = s_gpu.blend_sfactor; s.dst = s_gpu.blend_dfactor; s.equation = s_gpu.blend_equation;
    s.mask = s_gpu.color_mask & 0x1000000 ? 8 : 0;
    s.color_in = s_gpu.rc.color_icw[0]; s.alpha_in = s_gpu.rc.alpha_icw[0];
    s.color_out = s_gpu.rc.color_ocw[0]; s.final0 = s_gpu.rc.final0;
    s.factor = s_gpu.rc.factor0[0];
    if (!sands_faint_likely(s)) return 0;
    if (!c->glow.known) sands_glow_now(c, t);
    s.glow = c->glow;
    if (!sands_faint(&s)) return 0;
    s_faint_draws++; s_faint_vertices += s_gpu.idx_count;
    return 1;
}
/* The title draws a surface that fades into the picture twice: without colours
 * first, for its depth. With depth writes off as well, as every haze and dust
 * has it, the first of the two leaves nothing at all, and still costs the GPU
 * each of its pixels: 11 such draws in a frame of map 1401. */
static uint64_t s_empty_draws, s_empty_vertices;
static int sands_draws_nothing(void)
{
    static int on = -1;
    if (on < 0) on = sands_env_on("SANDS_FAINT");
    if (!on || s_gpu.color_mask & 0x01010101u || (s_gpu.depth_test && s_gpu.depth_mask) || s_ng.vis_queue_enabled) return 0;
    s_empty_draws++; s_empty_vertices += s_gpu.idx_count;
    return 1;
}
static void sands_faint_stats(void)
{
    fprintf(stderr, "[SANDS] draws too faint to be seen: %llu left out, %llu vertices, %u textures looked at\n",
            (unsigned long long)s_faint_draws, (unsigned long long)s_faint_vertices, s_faint_textures);
    fprintf(stderr, "[SANDS] draws that write neither colour nor depth: %llu left out, %llu vertices\n",
            (unsigned long long)s_empty_draws, (unsigned long long)s_empty_vertices);
}
