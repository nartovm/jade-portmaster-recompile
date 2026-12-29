"""Single draws that cannot change a pixel are left out (cull.h, cull.inc)."""


# For a mesh.h that does not include cull.h: the ports of the other two games.
PAST = '''#ifndef SANDS_CULL_PAST
#define SANDS_CULL_PAST
typedef struct { uint32_t hidden, seen, run; } SandsCullPast;          /* cull.h */
#endif
'''


def once(text, old, new):
    if text.count(old) != 1:
        raise ValueError(f'cull: {text.count(old)} places for {old[:90]!r}')
    return text.replace(old, new)


def direct_h(text):
    text = once(text, '#include "writetrack.h"\n', '#include "writetrack.h"\n#include "cull.h"\n')
    text = once(text, 'typedef struct NvDirectResident {\n',
                'typedef struct NvDirectResident {\n    float box[6];             /* Sands: of its vertices, in their own coordinates (cull.inc) */\n'
                '    uint8_t boxed;            /* 0 not looked at, 1 there is one, 2 there is none */\n'
                '    uint32_t cut;             /* a number for the vertices the box is of */\n')
    return once(text, 'typedef struct {\n    uint32_t prim, count;\n    uint16_t lo, hi;\n',
                'typedef struct {\n    uint32_t prim, count;\n    uint16_t lo, hi;\n'
                '    SandsCullPast past;       /* Sands: whether something hid it */\n'
                '    uint16_t front;           /* the triangle that last showed its front */\n'
                '    uint16_t part;            /* and the smaller box that was last seen */\n'
                '    SandsCullBack back;       /* last view that saw only backs */\n')


def native(text):
    text = once(text, 'static int ng_draw_program_batch(void)\n{\n    static uint32_t stamp',
                '#include "cull.inc"\nstatic int ng_draw_program_batch(void)\n{\n    static uint32_t stamp')
    text = once(text, '    if ((uint64_t)(n + 1) * stride > HW_VB_BYTES || (uint64_t)n * 6 + 4 > HW_IB_BYTES) return 0;\n'
                      '    /* The same CPU checks hw_draw_program_batch makes',
                '    if ((uint64_t)(n + 1) * stride > HW_VB_BYTES || (uint64_t)n * 6 + 4 > HW_IB_BYTES) return 0;\n'
                '    if (s_elem_now) sands_elem_learn(direct);\n'
                '    if (direct && direct->resident.boxed == 1 && sands_cull_draw(direct, inputs, ninputs, form)) return 1;\n'
                '    if (s_sands_mesh && sands_cull_mesh(s_sands_mesh)) return 1;\n'
                '    /* The same CPU checks hw_draw_program_batch makes')
    text = once(text, '    if (sands_draws_nothing()) return 1;\n', '    if (sands_draws_nothing()) { s_elem_empty++; return 1; }\n')
    text = once(text, '            reused=1; resident=1;\n',
                '            reused=1; resident=1;\n'
                '            if(!direct->resident.boxed) sands_cull_box(&direct->resident,direct->lo,direct->hi);\n')
    a = text.index('static int ng_resident_store(')
    b = text.index('    uint32_t bytes=0;\n', a)
    text = text[:b] + '    r->boxed=0;\n' + text[b:]
    text = once(text, 'static void ng_clear(uint32_t param)\n{\n', 'static void ng_clear(uint32_t param)\n{\n    /* The view clears the depth itself before its walls; after them something else begins. */\n    if (param & 1 && s_cull.now && s_cull.ended) { s_cull.now = NULL; s_cull.cleared++; }\n')
    text = once(text, '    sands_late_aside(B, brief, order, ready, reference_draw, counted);\n', '    sands_late_aside(B, brief, order, ready, reference_draw, counted);\n    sands_cull_last(B, brief, order);\n')
    return once(text, 'sands_faint_stats();', 'sands_faint_stats(); sands_cull_stats();')


FILES = {'nv2a_direct.h': direct_h, 'nv2a_hw_native.inc': native}
