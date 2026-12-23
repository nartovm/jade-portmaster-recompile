"""Compile the two variants separately, keeping the runtime opaque to both."""
from pathlib import Path
import subprocess
import tempfile

import localize

HERE = Path(__file__).resolve().parent
LOCAL = HERE.parent / 'local'
GEN = LOCAL / 'lift/gen'

# Still exercise the transformation without the game dump.
MINIMAL = r'''
#include <stddef.h>
#include "regs.h"
extern ptrdiff_t g_xbox_mem_offset;
#define XBOX_PTR(addr) ((uintptr_t)(uint32_t)(addr) + g_xbox_mem_offset)
#define MEM32(addr) (*(volatile uint32_t *)XBOX_PTR(addr))
static inline void XMM_STORE(uint32_t addr, RecompXmm src) {
    for (unsigned i = 0; i < 4; ++i) MEM32(addr + 4*i) = src.u[i];
}
static inline void XMM_STORE_LOW(uint32_t addr, RecompXmm src) {
    MEM32(addr) = src.u[0];
    MEM32(addr + 4) = src.u[1];
}
static inline void XMM_STORE_HIGH(uint32_t addr, RecompXmm src) {
    MEM32(addr) = src.u[2];
    MEM32(addr + 4) = src.u[3];
}
'''
PROBE = r'''void sub_00000000(void)
{
    XMM_STORE(g_ecx, g_xmm2);
    XMM_STORE_HIGH(g_ecx + 16, g_xmm1);
    XMM_STORE_LOW(g_ecx + 24, g_xmm0);
    MEM32(g_ecx) = g_eax;
    g_edx = MEM32(g_edx);
    MEM32(g_esp) = g_edx;
    g_eax = MEM32((uint64_t)g_ecx + 0x100000000ull);
    g_esp += 4;
}
'''

# Includes the actual callees of CD970 except for the two runtime hooks.
CASES = {
    'sound/sound_0004.c': ['sub_000CF790', 'sub_000D2250', 'sub_000CD970'],
    'xdk/libc/libc_0001.c': ['sub_00352400', 'sub_0035244B'],
    'xdk/d3d8/d3d8_0000.c': ['sub_0036E460', 'sub_0036CC00', 'sub_0036F380'],
    'unsorted/unsorted_0007.c': ['sub_000E17C0', 'sub_000E16E0', 'sub_000E0EF0'],
}
# Floating-point arithmetic, including a double read back as integers. The
# operands' order may change, so these are compared without NaN inputs.
# optimise(fp=False) must leave them alone, even between two transformed bodies.
FP_CASES = {'sub_0035244B', 'sub_0036CC00', 'sub_0036F380',
            'sub_000E17C0', 'sub_000E16E0', 'sub_000E0EF0'}


def check(tmp, lifted):
    header = MINIMAL
    bodies = {'sub_00000000': PROBE}
    clang = ['clang-21', '-std=gnu11', '-O2', '-fsigned-char', '-ffp-contract=off',
             '-fwrapv', '-fno-strict-aliasing', f'-I{HERE}', '-I.']
    if lifted:
        (tmp / 'sands_regs.h').write_bytes((HERE / 'regs.h').read_bytes())
        types = (GEN / 'recomp_types.h').read_text()
        localize.check_guest_helpers(types)
        header = '#define RECOMP_GENERATED_CODE\n' + localize.lift_types(types)
        callee = localize.extract((GEN / 'xdk/xdk_0001.c').read_text(), 'sub_003496CC')
        (tmp / 'callee.c').write_text(header + callee)
        clang += ['-DLIFTED', 'callee.c']
        header += 'void sub_003496CC(void); void sub_000E1620(void);\n'
        for rel, names in CASES.items():
            source = (GEN / rel).read_text()
            full, partly = localize.optimise(source), localize.optimise(source, fp=False)
            for name in names:
                fn = localize.extract(source, name)
                assert localize.extract(full, name) != fn, name
                assert (localize.extract(partly, name) == fn) == (name in FP_CASES), name
                if name == 'sub_0035244B':
                    # The port already localises this frame in both builds.
                    fn = localize.ROUND24 + localize.localize(fn, name, ['sub_003496CC'])
                bodies[name] = fn
    original = ''.join(bodies.values())
    optimised, partly = localize.optimise(original), localize.optimise(original, fp=False)
    for name in bodies:
        fn = localize.extract(original, name)
        assert localize.extract(optimised, name) != fn, name
        assert (localize.extract(partly, name) == fn) == (name in FP_CASES), name
    for prefix, body in [('before', original), ('after', optimised)]:
        names = ''.join(f'#define {n} {prefix}_{n}\nvoid {n}(void);\n' for n in bodies)
        (tmp / (prefix + '.c')).write_text(header + names + body)
    (tmp / 'cases.inc').write_text(''.join(f'CASE({n})\n' for n in bodies))
    (tmp / 'fp.inc').write_text(''.join(f'"{n}",\n' for n in bodies if n in FP_CASES))
    subprocess.run(clang + ['before.c', 'after.c', str(HERE / 'test_localize.c'),
                           '-o', 'diff', '-lm'], cwd=tmp, check=True)
    subprocess.run(['./diff'], cwd=tmp, check=True)


if __name__ == '__main__':
    with tempfile.TemporaryDirectory(dir=LOCAL) as directory:
        check(Path(directory), False)
        if (GEN / 'recomp_types.h').exists():
            check(Path(directory), True)
        else:
            print('test_localize: no local/lift/gen, retail cases skipped')
