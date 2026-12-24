"""Lists of corners kept with their records (lists.h): the places it is joined on at."""
from mesh import change


def header(text):
    """nv2a_direct.h: a record's draw keeps its list."""
    text = change(text, '#include "writetrack.h"\n', '#include "writetrack.h"\n#include "lists.h"\n')
    return change(text, '    NvDirectResident resident; /* executor thread only */\n',
                  '    NvDirectResident resident; /* executor thread only */\n'
                  '    SandsList *list;           /* Sands: the same, NULL until its vertices are known to move (lists.h) */\n')


def direct(text):
    """nv2a_direct.inc: it goes with the record."""
    text = change(text, '        free(r->draws[i].draw.resident.source);\n',
                  '        free(r->draws[i].draw.resident.source); free(r->draws[i].draw.list);\n')
    text = change(text, '        free(r->draw.resident.source);\n', '        free(r->draw.resident.source); free(r->draw.list);\n')
    return change(text, '    fprintf(stderr, "[DIRECT] resident: %llu hits',
                  '    fprintf(stderr, "[DIRECT] lists kept: %u, %u of them a whole range; %llu draws from them, %llu corners, %llu places\\n",\n'
                  '        s_sands_lists.kept, s_sands_lists.whole, (unsigned long long)s_sands_lists.draws,\n'
                  '        (unsigned long long)s_sands_lists.corners, (unsigned long long)s_sands_lists.places);\n'
                  '    fprintf(stderr, "[DIRECT] resident: %llu hits')


def batch(text):
    """nv2a_hw_native.inc, after mesh.batch."""
    text = change(text, '#include "mesh.h"\n', '#include "mesh.h"\n#include "lists.h"\n'
                  'static struct { int on; uint32_t kept, whole; uint64_t draws, corners, places; } s_sands_lists = {.on = -1};\n')
    text = change(text, '        else ng_queue_reserve((n+1)*stride,n*6+4); /* RE-SoT: only misses consume ring storage. */\n',
                  '        else if (sands_list) ng_queue_reserve((sands_list->unique+1)*stride,sands_list->places*2+4);\n'
                  '        else ng_queue_reserve((n+1)*stride,n*6+4); /* RE-SoT: only misses consume ring storage. */\n')
    text = change(text, '    if(direct && !resident) s_direct_res_ring++;\n',
                  '    if(direct && !resident) s_direct_res_ring++;\n'
                  '    if (s_sands_lists.on < 0) { const char *e = getenv("SANDS_LISTS"); s_sands_lists.on = !(e && *e == \'0\'); }\n'
                  '    const int sands_moves = s_sands_lists.on && direct && !resident && !s_sands_mesh && !s_gpu.inline_active &&\n'
                  '        direct->count == n && direct->resident.changes > NV_DIRECT_MAX_CHANGES;\n'
                  '    const SandsList *const sands_list = sands_moves ? direct->list : NULL;\n'
                  '    SandsList *sands_new = NULL;\n')
    text = change(text, '        nv = s_sands_mesh->mesh->unique;\n    } else if (s_gpu.inline_active) {\n',
                  '        nv = s_sands_mesh->mesh->unique;\n'
                  '    } else if (sands_list) {\n'
                  '        nv = sands_list->unique;\n'
                  '        if (layout) sands_list_fill(vout, sands_list, ninputs, plan, layout);\n'
                  '        else sands_vfetch_indexed_bulk(vout, sands_list->at, nv, sands_list->hi, slots, ninputs, plan, sands_u8_unit);\n'
                  '        s_sands_lists.draws++; s_sands_lists.corners += nv; s_sands_lists.places += sands_list->places;\n'
                  '    } else if (s_gpu.inline_active) {\n')
    text = change(text, '        if (layout) sands_vl_bulk(vout, iout, nv, max_ix, ninputs, plan, layout);\n',
                  '        if (sands_moves) sands_new = sands_list_begin(iout, nv, n);\n'
                  '        if (layout) sands_vl_bulk(vout, iout, nv, max_ix, ninputs, plan, layout);\n')
    text = change(text, '    else switch (s_gpu.prim) {\n',
                  '    else if (sands_list) memcpy(iout, sands_list_places(sands_list), (size_t)(ni = sands_list->places) * 2);\n'
                  '    else switch (s_gpu.prim) {\n')
    return change(text, '#undef NG_IDX\n    if(resident && ni) {\n',
                  '#undef NG_IDX\n'
                  '    if (sands_new) {\n        direct->list = sands_list_end(sands_new, iout, ni);\n'
                  '        s_sands_lists.kept++; s_sands_lists.whole += direct->list->whole;\n    }\n'
                  '    if(resident && ni) {\n')


FILES = {'nv2a_direct.h': header, 'nv2a_direct.inc': direct, 'nv2a_hw_native.inc': batch}
