"""A bloom level and its blur in one pass (level.h, level.inc): prepare.py's
edits of the renderer, after all the others."""
from followup import edit


def d3d11(text):
    """nv2a_hw_d3d11.inc: what a quad of the bloom chain reads, the levels' sizes."""
    text = edit(text, 'static uint32_t hw_surface_scale(uint32_t w)\n{\n',
                '#include "level.h"\nstatic uint32_t hw_surface_scale(uint32_t w)\n{\n')
    text = edit(text, '        unsigned fx = sands_gfx_effect_percent(hw_post_quality(),s_gpu.clip_w,s_gpu.clip_h);\n',
                '        unsigned fx = sands_gfx_effect_percent(hw_post_quality(),s_gpu.clip_w,s_gpu.clip_h);\n'
                '        if (sands_level_on()) fx = sands_level_percent(fx,s_gpu.clip_w,s_gpu.clip_h);\n')
    text = edit(text, '    int batch_post_chain;                /* Sands: post-FX pyramid chain draw */\n',
                '    int batch_post_chain;                /* Sands: post-FX pyramid chain draw */\n'
                '    int batch_level;                     /* Sands: what that draw reads (level.h) */\n')
    text = edit(text, '        s_hw.batch_post_chain = 1;\n',
                '        s_hw.batch_post_chain = 1;\n'
                '        s_hw.batch_level = sands_level_kind(v, left, top);\n')
    # Fast drew no blur; now it costs no pass.
    return edit(text, '        if (!sands_gfx_bloom_blur_enabled(hw_post_quality()) &&\n',
                '        if (!sands_level_on() && !sands_gfx_bloom_blur_enabled(hw_post_quality()) &&\n')


def native(text):
    """nv2a_hw_native.inc."""
    text = edit(text, '    uint8_t sands_full_overwrite, sands_full_zs, sands_post_chain;\n',
                '    uint8_t sands_full_overwrite, sands_full_zs, sands_post_chain, sands_level;\n')
    text = edit(text, 'static void ng_encode_batch(NgBatch *B)\n{\n',
                '#include "level.inc"\nstatic void ng_encode_batch(NgBatch *B)\n{\n')
    # Executor: vertices transformed by the runtime, then by a program on the GPU.
    text = edit(text, '    draw.sands_post_chain = (uint8_t)s_hw.batch_post_chain;\n',
                '    draw.sands_post_chain = (uint8_t)s_hw.batch_post_chain;\n'
                '    draw.sands_level = s_hw.batch_post_chain ? (uint8_t)s_hw.batch_level : 0;\n')
    text = edit(text, '    s_ng.queued[s_ng.queued_count++] = draw;\n'
                      '    sands_glow_queued(&s_ng.queued[s_ng.queued_count - 1]);\n',
                '    s_ng.queued[s_ng.queued_count++] = draw;\n'
                '    sands_glow_queued(&s_ng.queued[s_ng.queued_count - 1]);\n'
                '    sands_level_queued();\n')
    text = edit(text, '    draw->sands_post_chain = (uint8_t)s_hw.batch_post_chain;\n',
                '    draw->sands_post_chain = (uint8_t)s_hw.batch_post_chain;\n'
                '    draw->sands_level = s_hw.batch_post_chain ? (uint8_t)s_hw.batch_level : 0;\n')
    text = edit(text, '        sands_glow_queued(&s_ng.queued[s_ng.queued_count - 1]);\n'
                      '        ng_mark(s); s_hw.draws++; s_hw.gpu_vsh_batches++;',
                '        sands_glow_queued(&s_ng.queued[s_ng.queued_count - 1]);\n'
                '        sands_level_queued();\n'
                '        ng_mark(s); s_hw.draws++; s_hw.gpu_vsh_batches++;')
    # Encoder.
    text = edit(text, '        const NgPipelineKey *key = &B->queued[i].key;\n        if (i + 4 < B->queued_count)\n',
                '        if (B->queued[i].sands_level) sands_level_apply(B, i);\n'
                '        const NgPipelineKey *key = &B->queued[i].key;\n        if (i + 4 < B->queued_count)\n')
    text = edit(text, '        sands_brief(&brief[i], &B->queued[i]);\n',
                '        sands_brief(&brief[i], &B->queued[i]);\n'
                '        if (B->queued[i].sands_level == SANDS_LEVEL_GONE) { ready[i] = ready[i - 1]; continue; }\n')
    text = edit(text, '        if (plan[oi] & SANDS_SKIP_DRAW) continue;\n',
                '        if ((plan[oi] & SANDS_SKIP_DRAW) || draw->sands_level == SANDS_LEVEL_GONE) continue;\n')
    return edit(text, 'draw->key.composite ? draw->key.composite : draw->key.shader >= 5',
                'draw->key.composite ? sands_composite_samplers(draw->key.composite) : draw->key.shader >= 5')
