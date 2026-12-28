"""What the title counts in frames goes by time: flames, ropes, water (pace.inc). For the three games on this engine.

text(game) is the C for target_hooks.c, HOOKED(game) the routines it stands in for,
lift(text, game) the change inside the update of particles."""
import re
from pathlib import Path

HERE = Path(__file__).resolve().parent
A = {
    # clock and the seconds of a frame before and after slow motion; the step of a rope, where the object has it, its
    # count of points, the pull; the push and its argument; the step of a patch of water and its seconds
    'sot': dict(clock=0xDB740, real=0x470D70, step=0x470D74, rope=0x5A390, at=8, count=0x30, pull=0x4419E8,
                push=0x5D250, vector='g_esi', water=0x51C00, water_step=0x4640E0),
    'ww': dict(clock=0xDA5F0, real=0x842668, step=0x84266C, rope=0x7F220, at=0xC, count=0x40, pull=0x5AACF4,
               push=0x82B70, vector='GMEM32(g_esp + 4u)', water=0x75E10, water_step=0x5DB338),
    't2t': dict(clock=0xDB340, real=0x5F0754, step=0x5F0758, rope=0x74DA0, at=0xC, count=0x40, pull=0x5AAA14,
                push=0x77F30, vector='GMEM32(g_esp + 4u)', water=0x71820, water_step=0x5D64F0),
}
# The update of particles: where a sprite's picture is looked at and where that is over; the emitter, how many pictures, the delay.
SPRITE = {
    'sot': dict(fn=0x3033E0, start=0x3035A6, end=0x3036C7, emitter='ebx', pictures='MEM8(esp + 0x13)', delay=0xF2, time='MEMF(0x470D74)'),
    'ww': dict(fn=0x39F5F0, start=0x39FAAC, end=0x39FC09, emitter='ebx', pictures='MEM8(esp + 0x4F)', delay=0x12E,
               call=('ecx = MEM32(esp + 0x134)', 0x39FBCA, 0x6C760)),
    't2t': dict(fn=0x42E0B0, start=0x42E57C, end=0x42E6CE, emitter='ebx', pictures='MEM8(esp + 0x2F)', delay=0x12E,
                call=('edx = MEM32(esp + 0x134)', 0x42E68F, 0x67A90)),
}


def HOOKED(game):
    return ['sub_%08X' % A[game][k] for k in ('clock', 'rope', 'push', 'water')]


def text(game):
    a = A[game]
    names = {}
    for name in ('clock', 'rope', 'push', 'water'):
        names['PACE_' + name.upper()] = 'sub_%08X' % a[name]
        names['PACE_' + name.upper() + '_GEN'] = 'sub_%08X_gen' % a[name]
    names.update({'PACE_' + k: '0x%08Xu' % a[v] for k, v in (('REAL', 'real'), ('STEP', 'step'), ('ROPE_AT', 'at'), ('ROPE_COUNT', 'count'),
                                                            ('PULL', 'pull'), ('WATER_STEP', 'water_step'))})
    names['PACE_PUSH_AT'] = a['vector']
    code = (HERE / 'pace.inc').read_text()
    return re.sub(r'\bPACE_[A-Z_]+\b', lambda k: names[k[0]], code)


def lift(source, game):
    """The lifted file with the update of particles, or the same text."""
    s = SPRITE[game]
    if 'void sub_%08X(void)\n{' % s['fn'] not in source:
        return source, 0
    label, end = 'loc_%08X: ;\n' % s['start'], 'loc_%08X' % s['end']
    if source.count(label) != 1 or source.count(end + ': ;\n') != 1:
        raise ValueError(f'pace: the sprites of {game}')
    if 'call' in s:
        first, back, fn = s['call']
        time = (f'        {first};\n        PUSH32(esp, 0x{back:08X}u); RECOMP_ABI_CALL(0x{fn:08X}u, sub_{fn:08X}); /* call 0x{fn:08X} */\n'
                '        sands_sprite_time((float)fp_top()); fp_pop();\n')
    else:
        time = f'        sands_sprite_time({s["time"]});\n'
    e = s['emitter']
    new = (label + '    extern uint32_t g_sands_ticks;\n    extern void sands_sprite_time(float);\n'
           '    extern void sands_sprite(uint32_t, uint32_t, uint32_t, uint32_t);\n'
           f'    if (!g_sands_ticks) goto {end};\n'
           f'    if (MEM8({e} + 0x{s["delay"]:X})) {{\n{time}    }}\n'
           f'    sands_sprite(ebp, MEM32({e} + 0x18), {s["pictures"]}, MEM8({e} + 0x{s["delay"]:X}));\n    goto {end};\n')
    return source.replace(label, new), 1
