"""The title's Direct3D by hand (d3d.inc) and what the executor does with it.

rePOP's target_hooks.c has a part for the calls that draw and set state, some
75 routines. Its place is taken by d3d.inc. The other half is here: the
executor takes programs and colour stages by their numbers (kept.h), the
description of the vertices ready to use, and remembers with a program what it
has worked out about it."""

from pathlib import Path
import re

FIRST = '/* -- Graphics calls without the pushbuffer (docs/DIRECT-RENDERER.md) --\n'
AFTER = "/* sub_00352302 is D3DX's SSE 4x4 matrix multiply"
LINES = 1695


def change(text, old, new, count=1):
    if text.count(old) != count:
        raise ValueError(f'direct3d: {text.count(old)} places for {old!r}')
    return text.replace(old, new)


def hooks(text):
    """target_hooks.c: the routines themselves."""
    a, b = text.index(FIRST), text.index(AFTER)
    if text.count(FIRST) != 1 or text.count(AFTER) != 1 or text[a:b].count('\n') != LINES - 1:
        raise ValueError(f'direct3d: another set of routines, {text[a:b].count(chr(10))} lines')
    return (text[:a] + '#include "../../port/third_party/xboxrecomp/src/kernel/nv2a_direct.h"\n#include "d3d.inc"\n\n' + text[b:])


# Routines that rePOP left to the lifted code (sub_00376920 is in another file: prepare.py).
NEW = ('sub_0036A9D0', 'sub_0036AC30', 'sub_0036BC50', 'sub_0036EC50', 'sub_0036EEF0', 'sub_0036FF30')


def lifted(text):
    """The library as it was lifted: those bodies stay under another name."""
    for name in NEW:
        text = change(text, f'void {name}(void)\n{{', f'void {name}_gen(void)\n{{')
    return text


def records(text):
    """nv2a_direct.inc."""
    text = change(text, 'static SandsRecords s_records;\nstatic _Thread_local char s_records_mine;\nstatic const void *s_records_writer;\n',
                  '/* d3d.inc writes into the ring itself. */\n#include "kept.h"\n'
                  'SandsRecords g_sands_records;\n_Thread_local char g_sands_records_mine;\nconst void *g_sands_records_writer;\n'
                  'volatile LONG g_sands_flips_done;\n'
                  '#define s_records g_sands_records\n#define s_records_mine g_sands_records_mine\n'
                  '#define s_records_writer g_sands_records_writer\n#define s_direct_flips_done g_sands_flips_done\n')
    text = change(text, 'static volatile LONG s_direct_flips_issued, s_direct_flips_done;\n', 'static volatile LONG s_direct_flips_issued;\n')
    text = change(text, 'static void direct_execute_vertex_state(uint32_t token)\n{\n    uint32_t *data;\n',
                  '''_Static_assert(sizeof s_gpu.attr == 256 && offsetof(VertexAttr, type) == 4 && offsetof(VertexAttr, size) == 8 &&
               offsetof(VertexAttr, stride) == 12, "d3d_input describes the vertices so");
static void direct_execute_vertex_state(uint32_t token)
{
    uint32_t *data;
    if (token & SANDS_KEPT_TOKEN) {          /* ready to use (d3d.inc) */
        token &= ~SANDS_KEPT_TOKEN;
        data = direct_data(token);
        memcpy(s_gpu.attr, data, sizeof s_gpu.attr);
        direct_slot_free(token, data);
        return;
    }
''')
    text = change(text, 'static void direct_execute_fixed_combiner(uint32_t token)\n{\n    uint32_t *data;\n',
                  '''_Static_assert(offsetof(Nv2aCombiner, factor0) == (SANDS_COLOUR_WORDS - 1) * 4 && !offsetof(Nv2aCombiner, color_icw) &&
               offsetof(Nv2aCombiner, alpha_icw) == 32 && offsetof(Nv2aCombiner, color_ocw) == 64, "colours are kept so");
static void direct_execute_fixed_combiner(uint32_t token)
{
    uint32_t *data;
    if (token & SANDS_KEPT_TOKEN) {
        data = g_sands_kept.colour[token & ~SANDS_KEPT_TOKEN];
        memcpy(&s_gpu.rc, data, (SANDS_COLOUR_WORDS - 1) * 4);
        s_gpu.rc.control = data[SANDS_COLOUR_WORDS - 1];
        s_gpu.rc_seen = 1;
        return;
    }
''')
    # Only the title's thread changes the two tables, so what it finds there
    # unchanged needs no lock; the executor takes a record away only after the
    # title has put it on the list of the dead.
    text = change(text, '''    if (!nv2a_direct_mode()) return 0;
    if (!count || count > NV_MAX_INDICES) { s_direct_long++; return 0; }
    EnterCriticalSection(&s_direct_lock);
''', '''    if (s_direct_modeval <= 0 && !nv2a_direct_mode()) return 0;
    if (!count || count > NV_MAX_INDICES) { s_direct_long++; return 0; }
    r = s_direct_bucket[((indices_va >> 1) ^ (count * 2654435761u)) % NV_DIRECT_BUCKETS];
    while (r && (r->va != indices_va || r->draw.count != count || r->draw.prim != prim)) r = r->next;
    if (r && direct_same(&r->track, indices_va, r->indices, guest, count * 2)) {
        __atomic_fetch_add(&r->pending, 1, __ATOMIC_RELAXED);
        s_direct_tokens++;
        return r->slot;
    }
    EnterCriticalSection(&s_direct_lock);
''')
    text = change(text, '''    if (nv2a_direct_mode() <= 0 || !words || words > NV_DIRECT_PB_MAX_WORDS) return 0;
    EnterCriticalSection(&s_direct_lock);
''', '''    if ((s_direct_modeval <= 0 && nv2a_direct_mode() <= 0) || !words || words > NV_DIRECT_PB_MAX_WORDS) return 0;
    for (r = s_direct_pb_bucket[b]; r && (r->va != va || r->words != words); r = r->next) {}
    if (r && direct_same(&r->track, va, r->data, guest, words * 4)) {
        __atomic_fetch_add(&r->pending, 1, __ATOMIC_RELAXED);
        s_direct_pb_runs++;
        return r->slot;
    }
    EnterCriticalSection(&s_direct_lock);
''')
    return text


def executor(text):
    """nv2a_pb_exec.c."""
    text = change(text, '    case NV097_RESOT_DIRECT_START:\n        nv2a_vsh_set_start_slot(param);\n        break;\n',
                  '    case NV097_RESOT_DIRECT_START:\n        if (param & SANDS_KEPT_START) nv2a_vsh_use(g_sands_kept.program[param & ~SANDS_KEPT_START]);\n'
                  '        else nv2a_vsh_set_start_slot(param);\n        break;\n')
    text = change(text, '    case NV097_RESOT_DIRECT_START: nv2a_vsh_set_start_slot(param); return;\n',
                  '    case NV097_RESOT_DIRECT_START:\n        if (param & SANDS_KEPT_START) nv2a_vsh_use(g_sands_kept.program[param & ~SANDS_KEPT_START]);\n'
                  '        else nv2a_vsh_set_start_slot(param);\n        return;\n')
    text = change(text, 'static int surface_write_refused(uint32_t base, uint32_t bytes, const char *what)\n',
                  '/* Sands: for the title\'s thread (d3d.inc). */\nuint32_t sands_dma_resolve(uint32_t offset) { return dma_resolve(offset); }\n\n'
                  'static int surface_write_refused(uint32_t base, uint32_t bytes, const char *what)\n')
    return text


def interpreter(text):
    """nv2a_vsh_interp.c: the program memory and what is worked out from it. A
    program taken by its number has a generation of its own, the same every
    time, and what was packed for the graphics chip is kept with it."""
    text = change(text, 'static uint32_t s_prog_gen = 1, s_const_gen = 1;\n', '''static uint32_t s_prog_gen = 1, s_const_gen = 1;
/* Sands: the last generation given to words loaded one by one, and the program taken by
 * its number, while the memory holds it (kept.h). Its generation has the highest bit. */
#include "kept.h"
static uint32_t s_prog_fresh = 1;
static SandsProgram *s_kept;
static void program_changed(void) { s_kept = NULL; s_prog_gen = ++s_prog_fresh; }
''')
    text = change(text, '        s_program[s_load_slot][s_load_word] = word;\n        s_prog_gen++;\n',
                  '        s_program[s_load_slot][s_load_word] = word;\n        program_changed();\n')
    text = change(text, '        memcpy(s_program[slot], words, sizeof s_program[slot]);\n        s_prog_gen++;\n',
                  '        memcpy(s_program[slot], words, sizeof s_program[slot]);\n        program_changed();\n')
    text = change(text, '        s_start_slot = slot;\n        s_prog_gen++;\n',
                  '        s_start_slot = slot;\n        s_prog_gen = s_kept && !slot ? 0x80000000u | s_kept->id : ++s_prog_fresh;\n')
    text = change(text, '    vsh_upload_words(s_program,NV2A_VSH_SLOTS,&s_load_slot,&s_load_word,words,count,&s_prog_gen);\n',
                  '    uint32_t before = s_prog_fresh;\n'
                  '    vsh_upload_words(s_program,NV2A_VSH_SLOTS,&s_load_slot,&s_load_word,words,count,&s_prog_fresh);\n'
                  '    if (s_prog_fresh != before) { s_kept = NULL; s_prog_gen = s_prog_fresh; }\n')
    if text.count('s_prog_gen++'):
        raise ValueError('direct3d: another place changes the program')
    text = change(text, 'void nv2a_vsh_set_cxt_write(uint32_t enable)', '''void nv2a_vsh_use(SandsProgram *p)
{
    if (s_kept != p) {
        memcpy(s_program, p->program, p->words * 4);
        s_kept = p;
    }
    s_load_slot = p->words / 4; s_load_word = 0;
    s_start_slot = 0;
    s_prog_gen = 0x80000000u | p->id;
}
SandsProgram *nv2a_vsh_kept(void) { return s_prog_gen >> 31 ? s_kept : NULL; }
const uint32_t (*nv2a_vsh_running(uint32_t *most))[4] { *most = NV2A_VSH_SLOTS - s_start_slot; return (const uint32_t (*)[4])&s_program[s_start_slot]; }
void nv2a_vsh_set_cxt_write(uint32_t enable)''')
    text = change(text, 'uint32_t nv2a_vsh_pack_gpu(const uint32_t **words, const uint8_t **inputs, uint32_t *ninputs)\n{\n',
                  '''uint32_t nv2a_vsh_pack_gpu(const uint32_t **words, const uint8_t **inputs, uint32_t *ninputs)
{
    SandsProgram *kept = nv2a_vsh_kept();
    const int writes = s_cxt_write != 0;
    if (kept && kept->gpu[writes].known) {
        *words = &kept->gpu[writes].packed[0][0]; *inputs = kept->gpu[writes].inputs; *ninputs = kept->gpu[writes].ninputs;
        return kept->gpu[writes].count;
    }
''')
    text = change(text, '    *words = &s_gpu_words[0][0]; *inputs = s_gpu_inputs; *ninputs = s_gpu_ninputs;\n    return s_gpu_count;\n',
                  '''    _Static_assert(sizeof s_gpu_inputs <= sizeof kept->gpu[0].inputs, "inputs");
    if (kept && (kept->gpu[writes].packed = malloc(sizeof s_gpu_words[0] * (s_gpu_count + 1)))) {
        memcpy(kept->gpu[writes].packed, s_gpu_words, sizeof s_gpu_words[0] * s_gpu_count);
        memcpy(kept->gpu[writes].inputs, s_gpu_inputs, sizeof s_gpu_inputs);
        kept->gpu[writes].count = s_gpu_count; kept->gpu[writes].ninputs = s_gpu_ninputs; kept->gpu[writes].known = 1;
        *words = &kept->gpu[writes].packed[0][0]; *inputs = kept->gpu[writes].inputs; *ninputs = s_gpu_ninputs;
        return s_gpu_count;
    }
    *words = &s_gpu_words[0][0]; *inputs = s_gpu_inputs; *ninputs = s_gpu_ninputs;
    return s_gpu_count;
''')
    return text.rstrip('\n') + '\n#include "vsh_place.inc"\n'


def interface(text):
    """nv2a_vsh_interp.h."""
    return change(text, 'uint32_t nv2a_vsh_program_generation(void);\n', '''uint32_t nv2a_vsh_program_generation(void);
#include "kept.h"
void nv2a_vsh_use(SandsProgram *program);               /* Sands: loads it and starts at its beginning */
SandsProgram *nv2a_vsh_kept(void);                      /* the one that would run now, NULL if its words came one by one */
const uint32_t (*nv2a_vsh_running(uint32_t *most))[4];  /* its words, up to the last instruction; no more than `most` */
int nv2a_vsh_place(const float in[NV2A_VSH_INPUTS][4], float pos[4]);   /* only the position (vsh_place.inc) */
uint32_t nv2a_vsh_place_inputs(void);                   /* what it depends on, a bit for each input */
''')


def renderer(text):
    """nv2a_hw_native.inc: the shader of a kept program is kept with it, and its
    packed words serve the encoder where they are."""
    text = change(text, '    if(live && s_ng.last_translated_vs && s_ng.last_translated_generation==generation)\n        return s_ng.last_translated_vs;\n',
                  '    SandsProgram *kept = live ? nv2a_vsh_kept() : NULL;\n'
                  '    if(kept && kept->translated) return (NgTranslatedVertex*)kept->translated;\n'
                  '    if(live && s_ng.last_translated_vs && s_ng.last_translated_generation==generation)\n        return s_ng.last_translated_vs;\n')
    text = change(text, 'if (live) { s_ng.last_translated_generation=generation; s_ng.last_translated_vs=entry; } /* RE-SoT */\n',
                  'if (live) { s_ng.last_translated_generation=generation; s_ng.last_translated_vs=entry; if (kept) kept->translated=entry; } /* RE-SoT */\n', 2)
    text = change(text, '        /* RE-SoT: workers stopped and pipelines released before program entries. */\n',
                  '        /* RE-SoT: workers stopped and pipelines released before program entries. */\n'
                  '        for (uint32_t kept=0;kept<g_sands_kept.programs;kept++) g_sands_kept.program[kept]->translated=NULL;\n')
    text = change(text, '        if (!s_ng.pcount || s_ng.p_gen != pgen || s_ng.p_small != draw->key.small_vsh) { /* RE-SoT */\n',
                  '        const SandsProgram *kept = nv2a_vsh_kept();\n'
                  '        if (kept && words != &kept->gpu[0].packed[0][0] && words != &kept->gpu[1].packed[0][0]) kept = NULL;\n'
                  '        if (!kept && (!s_ng.pcount || s_ng.p_gen != pgen || s_ng.p_small != draw->key.small_vsh)) { /* RE-SoT */\n')
    text = change(text, 'draw->pslot = s_ng.pcount - 1; draw->pcount = pcount;\n',
                  'draw->pslot = kept ? 0x80000000u | kept->id : s_ng.pcount - 1; draw->pcount = pcount;\n')
    text = change(text, '                SDL_PushGPUVertexUniformData(s_ng.cmd,2,B->ppool[draw->pslot],draw->pcount*16);\n',
                  '                const SandsProgram *kept = draw->pslot >> 31 ? g_sands_kept.program[draw->pslot & 0x7FFFFFFFu] : NULL;\n'
                  '                SDL_PushGPUVertexUniformData(s_ng.cmd,2,!kept ? B->ppool[draw->pslot] :\n'
                  '                    kept->gpu[0].count ? kept->gpu[0].packed : kept->gpu[1].packed,draw->pcount*16);\n')
    return text


FILES = {'target_hooks.c': hooks, 'nv2a_direct.inc': records, 'nv2a_pb_exec.c': executor, 'nv2a_vsh_interp.c': interpreter,
         'nv2a_vsh_interp.h': interface, 'nv2a_hw_native.inc': renderer}
