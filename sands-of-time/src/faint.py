"""Draws that cannot change an 8-bit picture are left out (faint.h)."""
from fastps import edit


def native(text):
    """nv2a_hw_native.inc, after the other Sands edits."""
    text = edit(text, 'typedef struct {\n    SDL_GPUTexture *image;\n    Texture guest;\n', '#include "faint.h"\ntypedef struct {\n    SDL_GPUTexture *image;\n    Texture guest;\n')
    text = edit(text, '    int hd, ui; /* RE-SoT: the HD menu font in place of the guest sheet (resot_hd_font.h). */\n} NgTexture;\n',
                '    int hd, ui; /* RE-SoT: the HD menu font in place of the guest sheet (resot_hd_font.h). */\n'
                '    SandsGlow glow;                         /* faint.h */\n} NgTexture;\n')
    text = edit(text, 'uint32_t frame, sgen, tgen; int ui; } sands_tex_memo[64];', 'uint32_t frame, sgen, tgen; int ui; NgTexture *entry; } sands_tex_memo[64];')
    text = edit(text, 'static int s_ng_last_tex_ui;\n', 'static int s_ng_last_tex_ui;\nstatic NgTexture *s_ng_last_tex;   /* what ng_texture returned last, NULL for a render target */\n')
    text = edit(text, 'sands_tex_memo[k].ui = ui;\n', 'sands_tex_memo[k].ui = ui; sands_tex_memo[k].entry = s_ng_last_tex;\n')
    text = edit(text, '    s_ng_last_tex_ui = 0;\n', '    s_ng_last_tex_ui = 0; s_ng_last_tex = NULL;\n')
    text = edit(text, 's_ng_last_tex_ui = sands_tex_memo[k].ui;\n', 's_ng_last_tex_ui = sands_tex_memo[k].ui; s_ng_last_tex = sands_tex_memo[k].entry;\n')
    text = edit(text, 's_ng_last_tex_ui = c->ui;', 's_ng_last_tex_ui = c->ui; s_ng_last_tex = c;', 4)
    size = '    if (reuse_image && (c->up_w != w || c->up_h != h || c->up_levels != levels)) reuse_image = 0;'
    text = edit(text, size, '    c->glow.known = 0;\n' + size)
    text = edit(text, 'static int ng_draw_program_batch(void)\n{\n    static uint32_t stamp', '#include "faint.inc"\nstatic int ng_draw_program_batch(void)\n{\n    static uint32_t stamp')
    text = edit(text, '    ng_boot_stage(4,"first guest textures/constants ready"); /* RE-SoT */\n    if(direct && direct->resident.changes>NV_DIRECT_MAX_CHANGES) {\n',
                '    ng_boot_stage(4,"first guest textures/constants ready"); /* RE-SoT */\n'
                '    if(simple && sands_faint_draw()) { LeaveCriticalSection(&s_hw.lock); return 1; }\n'
                '    if(direct && direct->resident.changes>NV_DIRECT_MAX_CHANGES) {\n')
    text = edit(text, '    pcount = nv2a_vsh_pack_gpu(&words, &inputs, &ninputs);\n    if (!pcount) return 0;\n',
                '    if (sands_draws_nothing()) return 1;\n'
                '    pcount = nv2a_vsh_pack_gpu(&words, &inputs, &ninputs);\n    if (!pcount) return 0;\n')
    return edit(text, '        sands_fast_stats();\n', '        sands_fast_stats(); sands_faint_stats();\n')
