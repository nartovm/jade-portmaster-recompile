"""Textures and render targets whose guest memory nobody wrote to are not read again (textrack.inc)."""
from fastps import edit

DXT = "(t->color == 0x0C || t->color == 0x0E || t->color == 0x0F)"


def native(text):
    """nv2a_hw_native.inc, after faint.py."""
    text = edit(text, '    uint32_t bytes, ram_hash, ram_frame, ram_checked;\n', '    uint32_t bytes, ram_hash, ram_frame, ram_checked;\n    SandsTracked track;                     /* textrack.inc */\n')
    text = edit(text, 'typedef struct {\n    SDL_GPUTexture *color, *depth;\n    uint32_t offset, w, h, sc, frame;\n',
                '#include "writetrack.h"\ntypedef struct {\n    SDL_GPUTexture *color, *depth;\n    uint32_t offset, w, h, sc, frame;\n')
    text = edit(text, '    SandsGlow glow;                         /* faint.h */\n} NgTexture;\n',
                '    SandsGlow glow;                         /* faint.h */\n    SandsTracked track;                     /* textrack.inc */\n} NgTexture;\n')
    text = edit(text, '/* RE-SoT: a cheap fingerprint of the guest RAM a render target covers, as\n',
                '#include "textrack.inc"\n/* RE-SoT: a cheap fingerprint of the guest RAM a render target covers, as\n')
    text = edit(text, '        s->ram_hash = ng_surface_ram_hash(s);\n', '        s->ram_hash = sands_surface_ram(s);\n')
    text = edit(text, '    if (s->ram_stale) return 1;\n', '    if (s->ram_stale) return 1;\n    if (sands_surface_clean(s)) return 0;\n')
    # What one frame found holds in the next while no target or image is new.
    text = edit(text, 'int ui; NgTexture *entry; } sands_tex_memo[64];', 'int ui, alone; NgTexture *entry; } sands_tex_memo[64];')
    text = edit(text, 'static NgTexture *s_ng_last_tex;', 'static int s_ng_tex_alone;         /* no render target has the address */\nstatic NgTexture *s_ng_last_tex;')
    text = edit(text, 'sands_tex_memo[k].entry = s_ng_last_tex;', 'sands_tex_memo[k].entry = s_ng_last_tex; sands_tex_memo[k].alone = s_ng_tex_alone;')
    text = edit(text, 'sands_tex_memo[k].image && sands_tex_memo[k].frame == s_hw.frame &&\n', 'sands_tex_memo[k].image &&\n')
    old = ('            s_ng_last_tex_ui = sands_tex_memo[k].ui; s_ng_last_tex = sands_tex_memo[k].entry;\n'
           '            return sands_tex_memo[k].image;\n')
    text = edit(text, old,
                '            NgTexture *e = sands_tex_memo[k].entry;\n'
                '            int same = sands_tex_memo[k].frame == s_hw.frame;\n'
                '            if (!same && e && sands_tex_memo[k].alone && sands_textrack() && e->gen == cur_gen && !sands_sheet_late(e->sheet)) {\n'
                '                if (e->checked == s_hw.frame) same = 1;\n'
                f'                else if ({DXT} && (uint32_t)(s_hw.frame - e->checked) < 16u && sands_fast_texhash_enabled()) same = 1;\n'
                '                else if (sands_tex_clean(e, t)) { same = 1; e->checked = s_hw.frame; }\n'
                '                if (same) { e->used = s_hw.frame; sands_tex_memo[k].frame = s_hw.frame; }\n'
                '            }\n'
                '            if (same) {\n'
                '                s_ng_last_tex_ui = sands_tex_memo[k].ui; s_ng_last_tex = e;\n'
                '                return sands_tex_memo[k].image;\n'
                '            }\n')
    text = edit(text, '#if RESOT_RUNTIME_RETAIL\n    if (best && best != target && ng_surface_stale(best)) best = NULL;\n',
                '    s_ng_tex_alone = !best;\n#if RESOT_RUNTIME_RETAIL\n    if (best && best != target && ng_surface_stale(best)) best = NULL;\n')
    text = edit(text, 'hash = hw_tex_hash(t); sands_spike_add_ns(&s_spike.tex_hash_ns, sands_mono_ns() - _th0); }\n',
                'if (c && c->gen == cur_gen && (!is_ui || c->ui) && !sands_sheet_late(c->sheet) && sands_tex_clean(c, t)) hash = c->hash;\n'
                '      else hash = sands_tex_read(c, t);\n'
                '      sands_spike_add_ns(&s_spike.tex_hash_ns, sands_mono_ns() - _th0); }\n')
    text = edit(text, 'c->guest = *t; c->hash = hash; c->checked = c->used = s_hw.frame;\n', 'c->guest = *t; c->hash = hash; c->checked = c->used = s_hw.frame; sands_tex_new(c, t);\n')
    return edit(text, 'sands_faint_stats();\n', 'sands_faint_stats(); sands_textrack_stats();\n')
