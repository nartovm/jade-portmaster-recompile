"""Vertices no wider than the title's own (compact.h) in the native renderer.

A vertex pitch is no longer a power of two, so a draw's first vertex starts at
a multiple of its own pitch: the draws address one bound buffer by index."""


def edit(text, old, new, count=1):
    if text.count(old) != count:
        raise ValueError(f'Unexpected vertex layout code at {old!r}')
    return text.replace(old, new)


SWITCH = '''#include "compact.h"
static int sands_vl_on(void)
{
    static int on = -1;
    if (on < 0) {
        const char *e = getenv("SANDS_COMPACT_VERTICES");
        on = !(e && *e == '0');
        fprintf(stderr, "[SANDS] vertices: %s\\n", on ? "as narrow as the title's" : "four floats an input");
    }
    return on;
}
'''
GLUE = '''/* Zero for the wide form. The rule is fetch_plan's: an input without an array
 * takes the current value. */
static uint32_t sands_vl_layout(const uint8_t *inputs, uint32_t ninputs)
{
    uint32_t layout = SANDS_VL_MARK;
    if (!sands_vl_on() || !ninputs || ninputs > SANDS_VL_INPUTS) return 0;
    for (uint32_t i = 0; i < ninputs; i++) {
        const VertexAttr *a = &s_gpu.attr[inputs[i]];
        layout |= sands_vl_input(a->type, a->size, a->stride && (s_gpu.inline_active || a->offset)) << (3 * i);
    }
    return layout;
}
/* After ng_queue_reserve with room for one vertex more: the next vertex on a
 * multiple of the pitch from the start of the buffer, where the run will be. */
static void sands_vl_align(uint32_t stride)
{
    uint32_t base = (s_ng.vertex_offset + 127u) & ~127u;
    s_ng.queued_bytes = sands_vl_round(base + s_ng.queued_bytes, stride) - base;
}
'''


def native(text):
    """nv2a_hw_native.inc, after every other edit."""
    text = edit(text, '#include "fast_ps.h"\n', '#include "fast_ps.h"\n' + SWITCH)
    text = edit(text, 'static void ng_draw_state(NgSurface *s, SDL_GPUTexture *depth, NgDraw *out);\n',
                GLUE + 'static void ng_draw_state(NgSurface *s, SDL_GPUTexture *depth, NgDraw *out);\n')
    # The draw's layout stands for its pitch wherever draws are compared.
    text = edit(text, '    stride = slots * 16;\n    if ((uint64_t)n * stride > HW_VB_BYTES || ',
                '    stride = slots * 16;\n'
                '    const uint32_t layout = sands_vl_layout(inputs, ninputs), form = layout ? layout : stride;\n'
                '    if (layout) stride = sands_vl_stride(layout);\n'
                '    if ((uint64_t)(n + 1) * stride > HW_VB_BYTES || ')
    text = edit(text, 'ng_resident_key(inputs,ninputs,stride,direct->lo,direct->hi,&resident_key)',
                'ng_resident_key(inputs,ninputs,form,direct->lo,direct->hi,&resident_key)')
    text = edit(text, 'ng_geometry_find(inputs,ninputs,stride,g_nv2a_direct_draw,&geometry_key)',
                'ng_geometry_find(inputs,ninputs,form,g_nv2a_direct_draw,&geometry_key)')
    text = edit(text, '    draw->key.vertex_stride = stride;\n', '    draw->key.vertex_stride = form;\n')
    # Resident vertices.
    # Not more vertices than the record's range holds: of joined strips
    # (pb_join.h) each vertex is named several times.
    text = edit(text, 'ng_resident_reserve(n*stride,n*6)',
                'ng_resident_reserve((direct->hi-direct->lo<n?direct->hi-direct->lo+1u:n)*stride,n*6,stride)')
    text = edit(text, 'static int ng_resident_reserve(uint32_t vertices,uint32_t indices)\n{\n'
                '    uint32_t vertex_at=(s_ng.res_vertex_used+127u)&~127u;\n',
                'static int ng_resident_reserve(uint32_t vertices,uint32_t indices,uint32_t stride)\n{\n'
                '    uint32_t vertex_at=sands_vl_round(s_ng.res_vertex_used,stride);\n')
    # The ring: misses, and a resident draw that found no room for its record.
    text = edit(text, '        ng_queue_reserve(n*stride,n*6+4); /* RE-SoT: only misses consume ring storage. */\n',
                '        ng_queue_reserve((n+1)*stride,n*6+4); /* RE-SoT: only misses consume ring storage. */\n'
                '        sands_vl_align(stride);\n')
    text = edit(text, '            ng_queue_reserve(n*stride,n*6+4);\n            s_direct_res_ring++;\n',
                '            ng_queue_reserve((n+1)*stride,n*6+4);\n            sands_vl_align(stride);\n'
                '            s_direct_res_ring++;\n')
    text = edit(text, '        sands_vfetch_inline_bulk(vout, n, slots, ninputs, plan, sands_u8_unit);\n',
                '        if (layout) sands_vl_bulk(vout, NULL, n, n - 1, ninputs, plan, layout);\n'
                '        else sands_vfetch_inline_bulk(vout, n, slots, ninputs, plan, sands_u8_unit);\n')
    text = edit(text, '        sands_vfetch_indexed_bulk(vout, iout, nv, max_ix, slots, ninputs, plan, sands_u8_unit);\n',
                '        if (layout) sands_vl_bulk(vout, iout, nv, max_ix, ninputs, plan, layout);\n'
                '        else sands_vfetch_indexed_bulk(vout, iout, nv, max_ix, slots, ninputs, plan, sands_u8_unit);\n')
    # Encoding.
    text = edit(text, '(draw->key.vertex_stride ? draw->key.vertex_stride : (uint32_t)sizeof(HwVertex))',
                '(draw->key.vertex_stride ? sands_vl_stride(draw->key.vertex_stride) : (uint32_t)sizeof(HwVertex))')
    text = edit(text, 'vb.pitch = key->vertex_stride ? key->vertex_stride : sizeof(HwVertex);',
                'vb.pitch = key->vertex_stride ? sands_vl_stride(key->vertex_stride) : sizeof(HwVertex);')
    # A location past the last input keeps an alias of the first.
    text = edit(text, 'attrs[i].offset = i*16 < vb.pitch ? i*16 : 0; }\n',
                'attrs[i].offset = i*16 < vb.pitch ? i*16 : 0; }\n'
                '        if (key->vertex_stride & SANDS_VL_MARK) {\n'
                '            static const SDL_GPUVertexElementFormat format[] = {SDL_GPU_VERTEXELEMENTFORMAT_INVALID,\n'
                '                SDL_GPU_VERTEXELEMENTFORMAT_FLOAT, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT3,\n'
                '                SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4, SDL_GPU_VERTEXELEMENTFORMAT_UBYTE4_NORM};\n'
                '            uint32_t at = 0;\n'
                '            for (i = 0; i < 8; i++) {\n'
                '                uint32_t kind = sands_vl_kind(key->vertex_stride, i);\n'
                '                attrs[i].format = format[kind ? kind : sands_vl_kind(key->vertex_stride, 0)];\n'
                '                attrs[i].offset = kind ? at : 0;\n'
                '                at += sands_vl_bytes(kind);\n'
                '            }\n'
                '        }\n')
    return text
