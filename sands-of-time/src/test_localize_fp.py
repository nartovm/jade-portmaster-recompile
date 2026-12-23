"""Execute both versions of the A35 lift on the host, including two-NaN cases."""
from pathlib import Path
import re
import subprocess
import tempfile

import localize
import localize_fp
from test_localize import GEN, HERE, LOCAL, MINIMAL

CASES = {
    'unsorted/unsorted_0000.c': ['00030950'],
    'unsorted/unsorted_0005.c': ['00091E00'],
    'unsorted/unsorted_0007.c': ['000DF500', '000DF700', '000DFF40', '000E16E0',
                                  '000E17C0', '000E0EF0'],
    'xdk/d3d8/d3d8_0000.c': ['0036CC00', '0036F380'],
    'xdk/libc/libc_0000.c': ['0034E3BB'],
}
PROBE = r'''
extern void (*fp_hook)(void);
void sub_0000000F(void)
{
    // A signaling NaN must quiet at the two conversions. The intervening
    // volatile store prevents the original compiler from cancelling them.
    int first = g_fp_top;
    g_fp_stack[first] = g_xmm2.f[0];
    MEM32(g_esp + 12) = g_eax;
    g_xmm4.f[1] = (float)g_fp_stack[first];
    MEM32(g_esp + 16) = g_xmm4.u[1];
    g_fp_top = (first + 7) & 7;
    g_fp_stack[g_fp_top] = g_fp_stack[first] * g_xmm2.d[0];
    MEM32(g_esp) = g_xmm0.u[0];
    g_fp_cmp = g_fp_stack[g_fp_top] < 0 ? -1 : 1;
    g_fp_cc = g_fp_cmp < 0 ? 0x100 : 0x4000;
    g_xmm0.f[0] += g_xmm2.f[0];
    MEM32(g_ecx) = g_xmm0.u[0];
    if (g_eax & 1) g_xmm0.u[2] ^= MEM32(g_edx);
    g_fp_control_word ^= 0x400;
    fp_hook();
    for (unsigned i = 0; i < 10; ++i) {
        int j = (g_fp_top + 7) & 7;
        g_fp_stack[j] = g_fp_stack[g_fp_top] + g_xmm0.d[i & 1];
        g_fp_top = j;
        MEM32(g_ecx + i*4) = g_xmm0.u[i & 3] ^ g_fp_cc;
    }
#ifdef LIFTED
    g_fp_stack[first] = recomp_frndint(g_fp_stack[first], g_fp_control_word);
    MEM32(g_esp + 4) = (uint32_t)recomp_fist(g_xmm1.d[0], g_fp_control_word, 32);
#endif
    g_esp += 4;
}
'''

# Lower the ordered AArch64 operations to ordered SSE on BOTH sides. Leaving
# x86 instruction selection free to pick the destination of a two-address
# ADD/MUL would test x86 register allocation instead of the A35 operand order.
# Keep the entire IR of each function, including volatile accesses and calls.
T = r'(double|float|<2 x float>|<4 x float>)'
ARM = re.compile(r'= call ' + T + r' asm "f(add|mul) ([^"]+)", "=w,w,w"\(\1 ([^,]+), \1 ([^)]+)\)')
BIN = re.compile(r'  (%\d+) = f(add|mul) ' + T + r' ([^,\n]+), ([^\n]+)')


def host_ir(ir, names, prefix):
    def decode(m):
        t, op, args, a, b = m.groups()
        fmt = {'float': '${%d:s}', 'double': '${%d:d}', '<2 x float>': '${%d}.2s',
               '<4 x float>': '${%d}.4s'}[t]
        assert args == ', '.join(fmt % i for i in range(3)), args
        return f'= f{op} {t} {a}, {b}'

    def ordered(m):
        out, op, t, a, b = m.groups()
        suffix = {'float': 'ss', 'double': 'sd'}.get(t, 'ps')
        insn = f'asm "{op}{suffix} $2, $0", "=x,0,x"'
        if t == '<2 x float>':
            # x86 has no 64-bit packed float register class. Carry the low
            # two lanes in an XMM register as 64 raw bits.
            tmp = '%pair' + out[1:]
            return (f'  {tmp}a = bitcast {t} {a} to double\n'
                    f'  {tmp}b = bitcast {t} {b} to double\n'
                    f'  {tmp} = call double {insn}(double {tmp}a, double {tmp}b)\n'
                    f'  {out} = bitcast double {tmp} to {t}')
        return f'  {out} = call {t} {insn}({t} {a}, {t} {b})'

    ir = BIN.sub(ordered, ARM.sub(decode, ir))
    assert not re.search(r' = (fadd|fmul) | asm "f', ir)
    ir = re.sub(r' "target-(?:cpu|features)"="[^"]+"', '', ir)
    for name in names:
        ir = ir.replace('@' + name + '(', '@' + prefix + '_' + name + '(')
    return ir


def check(tmp, lifted, base=False):
    """base: the routines as built, already with localize.py's local base."""
    header = MINIMAL
    names = ['sub_0000000F']
    source = PROBE
    flags = ['-std=gnu11', '-O2', '-fsigned-char', '-ffp-contract=off',
             '-fwrapv', '-fno-strict-aliasing', f'-I{HERE}', '-I.', '-DFP_DIFF', '-Wno-parentheses-equality']
    cross = ['-target', 'aarch64-linux-gnu', '-mcpu=cortex-a35']
    if lifted:
        flags.append('-DLIFTED')
        cross.append(f'--sysroot={LOCAL / "deps/host"}')
        (tmp / 'sands_regs.h').write_bytes((HERE / 'regs.h').read_bytes())
        header = '#define RECOMP_GENERATED_CODE\n' + localize.lift_types((GEN / 'recomp_types.h').read_text())
        header += 'void sub_000DFF40(void), sub_000E1620(void), sub_000915F0(void), sub_0034E2D3(void);\n'
        for rel, addresses in CASES.items():
            text = localize.optimise((GEN / rel).read_text(), fp=base)
            for addr in addresses:
                name = 'sub_' + addr
                # FLDCW and the two lifts now dispatched to native hooks
                # are controls. test_geometry.py covers their replacements.
                assert name in localize_fp.HOT or addr in {'0034E3BB', '000E0EF0', '0036CC00', '0036F380'}
                names.append(name)
                fn = localize.extract(text, name)
                assert ('sands_base_' in fn) == base, name
                source += localize.BEGIN + fn + localize.END if base else fn
        if base:
            header += localize.GUEST
    else:
        cross.append('-ffreestanding')
    (tmp / 'cases.inc').write_text(''.join(f'CASE({n})\n' for n in names))
    (tmp / 'lift.c').write_text(header + source)
    for prefix in ['before', 'after']:
        plugin = [] if prefix == 'before' else ['-fpass-plugin=./fp.so']
        ir = subprocess.check_output(['clang-21', *flags, *cross, *plugin, '-S', '-emit-llvm',
                                      'lift.c', '-o', '-'], cwd=tmp, text=True)
        if plugin:
            assert ' asm "f' in ir, 'FP pass did not run'
            assert ir.count('load volatile ') == original.count('load volatile ')
            assert ir.count('store volatile ') == original.count('store volatile ')
            assert ir.count(' load ') < original.count(' load ')
        else:
            original = ir
        subprocess.run(['llc-21', '-O2', '-mtriple=x86_64-linux-gnu', '-mcpu=x86-64',
                        '-filetype=obj', '-relocation-model=pic', '-o', prefix + '.o', '-'],
                       cwd=tmp, input=host_ir(ir, names, prefix), text=True, check=True)
    subprocess.run(['clang-21', *flags, 'before.o', 'after.o', str(HERE / 'test_localize.c'),
                    '-o', 'diff', '-lm'], cwd=tmp, check=True)
    subprocess.run(['./diff'], cwd=tmp, check=True)


if __name__ == '__main__':
    with tempfile.TemporaryDirectory(dir=LOCAL) as directory:
        tmp = Path(directory)
        localize_fp.build(tmp / 'fp.so', localize_fp.HOT | {'sub_0000000F'})
        check(tmp, False)
        if (GEN / 'recomp_types.h').exists():
            check(tmp, True)
            check(tmp, True, base=True)
        else:
            print('test_localize_fp: no local/lift/gen, retail cases skipped')
