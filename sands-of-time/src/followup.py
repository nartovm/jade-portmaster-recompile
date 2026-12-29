"""Wave H follow-up edits (prepare.py): GPU/encoder instrumentation, the
present pass without a clear, frame-scratch depth, dead glow passes
(wave J) and guest read timing."""


def edit(text, old, new, count=1):
    if text.count(old) != count:
        raise ValueError(f'Unexpected renderer layout at {old!r}')
    return text.replace(old, new)


def native(text):
    """nv2a_hw_native.inc, after the other Sands edits."""
    # Wrappers and the draw log need NgDraw; encoder.h follows.
    text = edit(text, '} NgDraw;\n', '} NgDraw;\n#include "followup.inc"\n')
    text = glow(text)
    text = edit(text, 'static void ng_encode_batch(NgBatch *B)\n{\n',
                '/* The depth images whose last store this batch, the frame\'s last, may drop. */\n'
                'static unsigned sands_zs_seeds(const NgBatch *B, const SandsBrief *v, const uint16_t *order, SDL_GPUTexture **seed, unsigned cap)\n'
                '{\n'
                '    SDL_GPUTexture *met[8];\n'
                '    unsigned n = 0, nmet = 0;\n'
                '    for (uint32_t k = 0; k < B->queued_count; ++k) {\n'
                '        const SandsBrief *d = &v[order[k]];\n'
                '        unsigned j = 0;\n'
                '        int full = d->full_zs;\n'
                '        if (!d->depth) continue;\n'
                '        while (j < nmet && met[j] != d->depth) j++;\n'
                '        if (j < nmet || nmet == 8) continue;\n'
                '        met[nmet++] = d->depth;\n'
                '        for (uint32_t c = 0; c < B->nclears; ++c)\n'
                '            full |= B->clears[c].depth && B->clears[c].texture == d->depth && (B->clears[c].mask & 3) == 3;\n'
                '        if (n < cap && sands_zs_scratch(d->depth, full)) { seed[n++] = d->depth; s_dt.scratch_drops++; }\n'
                '    }\n'
                '    return n;\n'
                '}\n'
                'static void ng_encode_batch(NgBatch *B)\n{\n')
    # A queued draw is 1 KiB, and by the time it is encoded the shared cache
    # has lost it: each line is a miss the in-order core waits for. Ask for
    # them ahead: first the fields the walk before encoding reads (it leaves
    # the ordering a table of its own, passes.inc), then the whole draw.
    text = edit(text, '        const NgPipelineKey *key = &B->queued[i].key;\n        ready[i] = ng_pipeline(key,1);\n',
                '        const NgPipelineKey *key = &B->queued[i].key;\n'
                '        if (i + 4 < B->queued_count)\n'
                '            for (size_t at = 0; at < offsetof(NgDraw, pc); at += at == (offsetof(NgDraw, vc) & ~63u) ? 128 : 64)\n'
                '                __builtin_prefetch((const uint8_t *)&B->queued[i + 4] + at);\n'
                '        sands_brief(&brief[i], &B->queued[i]);\n'
                '        ready[i] = ng_pipeline(key,1);\n')
    text = edit(text, '    uint8_t reference_draw[NG_DRAW_QUEUE] = {0};\n',
                '    uint8_t reference_draw[NG_DRAW_QUEUE] = {0};\n'
                '    static _Alignas(64) SandsBrief brief[NG_DRAW_QUEUE]; /* passes.inc */\n')
    text = edit(text, 'sands_flush_order(B->queued,', 'sands_flush_order(brief, B->queued,')
    text = edit(text, '        i = order[oi];\n        NgDraw *draw = &B->queued[i];\n',
                '        i = order[oi];\n        NgDraw *draw = &B->queued[i];\n'
                '        if (oi + 3 < B->queued_count) {\n'
                '            const uint8_t *ahead = (const uint8_t *)&B->queued[order[oi + 3]];\n'
                '            for (size_t at = 0; at < offsetof(NgDraw, pc); at += 64) __builtin_prefetch(ahead + at);\n'
                '            __builtin_prefetch(ready[order[oi + 3]]);\n'
                '            ahead = (const uint8_t *)&B->queued[order[oi + 2]];\n'
                '            for (size_t at = offsetof(NgDraw, pc); at < offsetof(NgDraw, pc) + 192; at += 64) __builtin_prefetch(ahead + at);\n'
                '            if (B->queued[order[oi + 1]].index_count && B->queued[order[oi + 1]].cslot != draw->cslot) {\n'
                '                const uint8_t *c = (const uint8_t *)B->cpool[B->queued[order[oi + 1]].cslot];\n'
                '                for (size_t at = 0; at < 256; at += 64) __builtin_prefetch(c + at);\n'
                '            }\n'
                '        }\n')
    # A closed loading movie kept over the first frame of the scene
    # (loadhold.h) covers 640x448: the bars must not show that frame either.
    text = edit(text, '    if (!s_ng.front) {\n    target.texture = s_ng.composed; target.load_op = SDL_GPU_LOADOP_CLEAR;\n',
                '    extern int xbox_FramebufferOverlayHeld(void);\n'
                '    int sands_held = xbox_FramebufferOverlayHeld();\n'
                '    if (!s_ng.front || sands_held) {\n    target.texture = s_ng.composed; target.load_op = SDL_GPU_LOADOP_CLEAR;\n')
    text = edit(text, '    if (s_ng.front)\n        sands_blit(NULL,s_ng.composed, SDL_GPU_TEXTUREFORMAT_B8G8R8A8_UNORM, s_ng.front->color,',
                '    if (s_ng.front && !sands_held)\n        sands_blit(NULL,s_ng.composed, SDL_GPU_TEXTUREFORMAT_B8G8R8A8_UNORM, s_ng.front->color,')
    # Only a flip ends the guest's frame; the idle repaint composes too.
    text = edit(text, '    ng_compose();\n    if (!xbox_FramebufferDeferPresent()) ng_present(1);\n',
                '    s_enc.flipping = 1;\n    ng_compose();\n    s_enc.flipping = 0;\n'
                '    if (!xbox_FramebufferDeferPresent()) ng_present(1);\n'
                '    else sands_present_at_flip();\n')
    # Vertex staging and resident uploads, on whichever thread encodes.
    text = edit(text, '    staged = B->queued_bytes + B->queued_index_bytes;\n',
                '    uint64_t sands_stage0 = sands_mono_ns();\n'
                '    staged = B->queued_bytes + B->queued_index_bytes;\n')
    text = edit(text, '    ng_resident_flush_batch(B); /* RE-SoT: before any draw of this run reads it. */\n',
                '    ng_resident_flush_batch(B); /* RE-SoT: before any draw of this run reads it. */\n'
                '    sands_enc_time(SANDS_ENC_STAGE, sands_stage0);\n'
                '    if (s_dl.mode) s_dl.batches++;\n')
    # The frame's last batch: proven frame-scratch depth images lose their
    # final store (discard.h). Only depth images are seeded.
    text = edit(text,
                '            sands_pass_lifetime(B->queued, B->queued_count, order, plan, sands_postfx_dce_enabled(), counted);\n',
                '            SDL_GPUTexture *seed[4];\n'
                '            unsigned nseed = 0;\n'
                '            if (B->frame_end) nseed = sands_zs_seeds(B, brief, order, seed, 4);\n'
                '            sands_pass_lifetime_seeded(brief, B->queued, B->queued_count, order, plan,\n'
                '                                       sands_postfx_dce_enabled(), counted, seed, nseed);\n')
    text = edit(text, '        ng_boot_stage(64,"first guest draw encoded"); /* RE-SoT */\n',
                '        ng_boot_stage(64,"first guest draw encoded"); /* RE-SoT */\n'
                '        if (s_dl.mode) sands_drawlog_draw(draw, reference_pipeline, sampler_count);\n')
    # clear == 2: the draw covers the whole target, nothing to clear.
    text = edit(text, '    target.load_op = clear ? SDL_GPU_LOADOP_CLEAR : SDL_GPU_LOADOP_LOAD;\n',
                '    target.load_op = clear == 2 ? SDL_GPU_LOADOP_DONT_CARE : clear ? SDL_GPU_LOADOP_CLEAR : SDL_GPU_LOADOP_LOAD;\n')
    # A blocking request for a job no worker has taken yet builds it on the
    # waiting thread instead of queueing behind other compilations (Log C
    # f=12331 waited 723.6 ms in the queue before its own build started).
    # Same pipeline, same draws; SANDS_PSO_STEAL=0 keeps waiting.
    text = edit(text,
                '        SDL_LockMutex(s_ngc.lock);\n'
                '        sands_warm_promote(p);\n',
                '#ifdef SANDS_NOWAIT_H\n'
                '        sands_blocking_job(p);\n'
                '#endif\n'
                '        SDL_LockMutex(s_ngc.lock);\n'
                '        sands_warm_promote(p);\n'
                '        if (sands_pso_steal_enabled() && sands_job_remove(&s_ngc.head, &s_ngc.tail, p)) {\n'
                '            uint64_t steal0 = sands_mono_ns();\n'
                '            SDL_UnlockMutex(s_ngc.lock);\n'
                '            p->gpu = ng_pipeline_build(&p->key, 0, p->enqueued_ns);\n'
                '            SDL_SetAtomicInt(&p->state, p->gpu ? NG_PSO_READY : NG_PSO_FAILED);\n'
                '            SDL_AddAtomicInt(&s_ngc.compiled, 1);\n'
                '            if (!p->prewarmed && p->gpu && sands_warm.writer) sands_warm_record(&p->key);\n'
                '            sands_pso_steals++;\n'
                '            sands_pso_steal_ns += sands_mono_ns() - steal0;\n'
                '            SDL_LockMutex(s_ngc.lock);\n'
                '            SDL_BroadcastCondition(s_ngc.cond);\n'
                '        }\n')
    text = edit(text, '        SDL_UnlockMutex(s_ngc.lock);\n        state = SDL_GetAtomicInt(&p->state);\n',
                '        SDL_UnlockMutex(s_ngc.lock);\n'
                '#ifdef SANDS_NOWAIT_H\n'
                '        sands_blocking_job(NULL);\n'
                '#endif\n'
                '        state = SDL_GetAtomicInt(&p->state);\n')
    text = edit(text, 'static SDL_GPUGraphicsPipeline *ng_pipeline(const NgPipelineKey *key, int may_defer)\n{\n',
                'static uint64_t sands_pso_steals, sands_pso_steal_ns;\n'
                'static int sands_pso_steal_enabled(void)\n'
                '{\n'
                '    static int on = -1;\n'
                '    if (on < 0) {\n'
                '        const char *e = getenv("SANDS_PSO_STEAL");\n'
                '        on = !(e && *e == \'0\');\n'
                '        fprintf(stderr, "[SANDS] blocking pipeline requests %s\\n",\n'
                '                on ? "build queued jobs themselves" : "wait for the workers");\n'
                '    }\n'
                '    return on;\n'
                '}\n'
                'static SDL_GPUGraphicsPipeline *ng_pipeline(const NgPipelineKey *key, int may_defer)\n{\n')
    text = edit(text,
                '        fprintf(stderr,"[HW native] cold reference waits: %llu, %.1f ms total (draws preserved)\\n",\n',
                '        if (sands_pso_steals)\n'
                '            fprintf(stderr,"[SANDS] blocking pipeline builds taken from the queue: %llu, %.1f ms\\n",\n'
                '                    (unsigned long long)sands_pso_steals, sands_pso_steal_ns / 1e6);\n'
                '        fprintf(stderr,"[HW native] cold reference waits: %llu, %.1f ms total (draws preserved)\\n",\n')
    return late(text)


def late(text):
    """The frame's last pass is held for the screen (late_pass.inc)."""
    text = edit(text, 'static void ng_encode_batch(NgBatch *B)\n{\n',
                '#include "late_pass.inc"\nstatic void ng_encode_batch(NgBatch *B)\n{\n')
    text = edit(text, '    for (i = 0; i < B->queued_count; i++) {\n        if (!ready[i]) {\n            NgPipelineKey reference = B->queued[i].key;\n',
                '    sands_late_queue(B, brief);\n'
                '    for (i = 0; i < B->queued_count; i++) {\n        if (!ready[i]) {\n'
                '#ifdef SANDS_NOWAIT_H\n'
                '            if (sands_try_draw(B, i, &ready[i], &reference_draw[i])) continue;\n'
                '#endif\n'
                '            NgPipelineKey reference = B->queued[i].key;\n')
    text = edit(text, '    for (oi = 0; oi < B->queued_count; oi++) {\n        i = order[oi];\n',
                '    int late_may, late_bloom = 0;\n'
                '    const uint32_t late_at = sands_late_start(B, brief, order, ready, reference_draw, plan, &late_may);\n'
                '    for (oi = 0; oi < late_at; oi++) {\n        i = order[oi];\n')
    text = edit(text, '        if (sands_half.pending && oi == sands_half.at) { /* halfbloom.inc */\n',
                '        if (sands_half.pending && oi == sands_half.at && late_may && oi + 1 == late_at)\n'
                '            late_bloom = sands_late_bloom(B, brief, order, late_at);\n'
                '        if (sands_half.pending && oi == sands_half.at) { /* halfbloom.inc */\n')
    return edit(text, '#undef NG_END_PASS\n    sands_batch_leftover_clears(B);\n',
                '#undef NG_END_PASS\n'
                '    if (late_bloom || late_at < B->queued_count) sands_late_hold(B, brief, order, late_at, ready, plan);\n'
                '    sands_batch_leftover_clears(B);\n')


def glow(text):
    """Dead Texture glow producers (glow_dce.h): which quads start a new
    version of an auxiliary image, which queued draws read one, and where
    images go away."""
    text = edit(text, '} NgDraw;\n#include "followup.inc"\n',
                '} NgDraw;\n#include "followup.inc"\n#include "glow_dce.h"\n'
                'static SDL_GPUTexture *s_glow_pending; /* target of the producer being queued */\n'
                'static void sands_glow_queued(const NgDraw *d)\n'
                '{\n'
                '    if (!s_dead.tracked) { s_glow_pending = NULL; return; }\n'
                '    for (unsigned k = 0; k < 8; k++) sands_dead_read(d->textures[k].texture);\n'
                '    /* Any other write into a tracked image builds on what it holds. */\n'
                '    if (d->color != s_glow_pending) sands_dead_read(d->color);\n'
                '    s_glow_pending = NULL;\n'
                '}\n')
    # The producer test needs the surface and coverage helpers above it.
    text = edit(text, '/* RE-SoT: the glow chain\'s 160x120 source, drawn this frame\n',
                '/* Sands: state a dead-pass candidate must have. Cheap tests first. */\n'
                '/* Sands: the blend unit is on but the pixels under the draw do not count\n'
                ' * (the bloom\'s first level is the source times its alpha, plus nothing). */\n'
                'static int sands_blend_replaces(void)\n'
                '{\n'
                '    uint32_t s = s_gpu.blend_sfactor;\n'
                '    return s_gpu.blend_equation == 0x8006 && s_gpu.blend_dfactor == 0 &&\n'
                '        (s <= 1 || (s >= 0x300 && s <= 0x303) || (s >= 0x8001 && s <= 0x8004));\n'
                '}\n'
                'static int sands_glow_state(uint32_t n)\n'
                '{\n'
                '    uint32_t stages = s_gpu.rc.stage_program;\n'
                '    if (n != 4 || s_gpu.prim != NV_PRIM_QUADS || s_gpu.clip_w < 10 || s_gpu.clip_w > 320\n'
                '        || !ng_active() || !sands_dead_enabled()) return 0;\n'
                '    if (!sands_gfx_postfx_enabled(hw_post_quality()) || sands_gfx_glow_enabled(hw_post_quality())) {\n'
                '        if (s_dead.tracked) sands_dead_reset();\n'
                '        return 0;\n'
                '    }\n'
                '    if (s_gpu.depth_test || (s_gpu.blend_enable && !sands_blend_replaces()) || s_gpu.alpha_test || s_hw.cull_enable\n'
                '        || s_gpu.clip_x || s_gpu.clip_y || !(s_gpu.color_mask & 0x10101u)\n'
                # The guest's query state; s_ng_visibility.enabled follows the encoder
                '        || s_ng.vis_queue_enabled) return 0;\n'
                '    for (unsigned i = 0; i < 4; i++, stages >>= 5)\n'
                '        if ((stages & 31) == 5) return 0; /* clip plane: the shader may discard */\n'
                '    return 1;\n'
                '}\n'
                '/* An opaque quad over the whole of an auxiliary image. 1: nobody has read\n'
                ' * what it draws for SANDS_DEAD_STREAK frames, so it is not drawn. */\n'
                'static int sands_glow_dead(const Nv2aVshOutput *v, uint32_t n)\n'
                '{\n'
                '    const Texture *t = &s_gpu.texs[0];\n'
                '    float rect[4];\n'
                '    uint64_t state = 0xCBF29CE484222325ull;\n'
                '    NgSurface *s;\n'
                '    int dead = 0;\n'
                '    if (!sands_glow_state(n) || !sands_quad_rect(v, hw_zmax_bits(), rect)) return 0;\n'
                '    EnterCriticalSection(&s_hw.lock);\n'
                '    s = ng_surface();\n'
                '    if (s && s->w == s_gpu.clip_w && s->h == s_gpu.clip_h &&\n'
                '        sands_rect_covers(rect, s->w, s->h, ng_px(s->w, s->sc), ng_py(s->h, s->sc))) {\n'
                '        uint32_t stages = s_gpu.rc_seen ? s_gpu.rc.control & 0xFFu : 0;\n'
                '        state = sands_dead_hash(state, s->w | s->h << 16);\n'
                '        state = sands_dead_hash(state, t->width | t->height << 16);\n'
                '        state = sands_dead_hash(state, s_gpu.rc.stage_program);\n'
                '        state = sands_dead_hash(state, s_gpu.rc.control);\n'
                '        state = sands_dead_hash(state, s_gpu.rc.final0);\n'
                '        state = sands_dead_hash(state, s_gpu.rc.final1);\n'
                '        state = sands_dead_hash(state, s_gpu.color_mask);\n'
                '        state = sands_dead_hash(state, s_gpu.blend_enable ? s_gpu.blend_sfactor : 1);\n'
                '        for (uint32_t i = 0; i < stages && i < 8; i++) {\n'
                '            state = sands_dead_hash(state, s_gpu.rc.color_icw[i]);\n'
                '            state = sands_dead_hash(state, s_gpu.rc.color_ocw[i]);\n'
                '            state = sands_dead_hash(state, s_gpu.rc.alpha_icw[i]);\n'
                '            state = sands_dead_hash(state, s_gpu.rc.alpha_ocw[i]);\n'
                '        }\n'
                '        dead = sands_dead_write(s->color, state, s_hw.frame, s_gpu.color_mask);\n'
                '        if (dead) ng_mark(s); /* the surface stays alive for the next stage\'s test */\n'
                '        else s_glow_pending = s->color;\n'
                '    }\n'
                '    LeaveCriticalSection(&s_hw.lock);\n'
                '    return dead;\n'
                '}\n'
                '/* RE-SoT: the glow chain\'s 160x120 source, drawn this frame\n')
    # The GPU vertex program path's copy of the CPU checks.
    text = edit(text, '    if (hw_postprocess_candidate(n)) {\n',
                '    if (hw_postprocess_candidate(n) || sands_glow_state(n)) {\n')
    text = edit(text, '        if (i == 4 && hw_skip_postprocess(post, 4)) return 1;\n',
                '        if (i == 4 && (hw_skip_postprocess(post, 4) || sands_glow_dead(post, 4))) return 1;\n')
    # Both places that queue a guest draw.
    text = edit(text, '    s_ng.queued[s_ng.queued_count++] = draw;\n',
                '    s_ng.queued[s_ng.queued_count++] = draw;\n'
                '    sands_glow_queued(&s_ng.queued[s_ng.queued_count - 1]);\n')
    text = edit(text, '        s_ng.queued_count++;\n        ng_mark(s); s_hw.draws++; s_hw.gpu_vsh_batches++;',
                '        s_ng.queued_count++;\n'
                '        sands_glow_queued(&s_ng.queued[s_ng.queued_count - 1]);\n'
                '        ng_mark(s); s_hw.draws++; s_hw.gpu_vsh_batches++;')
    # Images that go away: an evicted surface, or all of them on a rescale.
    text = edit(text, '    if (out->color) SDL_ReleaseGPUTexture(s_ng.device, out->color);\n',
                '    if (out->color) { sands_dead_forget(out->color); SDL_ReleaseGPUTexture(s_ng.device, out->color); }\n')
    text = edit(text, '        memset(s_ng.surfaces,0,sizeof s_ng.surfaces);\n',
                '        memset(s_ng.surfaces,0,sizeof s_ng.surfaces);\n        sands_dead_reset();\n')
    return text


def d3d11(text):
    """nv2a_hw_d3d11.inc: CPU-transformed batches, after the gfx settings edits."""
    # A slow draw allows the window thread to repaint. Request the same
    # VSync policy as the next flip instead of rebuilding the swapchain
    # twice. Movies use their own cadence and keep the unsynced path.
    text = edit(text, 'void nv2a_hw_idle_present(void)\n{\n', '''static int sands_idle_sync(DWORD interval)
{
    if (!interval) return 0;
    const char *keep = getenv("SANDS_IDLE_SYNC");
    return !(keep && *keep == '0');
}
void nv2a_hw_idle_present(void)
{
''')
    text = edit(text, '{ ng_compose(); ng_present(0); }',
                '{ ng_compose(); ng_present(sands_idle_sync(interval)); }')
    return edit(text, '    if (hw_skip_shadow() || hw_skip_postprocess(v, n)) return;',
                '    if (hw_skip_shadow() || hw_skip_postprocess(v, n) || sands_glow_dead(v, n)) return;')


def bridge(text):
    """kernel_bridge.c: time synchronous guest file reads for [SPIKE]."""
    text = edit(text, 'static void bridge_NtReadFile(void)\n{\n',
                '#include <time.h>\n'
                'extern void sands_io_account(uint64_t ns, uint32_t bytes) __attribute__((weak));\n'
                'static void bridge_NtReadFile(void)\n{\n')
    text = edit(text,
                '    g_eax = (uint32_t)xbox_NtReadFile(handle, NULL, NULL, NULL, &ios,\n'
                '                XBOX_TO_NATIVE(buffer_va), length, poff);\n',
                '    struct timespec sands_t0, sands_t1;\n'
                '    clock_gettime(CLOCK_MONOTONIC, &sands_t0);\n'
                '    g_eax = (uint32_t)xbox_NtReadFile(handle, NULL, NULL, NULL, &ios,\n'
                '                XBOX_TO_NATIVE(buffer_va), length, poff);\n'
                '    clock_gettime(CLOCK_MONOTONIC, &sands_t1);\n'
                '    if (sands_io_account) sands_io_account((uint64_t)(sands_t1.tv_sec - sands_t0.tv_sec) * 1000000000ull +\n'
                '                     (uint64_t)(sands_t1.tv_nsec - sands_t0.tv_nsec), (uint32_t)ios.Information);\n')
    return text
