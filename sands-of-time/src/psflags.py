"""The state of the textures in the multi-stage combiner programs (ps_flags.h)."""
import re


def edit(text, old, new):
    if text.count(old) != 1:
        raise ValueError(f'Unexpected renderer layout at {old!r}')
    return text.replace(old, new)


WORD = 'ng_spec_40'
HEAD = f'''#define SANDS_FROZEN (({WORD} & 0x40000000u) != 0u)
#define SANDS_FLAG(bit, live) (SANDS_FROZEN ? (({WORD} >> (bit)) & 1u) != 0u : (live))
// proj_uv, without the division and the scale that change nothing
float2 sands_uv(uint n, float4 tc, float4 sc) {{
  float2 uv = tc.xy;
  if (!SANDS_FLAG(20u + n, false)) uv = uv / (tc.w != 0.0 ? tc.w : 1.0);
  if (!SANDS_FLAG(24u + n, false)) uv = uv * sc.xy;
  return uv; }}
'''


def frozen(hlsl):
    """ps_main: each question about a texture is answered by the program's own
    word when it has one. misc.w, a debug view, never meets these programs."""
    at = hlsl.index('ps_main(VO i) : SV_Target {')
    at = hlsl.rindex('\n', 0, at) + 1
    end = re.compile(r'\n(?=\S)').search(hlsl, hlsl.index('\n', at) + 1).start()   # its lines are indented
    body = hlsl[at:end]

    def swap(pattern, new, count):
        nonlocal body
        body, n = re.subn(pattern, new, body)
        if n != count:
            raise ValueError(f'Unexpected combiner program at {pattern!r}: {n}')

    swap(r'(stage_tex\([^;]*?), tscale\[(\d)\]\.z, keep',
         r'\1, SANDS_FLAG(\2, tscale[\2].z > 0.5) ? 1.0 : 0.0, keep', 4)
    swap(r'if \(tscale\[(\d)\]\.z > 0\.5\)', r'if (SANDS_FLAG(\1, tscale[\1].z > 0.5))', 5)
    swap(r'if \(tscale\[(\d)\]\.w > 0\.5\)', r'if (SANDS_FLAG(4 + \1, tscale[\1].w > 0.5))', 4)
    swap(r'if \(border_info\[(\d)\]\.z != 0 \|\| border_info\[\d\]\.w != 0\)',
         r'if (SANDS_FLAG(16 + \1, border_info[\1].z != 0 || border_info[\1].w != 0))', 4)
    for word, base in (('z', 8), ('y', 12)):
        swap(rf'if \(misc\.{word} & (\d)u\)',
             lambda m: f'if (SANDS_FLAG({base + int(m[1]).bit_length() - 1}, (misc.{word} & {m[1]}u) != 0u))', 4)
    swap(r'misc\.w', '(SANDS_FROZEN ? 0u : misc.w)', 3)
    swap(r'proj_uv\(i\.t(\d), tscale\[\d\]\)', r'sands_uv(\1u, i.t\1, tscale[\1])', 8)
    return hlsl[:at] + HEAD + body + hlsl[end:]


def shaders(text):
    """tools/build-native-shaders.py, after fastps.shaders."""
    text = edit(text, '    specialized = hlsl\n',
                f'    general, hlsl = hlsl, psflags.frozen(hlsl)\n    specialized = hlsl\n')
    text = edit(text, '("misc.x",39)]', f'("misc.x",39),("{WORD}",40)]')
    text = edit(text, '    small = hlsl\n', '    small = general\n')
    return edit(text, 'import argparse', 'import psflags\nimport argparse')


def native(text):
    """nv2a_hw_native.inc, after sands_warm's edits of ng_intern_ps."""
    text = edit(text, 'static NgTranslatedFragment *ng_intern_ps(const HwPsConst *pc, const uint32_t *saved)',
                '#include "ps_flags.h"\nstatic NgTranslatedFragment *ng_intern_ps(const HwPsConst *pc, const uint32_t *saved, uint32_t ones)')
    text = edit(text, 'ng_specialized_ps(const HwPsConst *pc) { return ng_intern_ps(pc, NULL); }',
                'ng_specialized_ps(const HwPsConst *pc, uint32_t ones) { return ng_intern_ps(pc, NULL, ones); }')
    text = edit(text, '=ng_specialized_ps(&draw.pc);', '=ng_specialized_ps(&draw.pc,0);')
    text = edit(text, '=ng_specialized_ps(&draw->pc);', '=ng_specialized_ps(&draw->pc,sands_ps_ones(draw->key.translated_vs,inputs,ninputs));')
    text = edit(text, '    entry->q=sands_vs_q(words,count);\n',
                '    entry->q=sands_vs_q(words,count);\n    for (int s = 1; s < 4; s++) entry->more_q[s - 1] = sands_vs_w(words,count,9 + s);\n')
    text = edit(text, '    uint32_t q; /* sands_vs_q */\n', '    uint32_t q; /* sands_vs_q */\n    uint32_t more_q[3];                     /* of the other three coordinates */\n')
    return edit(text, 'if(s_ng.active==100) key[RESOT_PS_FLAGS]=0;',
                'if (saved && sands_ps_stale(saved)) return NULL;\n'
                '    if(s_ng.active==100 && !saved) key[RESOT_PS_FLAGS]=sands_ps_flags(key,pc->tscale,ones);')


def combiner(text):
    """resot_native_combiner.h: one more word may enter the SPIR-V."""
    return edit(text, '#define RESOT_PS_SPEC_WORDS 40', '#define RESOT_PS_SPEC_WORDS 41')
