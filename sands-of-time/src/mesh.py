"""Meshes that move, drawn by reference (mesh.h): the places it is joined on at."""
from pathlib import Path


def change(text, old, new, count=1):
    if text.count(old) != count:
        raise ValueError(f'mesh: {text.count(old)} places for {old!r}')
    return text.replace(old, new)


def lifted(text):
    """sound_0004.c, after expand.loops: the routines that write out a mesh and a patch of water."""
    for name in ('sub_000D1700', 'sub_000CFF00'):
        text = change(text, f'void {name}(void)\n{{', f'void {name}_gen(void)\n{{')
    return text


def direct(text):
    """nv2a_direct.inc: a record of vertices may be a mesh."""
    here = Path(__file__).resolve().parent
    text = change(text, '/* Executor thread: what BEGIN, INLINE_ARRAY.. and END would have ended in. */\n',
                  (here / 'mesh_draw.inc').read_text() +
                  '\n/* Executor thread: what BEGIN, INLINE_ARRAY.. and END would have ended in. */\n')
    return change(text, '    s_gpu.prim = direct_prim(token);\n    s_gpu.idx_count = 0; s_gpu.imm_count = 0;\n',
                  '    s_gpu.prim = direct_prim(token);\n    s_gpu.idx_count = 0; s_gpu.imm_count = 0;\n'
                  '    if (s_gpu.prim == SANDS_MESH_PRIM) {\n        s_gpu.prim = NV_PRIM_TRIANGLES;\n        draw_mesh((const SandsMeshDraw *)data);\n'
                  '        s_gpu.prim = 0; s_gpu.inline_count = 0;\n        direct_slot_free(token, data);\n        return;\n    }\n')


def batch(text):
    """nv2a_hw_native.inc: its distinct corners go where a list's would."""
    text = change(text, '#include "compact.h"\n', '#include "compact.h"\n#include "mesh.h"\n'
                  'static const SandsMeshDraw *s_sands_mesh; /* the mesh being drawn, NULL: a list as any other */\n')
    text = change(text, '        ng_queue_reserve((n+1)*stride,n*6+4); /* RE-SoT: only misses consume ring storage. */\n',
                  '        if (s_sands_mesh) ng_queue_reserve((s_sands_mesh->mesh->unique+1)*stride,n*2+4);\n'
                  '        else ng_queue_reserve((n+1)*stride,n*6+4); /* RE-SoT: only misses consume ring storage. */\n')
    text = change(text, '    if (s_gpu.inline_active) {\n        if (layout) sands_vl_bulk(vout, NULL, n, n - 1, ninputs, plan, layout);\n',
                  '    if (s_sands_mesh) {\n        sands_mesh_fill(vout, s_sands_mesh, layout, ninputs, plan);\n        nv = s_sands_mesh->mesh->unique;\n'
                  '    } else if (s_gpu.inline_active) {\n        if (layout) sands_vl_bulk(vout, NULL, n, n - 1, ninputs, plan, layout);\n')
    return change(text, '''        iout[ni + 2] = remap[s_gpu.idx[z]]; } ni += 3; } while (0)
    switch (s_gpu.prim) {
''', '''        iout[ni + 2] = remap[s_gpu.idx[z]]; } \\
        /* Two corners in one: how strips are joined. It shows nothing. */ \\
        if (s_gpu.inline_active || (iout[ni] != iout[ni + 1] && iout[ni + 1] != iout[ni + 2] && iout[ni] != iout[ni + 2])) ni += 3; \\
        } while (0)
    if (s_sands_mesh) memcpy(iout, sands_mesh_places(s_sands_mesh->mesh), (size_t)(ni = n) * 2);
    else switch (s_gpu.prim) {
''')


FILES = {'nv2a_direct.inc': direct, 'nv2a_hw_native.inc': batch}
