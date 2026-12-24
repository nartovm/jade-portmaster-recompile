"""The constants of fragment programs in a pool (pcpool.inc): nv2a_hw_native.inc and
its parts keep a pointer where a draw had the block itself."""
import re


def change(text, old, new, count=1):
    if text.count(old) != count:
        raise ValueError(f'pcpool: {text.count(old)} places for {old!r}')
    return text.replace(old, new)


def pointers(text):
    text = re.sub(r'&(\w+(?:->|\.))pc\b(?![\w.\[])', r'\1pc', text)
    return re.sub(r'\b(\w+(?:->|\.))pc\.', r'\1pc->', text)


def batch(text):
    """nv2a_hw_native.inc."""
    text = pointers(text)
    text = change(text, '    HwPsConst pc;\n} NgDraw;\n', '    HwPsConst *pc;                          /* pcpool.inc */\n} NgDraw;\n')
    text = change(text, '    uint32_t ccount, pcount, c_gen, p_gen;\n',
                  '    uint32_t ccount, pcount, c_gen, p_gen;\n    HwPsConst *pcpool;                      /* pcpool.inc: NG_PC_POOL places, those used, the bytes of the last */\n'
                  '    uint32_t pccount, pcbytes;\n')
    text = change(text, '#define NG_DRAW_QUEUE 1024\n', '#define NG_DRAW_QUEUE 1024\n#define NG_PC_POOL (2 * NG_DRAW_QUEUE) /* one a draw, one more for a draw changed after it was queued */\n')
    text = change(text, '    s_ng.ppool = calloc(NG_DRAW_QUEUE,sizeof *s_ng.ppool);\n',
                  '    s_ng.ppool = calloc(NG_DRAW_QUEUE,sizeof *s_ng.ppool);\n    s_ng.pcpool = calloc(NG_PC_POOL,sizeof *s_ng.pcpool);\n')
    text = change(text, '!s_ng.cpool || !s_ng.ppool)\n', '!s_ng.cpool || !s_ng.ppool || !s_ng.pcpool)\n')
    text = change(text, 'free(s_ng.cpool); free(s_ng.ppool);', 'free(s_ng.cpool); free(s_ng.ppool); free(s_ng.pcpool); s_ng.pcpool = NULL;')
    # the draws themselves
    text = change(text, '\n} s_ng;\n', '\n} s_ng;\n#include "pcpool.inc"\n')
    text = change(text, '    ng_constants(s,&draw.vc,draw.pc,draw.textures,sands_fast_const_enabled() ? simple : 0);\n',
                  '    draw.pc = sands_pc_begin(sizeof(HwPsConst));\n    ng_constants(s,&draw.vc,draw.pc,draw.textures,sands_fast_const_enabled() ? simple : 0);\n')
    text = change(text, '    s_ng.queued[s_ng.queued_count++] = draw;\n', '    draw.pc = sands_pc_keep(sizeof(HwPsConst));\n    s_ng.queued[s_ng.queued_count++] = draw;\n')
    text = change(text, '    memset(draw, 0, fast_simple ? offsetof(NgDraw, pc) + SANDS_PS_SIMPLE : sizeof *draw);\n',
                  '    const uint32_t constants = fast_simple ? SANDS_PS_SIMPLE : sizeof(HwPsConst);\n    memset(draw, 0, sizeof *draw);\n    draw->pc = sands_pc_begin(constants);\n')
    text = change(text, '        draw->count=nv; draw->index_count=ni; /* RE-SoT: cache hits retain their absolute ranges. */\n',
                  '        draw->count=nv; draw->index_count=ni; /* RE-SoT: cache hits retain their absolute ranges. */\n        draw->pc = sands_pc_keep(constants);\n')
    text = change(text, '    d = &s_ng.queued[s_ng.queued_count];\n    memset(d, 0, sizeof *d);\n',
                  '    d = &s_ng.queued[s_ng.queued_count];\n    memset(d, 0, sizeof *d);\n    d->pc = sands_pc_new();\n', 2)
    # the encoder
    text = change(text, '            size_t pc = offsetof(NgDraw, pc) + (reads[order[oi + 2]] ? SANDS_PC_ALPHA_FLOOR & ~63u : 0);\n'
                        '            for (size_t at = pc; at < pc + 128; at += 64) __builtin_prefetch(ahead + at);\n',
                  '            const uint8_t *constants = (const uint8_t *)((const NgDraw *)ahead)->pc;\n'
                  '            size_t pc = reads[order[oi + 2]] ? SANDS_PC_ALPHA_FLOOR & ~63u : 0;\n'
                  '            if (constants != (const uint8_t *)draw->pc) for (size_t at = pc; at < pc + 128; at += 64) __builtin_prefetch(constants + at);\n')
    text = change(text, '        if (!s_ng.pc_valid || (reads[i] ? sands_fast_ps_changed(cur_pc,s_ng.pushed_pcbytes,draw->pc,reads[i]) :\n'
                        '                                          sands_ps_changed(cur_pc,s_ng.pushed_pcbytes,draw->pc,pcbytes))) {\n',
                  '        if (!s_ng.pc_valid || !((draw->pc == cur_pc && pcbytes <= s_ng.pushed_pcbytes) ||\n'
                  '                                !(reads[i] ? sands_fast_ps_changed(cur_pc,s_ng.pushed_pcbytes,draw->pc,reads[i]) :\n'
                  '                                             sands_ps_changed(cur_pc,s_ng.pushed_pcbytes,draw->pc,pcbytes)))) {\n')
    return text


FILES = {'nv2a_hw_native.inc': batch}
