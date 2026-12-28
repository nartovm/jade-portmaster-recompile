"""The depth offset of the title's decals.

A stain, a shadow or a second layer of stone lies in the plane of its wall, and
the title pulls it towards the camera (NV097 0x0338 on, 0x0384 by the slope,
0x0388 by a number of steps) so that the two do not contest every pixel. The
port dropped those commands: in The Two Thrones a dark band on a wall flickered
in teeth (26 December), with 778 "on, -1.125, -20" in the title's commands. All
three titles have them. SANDS_DEPTH_OFFSET=0: as before.

The two numbers ride in the upper bits of the pipeline key's `depth`: 8..19 the
steps, 20..31 the slope in 1/64. Keys without an offset stay what they were, and
so do the lists of pipelines that consoles already have."""


def once(text, old, new):
    if text.count(old) != 1:
        raise ValueError(f'depth offset: {text.count(old)} places for {old[:90]!r}')
    return text.replace(old, new)


def execute(text):
    """nv2a_pb_exec.c."""
    text = once(text, '    uint32_t depth_test, depth_func, depth_mask;\n',
                '    uint32_t depth_test, depth_func, depth_mask;\n'
                '    uint32_t offset_on, offset_slope, offset_steps;   /* depth_offset.py; the last two are floats */\n')
    line = '    case 0x035C: s_gpu.depth_mask = param; break; /* DEPTH_MASK */\n'
    return once(text, line, line +
                '    case 0x0338: s_gpu.offset_on = param; break;    /* POLY_OFFSET_FILL_ENABLE */\n'
                '    case 0x0384: s_gpu.offset_slope = param; break; /* POLYGON_OFFSET_SCALE_FACTOR */\n'
                '    case 0x0388: s_gpu.offset_steps = param; break; /* POLYGON_OFFSET_BIAS */\n')


def direct_inc(text):
    """nv2a_direct.inc: the title's recorded state."""
    return once(text, '    case 0x0338: case 0x0384: case 0x0388: case 0x1D78: return SANDS_STATE_UNUSED;\n',
                '    case 0x0338: return SANDS_STATE(offset_on);\n'
                '    case 0x0384: return SANDS_STATE(offset_slope);\n'
                '    case 0x0388: return SANDS_STATE(offset_steps);\n'
                '    case 0x1D78: return SANDS_STATE_UNUSED;\n')


def native(text):
    """nv2a_hw_native.inc."""
    text = once(text, '    key.depth = depth ? 2 | (s_gpu.depth_test ? 1 : 0) : 0;\n',
                '    key.depth = depth ? 2 | (s_gpu.depth_test ? 1 : 0) : 0;\n'
                '    if ((key.depth & 1) && s_gpu.offset_on) key.depth |= sands_offset_now();\n')
    text = once(text, 'static void ng_draw_state(NgSurface *s, SDL_GPUTexture *depth, NgDraw *out)\n{\n',
                '''static uint32_t sands_offset_now(void)
{
    static int on = -1;
    float slope, steps;
    if (on < 0) { const char *e = getenv("SANDS_DEPTH_OFFSET"); on = !(e && *e == '0'); }
    memcpy(&slope, &s_gpu.offset_slope, 4); memcpy(&steps, &s_gpu.offset_steps, 4);
    return on ? sands_offset_pack(slope, steps) : 0;
}
static void ng_draw_state(NgSurface *s, SDL_GPUTexture *depth, NgDraw *out)
{
''')
    text = once(text, '    if (!(canonical.depth & 1)) { canonical.write=0; canonical.cmp=0x207; }\n',
                '    if (!(canonical.depth & 1)) { canonical.write=0; canonical.cmp=0x207; canonical.depth &= 3; }\n')
    text = once(text, '    ci.rasterizer_state.enable_depth_clip = true;\n',
                '    ci.rasterizer_state.enable_depth_clip = true;\n'
                '    if (key->depth >> 8) {\n'
                '        ci.rasterizer_state.enable_depth_bias = true;\n'
                '        sands_offset_unpack(key->depth, &ci.rasterizer_state.depth_bias_slope_factor,\n'
                '                            &ci.rasterizer_state.depth_bias_constant_factor);\n'
                '    }\n')
    return once(text, '#include "prewarm.inc"\n', '#include "depth_offset.h"\n#include "prewarm.inc"\n')
