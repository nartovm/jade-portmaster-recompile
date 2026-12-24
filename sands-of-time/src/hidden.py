"""Objects behind walls (hidden.h): prepare.py's edits of the renderer, the
command decoder, the title's hooks and one lifted routine."""
import re
from followup import edit
import localize


def native(text):
    """nv2a_hw_native.inc."""
    text = edit(text, 'static void ng_submit_encoded(void)\n{\n',
                'static int sands_hid_recorded(void);\nstatic int sands_hid_submitted(SDL_GPUFence *fence);\n'
                'static int sands_hid_on(void);\nstatic void sands_hid_destroy(void);\n'
                'static void ng_submit_encoded(void)\n{\n')
    text = edit(text, '        } else if (!SDL_SubmitGPUCommandBuffer(s_ng.cmd)) ng_fail("submit");\n',
                '        } else if (sands_hid_recorded()) {\n'
                '            if (!sands_hid_submitted(SDL_SubmitGPUCommandBufferAndAcquireFence(s_ng.cmd))) ng_fail("submit");\n'
                '        } else if (!SDL_SubmitGPUCommandBuffer(s_ng.cmd)) ng_fail("submit");\n')
    text = edit(text, '        ng_vis_destroy(&s_ng_visibility);', '        sands_hid_destroy();\n        ng_vis_destroy(&s_ng_visibility);')
    text = edit(text, '                           SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET, s_ng.depth_format);\n',
                '                           SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET | (sands_hid_on() ? SDL_GPU_TEXTUREUSAGE_SAMPLER : 0), s_ng.depth_format);\n')
    text = edit(text, '*sum_ps, *level_ps, *bright_ps;\n', '*sum_ps, *level_ps, *bright_ps, *far_ps;\n')
    text = edit(text, '    s_ng.bright_ps = NG_SHADER(ps_bright, 0, 1, 1);\n',
                '    s_ng.bright_ps = NG_SHADER(ps_bright, 0, 1, 1);\n    s_ng.far_ps = NG_SHADER(ps_far, 0, 1, 0);\n')
    text = edit(text, '        if (s_ng.bright_ps) SDL_ReleaseGPUShader(s_ng.device,s_ng.bright_ps);\n',
                '        if (s_ng.bright_ps) SDL_ReleaseGPUShader(s_ng.device,s_ng.bright_ps);\n'
                '        if (s_ng.far_ps) SDL_ReleaseGPUShader(s_ng.device,s_ng.far_ps);\n')
    text = edit(text, 'sands_post_chain, sands_level;\n', 'sands_post_chain, sands_level;\n    uint16_t sands_hid;                     /* hidden.inc: the hidden object it belongs to */\n')
    if text.count('    sands_level_queued();\n') != 2:
        raise ValueError('hidden: unexpected places that queue a draw')
    text = text.replace('    sands_level_queued();\n', '    sands_hid_queued(); sands_level_queued();\n')
    # Encoder: a depth image that is read keeps its depth, and is read as soon as its pass ends.
    text = edit(text, '#include "level.inc"\nstatic void ng_encode_batch(NgBatch *B)\n{\n',
                '#include "level.inc"\n#include "hidden.inc"\nstatic void ng_encode_batch(NgBatch *B)\n{\n'
                '    int hid_pass = 0;\n')
    text = edit(text, 'query = NULL; } \\\n        SDL_EndGPURenderPass(pass); \\\n',
                'query = NULL; } \\\n        if (s_hidden.open) sands_hid_check_draw(0); \\\n        SDL_EndGPURenderPass(pass); \\\n'
                '        if (hid_pass) { sands_hid_record(B); hid_pass = 0; } \\\n')
    text = edit(text, '            if (ct.texture && ct.texture == sands_half.image) sands_half_clear(&ct,&ds);\n',
                '            if (ct.texture && ct.texture == sands_half.image) sands_half_clear(&ct,&ds);\n'
                '            hid_pass = B->hid_frame && sands_hid_here(B, brief, order, oi, late_at);\n'
                '            if (hid_pass) ds.store_op = SDL_GPU_STOREOP_STORE;\n')
    text = edit(text, '    int late_may, late_bloom = 0;\n', '    sands_hid_check_begin(B);\n    int late_may, late_bloom = 0;\n')
    text = edit(text, '        if (pipeline != bound_pipeline) {\n            SDL_BindGPUGraphicsPipeline(pass,pipeline);\n',
                '        if (s_hidden.check) sands_hid_check_draw(draw->sands_hid);\n'
                '        if (pipeline != bound_pipeline) {\n            SDL_BindGPUGraphicsPipeline(pass,pipeline);\n')
    return edit(text, '    if (pass) NG_END_PASS();\n#undef NG_END_PASS\n',
                '    if (pass) NG_END_PASS();\n    sands_hid_check_end();\n    B->hid_frame = 0;\n#undef NG_END_PASS\n')


def decoder(text):
    """nv2a_pb_exec.c."""
    return edit(text, '    case 0x17C8:                                  /* CLEAR_REPORT_VALUE */\n',
                '    case 0x0110: {                                /* WAIT_FOR_IDLE; Sands: marks (hidden.inc) */\n'
                '        extern void nv2a_hw_hidden_mark(uint32_t param);\n'
                '        if (param >> 20 == 0x5AD) nv2a_hw_hidden_mark(param);\n'
                '        break;\n    }\n'
                '    case 0x17C8:                                  /* CLEAR_REPORT_VALUE */\n')


def hooks(text):
    """target_hooks.c."""
    return text + '\n#include "hidden_title.inc"\n#include "walk.inc"\n'


AGAIN = {
    'sub_000CCD30': (('loc_000CCEA3: ;\n    ebx = MEM32(esi + 0x8B);\n',
                      '    extern void sands_hid_lamp(uint32_t), sands_hid_again_end(void);\n'
                      '    extern int sands_hid_again(uint32_t, int);\n    sands_hid_lamp(ebx);\n'),
                     ('loc_000CCF8C: ;\n', '    if (sands_hid_again(MEM32(esi + 0x8C), 1)) goto loc_000CD0D2;\n'),
                     ('loc_000CD0D2: ;\n', '    sands_hid_again_end();\n')),
    'sub_0030AA80': (('loc_0030AADD: ;\n',
                      '    extern void sands_hid_again_end(void);\n    extern int sands_hid_again(uint32_t, int);\n'
                      '    if (sands_hid_again(MEM32(ebx), 0)) { esp = esp - 0xC; goto loc_0030AB7C; }\n'),
                     ('loc_0030AB7C: ;\n', '    sands_hid_again_end();\n')),
    'sub_002FF660': (('loc_002FF6BA: ;\n', '    extern void sands_hid_owns(uint32_t);\n    sands_hid_owns(edi);\n'),
                     ('loc_002FF805: ;\n', '    { extern void sands_hid_owns(uint32_t); sands_hid_owns(0); }\n')),
}


def again(text, name):
    """The passes that draw objects a second time."""
    old = new = localize.extract(text, name)
    for anchor, code in AGAIN[name]:
        if new.count(anchor) != 1:
            raise ValueError(f'hidden: unexpected {anchor.strip()}')
        new = new.replace(anchor, anchor + code)
    return text.replace(old, new)


def lift(text):
    """unsorted_0000.c: the walk over a world's objects."""
    old = localize.extract(text, 'sub_0002FC30')
    new = old
    for anchor, code in (
            ('loc_0002FC3B: ;\n', '    extern void sands_hid_scene(uint32_t, uint32_t), sands_hid_end(void);\n'
                                  '    extern int sands_hid_skip(uint32_t);\n    extern uint32_t sands_hid_late(void);\n    sands_hid_scene(ebx, esi);\n'),
            ('loc_0002FC7F: ;\n', '    if (sands_hid_skip(edi)) goto loc_0002FCC8;\n'),
            ('loc_0002FCF4: ;\n', '    while ((edi = sands_hid_late())) {                /* the check: as from loc_0002FC7F */\n'
                                  '        PUSH32(esp, edi);\n        MEM32(esi + 0xA0) = MEM32(MEM32(edi + 0x14) + 0x10);\n'
                                  '        PUSH32(esp, 0x0002FC8Eu); RECOMP_ABI_CALL(0x003097A0u, sub_003097A0);\n        esp = esp + 4;\n'
                                  '        MEM32(esi + 0xA0) = 0;\n        MEM32(esi + 0x97C) &= 0xFFFDFEFFu;\n    }\n    sands_hid_end();\n')):
        if new.count(anchor) != 1:
            raise ValueError(f'hidden: unexpected {anchor.strip()}')
        new = new.replace(anchor, anchor + code)
    return text.replace(old, new)
