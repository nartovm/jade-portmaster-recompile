/* Device side of fast_ps.h: one shader per mode in use, built on the pipeline
 * workers, and the mode of a queued draw. SANDS_FAST_PS=0 keeps ps_simple,
 * SANDS_LEAN_VS=0 every vertex output, SANDS_LEAN_PUSH=0 all the constants. */
static struct {
    int on;
    SDL_Mutex *lock;
    SDL_GPUShader *shader[SANDS_FAST_MODES];
    uint8_t tried[SANDS_FAST_MODES];
    uint32_t built;
    uint64_t draws, direct, simple;
    uint64_t border, shadow; /* draws the general program kept */
    int lean_push;           /* SANDS_LEAN_PUSH=0 compares and sends the whole block of constants */
    uint64_t encoded, sent;  /* encoder: draws, and those that sent constants */
} s_fast;

static int sands_env_on(const char *name)
{
    const char *e = getenv(name);
    return !(e && *e == '0');
}
static int sands_lean_vs(void)
{
    static int on = -1;
    if (on < 0) on = sands_env_on("SANDS_LEAN_VS") && sands_env_on("SANDS_FAST_PS");
    return on;
}

/* ng_init, before the journal is replayed. */
static void sands_fast_init(void)
{
    s_fast.on = sands_env_on("SANDS_FAST_PS") && s_ng.active == 100;
    if (s_fast.on && !s_fast.lock) s_fast.on = (s_fast.lock = SDL_CreateMutex()) != NULL;
    s_fast.lean_push = sands_env_on("SANDS_LEAN_PUSH");
    fprintf(stderr, "[SANDS] one-stage fragment programs: %s\n", s_fast.on ? "specialized per state" : "general");
}

static SDL_GPUShader *sands_fast_shader(uint32_t mode)
{
    SDL_GPUShader *shader;
    if (!s_fast.lock || mode >= SANDS_FAST_MODES) return NULL;
    SDL_LockMutex(s_fast.lock);
    if (!s_fast.tried[mode]) {
        size_t bytes = 0;
        uint32_t *code = sands_fast_specialize(ng_ps_fast_spirv, sizeof ng_ps_fast_spirv, mode);
        uint32_t *small = code ? resot_optimize_fragment(code, sizeof ng_ps_fast_spirv, &bytes) : NULL;
        if (small) s_fast.shader[mode] = ng_shader(NULL, 0, (const unsigned char *)small, bytes, "ps_fast", 0, 1, 1);
        if (s_fast.shader[mode]) s_fast.built++;
        else fprintf(stderr, "[SANDS] fast fragment program %03x failed: %s\n", mode, SDL_GetError());
        free(small); free(code);
        s_fast.tried[mode] = 1;
    }
    shader = s_fast.shader[mode];
    SDL_UnlockMutex(s_fast.lock);
    return shader;
}

static void sands_fast_release(void)
{
    for (uint32_t i = 0; i < SANDS_FAST_MODES; i++)
        if (s_fast.shader[i]) SDL_ReleaseGPUShader(s_ng.device, s_fast.shader[i]);
    memset(s_fast.shader, 0, sizeof s_fast.shader);
    memset(s_fast.tried, 0, sizeof s_fast.tried);
}

/* 1 when an output's w (sands_vs_w) is exactly 1 for every vertex of the
 * current draw. */
static int sands_output_is_one(uint32_t w, const uint8_t *inputs, uint32_t ninputs)
{
    const VertexAttr *a;
    uint32_t slot;
    if (w == SANDS_Q_ONE) return 1;
    slot = w - SANDS_Q_INPUT;
    if (w < SANDS_Q_INPUT || slot >= ninputs) return 0;
    a = &s_gpu.attr[inputs[slot]];
    /* fetch_plan's rule for an attribute without an array */
    if (!a->size || !a->stride || (!s_gpu.inline_active && !a->offset))
        return ((const float *)s_gpu.imm_attr[inputs[slot]])[3] == 1.0f;
    return a->size < 4 && (a->type == 1 || a->type == 2 || a->type == 5);
}

static int sands_q_is_one(const NgTranslatedVertex *vs, const uint8_t *inputs, uint32_t ninputs)
{
    return sands_output_is_one(vs->q, inputs, ninputs);
}

/* ps_flags.h: the same for all four coordinates. */
static uint32_t sands_ps_ones(const NgTranslatedVertex *vs, const uint8_t *inputs, uint32_t ninputs)
{
    uint32_t ones = 0;
    if (!vs || !sands_ps_flags_on()) return 0;
    for (uint32_t s = 0; s < 4; s++) ones |= (uint32_t)sands_output_is_one(s ? vs->more_q[s - 1] : vs->q, inputs, ninputs) << s;
    return ones;
}

/* The program a key names in sands_fast: a host program, a bloom composite
 * (composite.h) or a one-stage combiner. */
static SDL_GPUShader *sands_key_shader(const NgPipelineKey *key)
{
    if (key->shader == 1) return s_ng.sum_ps;
    if (key->composite == SANDS_COMPOSITE_LEVEL) return s_ng.level_ps;
    if (key->composite == SANDS_COMPOSITE_BRIGHT) return s_ng.bright_ps;
    if (key->composite) return key->composite == 2 ? s_ng.pair_plain_ps : s_ng.quad_plain_ps;
    return sands_fast_shader(key->sands_fast);
}

/* The same for vertices that the runtime has transformed itself. */
static int sands_vertices_q_is_one(const HwVertex *vertices, uint32_t count, unsigned level)
{
    for (uint32_t i = 0; i < count; i++)
        if (vertices[i].tex[level][3] != 1.0f) return 0;
    return count != 0;
}

/* vertices: transformed by the runtime (shaders 6 and 8), NULL for a draw with
 * a vertex program (5 and 7). */
static uint32_t sands_fast_draw(const NgDraw *d, const uint8_t *inputs, uint32_t ninputs, const HwVertex *vertices, uint32_t count)
{
    SandsFastState s;
    uint32_t mode;
    if (d->key.shader < 5 || d->key.shader > 8) return 0;
    s_fast.simple++;
    if (!s_fast.on || (!vertices && !d->key.translated_vs)) return 0;
    s.alpha_test = d->key.shader >= 7;
    s.alpha_func = d->pc->atest[1];
    s.mask = d->key.mask; s.blend = d->key.blend; s.src = d->key.src; s.dst = d->key.dst;
    s.color_in = d->pc->cw[0][0]; s.alpha_in = d->pc->cw[0][1]; s.color_out = d->pc->cw[0][2];
    s.final0 = d->pc->ctl[2];
    s.textured = d->pc->tscale[0][2] > 0.5f;
    s.unit_scale = d->pc->tscale[0][0] == 1.0f && d->pc->tscale[0][1] == 1.0f;
    s.q_is_one = s.textured && s.unit_scale &&
                 (vertices ? sands_vertices_q_is_one(vertices, count, 0) : sands_q_is_one(d->key.translated_vs, inputs, ninputs));
    s.border = d->pc->ctl[1] && (d->pc->border_info[0][2] != 0 || d->pc->border_info[0][3] != 0);
    s.shadow = d->pc->misc[1] & 1;
    s.opaque_texture = d->pc->misc[2] & 1;
    mode = sands_fast_mode(&s);
    if (!mode) { s_fast.border += s.border != 0; s_fast.shadow += s.shadow != 0; }
    s_fast.draws += mode != 0;
    s_fast.direct += (mode & SANDS_FAST_DIRECT) != 0;
    return mode;
}

/* The vertex program mixes the fog's colour in (vs_finish). */
static void sands_fast_fog(NgDraw *d)
{
    if (!d->key.composite && d->key.shader >= 5 && d->key.sands_fast & SANDS_FAST_FOG) memcpy(d->vc.pad, d->pc->fogc, 12);
    else memset(d->vc.pad, 0, 12);
}

static void sands_fast_stats(void)
{
    if (s_fast.simple)
        fprintf(stderr, "[SANDS] specialized one-stage draws: %.1f%% of %llu, %.1f%% sample the interpolated coordinate, %u programs; "
                        "general for a border %llu, a shadow %llu; constants sent by %.1f%% of all draws\n",
                100.0 * s_fast.draws / s_fast.simple, (unsigned long long)s_fast.simple,
                100.0 * s_fast.direct / s_fast.simple, s_fast.built,
                (unsigned long long)s_fast.border, (unsigned long long)s_fast.shadow,
                s_fast.encoded ? 100.0 * s_fast.sent / s_fast.encoded : 0.0);
    s_fast.simple = s_fast.draws = s_fast.direct = s_fast.border = s_fast.shadow = s_fast.encoded = s_fast.sent = 0;
}
