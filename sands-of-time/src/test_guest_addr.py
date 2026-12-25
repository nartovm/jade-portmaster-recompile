"""The late-IR passes: same results on host and AArch64, also at wrapped
addresses; the same registers at every call of random routines; and in real
lifted files the same guest accesses in the same order."""
import os
import random
from pathlib import Path
import re
import subprocess
import tempfile

import fast_entry
import guest_addr

here = Path(__file__).resolve().parent
local = here.parent / 'local'
stage = local / os.getenv('SANDS_STAGE', 'linux-src')
host = local / 'deps/host'
arm = ['--target=aarch64-linux-gnu', '-mcpu=cortex-a35', '--sysroot=' + str(host), '--gcc-toolchain=' + str(host / 'usr')]
opts = ['-std=gnu11', '-O2', '-fwrapv', '-fsigned-char', '-ffp-contract=off', '-fno-strict-aliasing', '-w']


def accesses(ir):
    """Each function's guest accesses, calls and arithmetic on floats, without the names of values."""
    out = {}
    fast = {'sub_' + n for n in re.findall(r'^define [^\n]*@sub_(\w+)\.r\(', ir, re.M)}
    for name, body in re.findall(r'^define [^\n]*@([\w.]+)\([^\n]*\{\n(.*?)^\}', ir, re.M | re.S):
        if name in fast: # leads to name.r and is nothing else
            assert re.fullmatch(r'\s*(?:tail )?call void asm sideeffect "adrp x16, (\w+\.r)\\0A\\09add x16, x16, :lo12:\1\\0A\\09b sands_enter", ""\(\)[^\n]*\n\s*unreachable\s*', body), body
            continue
        name = name.removesuffix('.r')
        body = re.sub(r'(@(?:sub_\w+|sands_icall|sands_itail))\.r\(', r'\1(', body)
        body = re.sub(r'^(  store (?:volatile )?\w+) [^,]+,', r'\1,', body, flags=re.M) # a known value may replace a name
        body = re.sub(r'@llvm\.\w+\.i\d+\([^\n]*', lambda m: re.sub(r'\b(i\d+) -?\d+\b', r'\1 ', m[0]), body)
        out[name] = [re.sub(r'%[\w.]+|, ![\w.]+|![\w.]+|#\d+|\bvolatile ', '', line).strip(' ,') for line in body.splitlines()
                     if re.search(r'\bvolatile\b|sands\.stack|\bcall\b(?!.*llvm\.(assume|threadlocal|read_register))| = f\w+ ', line)]
    return out


R = ['g_eax', 'g_ecx', 'g_edx', 'g_ebx', 'g_esi', 'g_edi', 'g_ebp']


def routine(n, rng):
    """A random body: what the lift is made of, calls and branches included."""
    loops = [0]

    def value():
        return rng.choice([rng.choice(R), rng.choice(R), str(rng.randrange(64)), f'{rng.choice(R)} + {rng.randrange(99)}u',
                           f'MEM32(NEAR({rng.choice(R)}) + {4 * rng.randrange(9)})', f'MEM32(g_esp + {4 * rng.randrange(6)})',
                           f'MEM16(NEAR({rng.choice(R)}))', f's_table[{rng.choice(R)} & 63]', 'g_xmm0.u[0]', '(uint32_t)g_fp_top',
                           f'({rng.choice(R)} ^ {rng.choice(R)})'])

    def line():
        k = rng.randrange(20)
        r = rng.choice(R)
        if k < 7: return f'{r} = {value()};'
        if k < 9: return f'{r} {rng.choice(["+=", "-=", "^=", "&=", "|="])} {value()};'
        if k < 11: return f'MEM32(NEAR({r}) + {4 * rng.randrange(9)}) = {value()};'
        if k == 11: return f'SET_LO8({r}, {value()});'
        if k == 12: return rng.choice(['probe();', 'sub_00AAAAAA();']) if rng.randrange(3) else f'PUSH32({value()}); probe(); POP32({r});'
        if k == 13 and n >= 40 and not rng.randrange(3): # one of the routines that call no other
            return f'CALL({rng.randrange(40):04d});' if rng.randrange(2) else f'sands_icall({rng.randrange(40)})();'
        if k == 13: return f'PUSH32({value()}); PUSH32({value()}); g_esp += 8;'
        if k == 14: return f'g_fp_top = (g_fp_top + {rng.choice([1, 7])}) & 7; g_fp_stack[g_fp_top] = (double)(int){r};'
        if k == 15: return f'g_xmm{rng.randrange(3)}.u[{rng.randrange(4)}] = {value()};'
        if k == 16: return f'g_xmm1 = g_xmm{rng.randrange(3)}; g_xmm2.f[0] = g_xmm1.f[0];'
        if k == 17: return f's_table[{r} & 63] = {value()};'
        if k == 18: return f'memcpy(guest(NEAR({r})), &g_xmm0, 16);' if rng.randrange(2) else 'g_fp_cc = (uint16_t)g_eax; g_fp_cmp = (int)g_fp_cc;'
        return f'{r} = (uint32_t)(int64_t)g_fp_stack[g_fp_top & 7] + g_fp_cc;'

    def block(depth):
        out = []
        for _ in range(rng.randrange(2, 7)):
            k = rng.randrange(12)
            if depth and k < 3:
                out.append(f'if ({value()} {rng.choice(["&", "<", "=="])} {value()}) {{ {block(depth - 1)} }}' +
                           (f' else {{ {block(depth - 1)} }}' if rng.randrange(2) else ''))
            elif depth and k == 3 and loops[0] < 3:
                loops[0] += 1
                i = f'i{loops[0]}'
                out.append(f'for (unsigned {i} = 0; {i} < {rng.randrange(1, 6)}; ++{i}) {{ {block(depth - 1)} '
                           f'if ({value()} & 1) {rng.choice(["break", "continue"])}; {block(depth - 1)} }}')
            elif depth and k == 4:
                out.append(f'switch ({value()} & 3) {{ case 0: {line()} break; case 1: {line()} case 2: {line()} break; }}')
            elif k == 5 and depth < 3: out.append(f'if ({value()} & 1) goto out;')
            else: out.append(line())
        return ' '.join(out)
    return f'void NAME({n:04d})(void) {{ {block(3)} out:; }}\n'


with tempfile.TemporaryDirectory() as work:
    tmp = Path(work)
    plugin = tmp / 'guest_addr.so'
    guest_addr.build(plugin)
    use = '-fpass-plugin=' + str(plugin)
    qemu = next((q for q in (local / 'deps/qemu/root/usr/bin/qemu-aarch64', local / 'deps/qemu-aarch64') if q.exists()), None)
    for target, run in [([], [])] + ([(arm, [qemu])] if qemu else []):
        src = str(here / 'test_guest_addr.c')
        base = ['clang-21', *target, *opts, '-I' + str(here)]
        subprocess.run([*base, '-DROUTINE=old_', '-c', src, '-o', tmp / 'old.o'], check=True)
        subprocess.run([*base, '-DROUTINE=new_', use, '-c', src, '-o', tmp / 'new.o'], check=True)
        old, new = (subprocess.run(['llvm-objdump-21', '-d', '--no-show-raw-insn', tmp / f], capture_output=True,
                                   text=True, check=True).stdout.count('\n') for f in ('old.o', 'new.o'))
        assert new < old, (new, old)
        subprocess.run([*base, src, tmp / 'old.o', tmp / 'new.o', *(['-fuse-ld=lld', '-static'] if target else []),
                        '-o', tmp / 'test'], check=True)
        subprocess.run([*run, tmp / 'test'], check=True)
        rng = random.Random(20261222)
        count = 400
        (tmp / 'cases.inc').write_text('#define JOIN2(a, b) a##b\n#define JOIN(a, b) JOIN2(a, b)\n#define NAME(n) JOIN(ROUTINE, n)\n#define CALL(n) NAME(n)()\n' +
                                       ''.join(routine(n, rng) for n in range(count)))
        (tmp / 'names.inc').write_text(''.join(f'void old_{n:04d}(void); void sub_0000{n:04d}(void);\n' +
                                               (f'void fast_{n:04d}(void) __asm__("sub_0000{n:04d}.r");\n' if target else '')
                                               for n in range(count)) +
                                       'static const struct { void (*old)(void), (*new_)(void), (*fast)(void); } cases[] = {' +
                                       ', '.join(f'{{old_{n:04d}, sub_0000{n:04d}, {f"fast_{n:04d}" if target else 0}}}' for n in range(count)) + '};\n')
        src = str(here / 'test_guest_regs.c')
        base.append('-I' + work)
        # Named as the lift's, so that on AArch64 they get fast entries.
        halves = [subprocess.Popen([*base, '-DROUTINE=old_', '-c', src, '-o', tmp / 'old.o']),
                  subprocess.Popen([*base, '-DROUTINE=sub_0000', use, '-c', src, '-o', tmp / 'new.o'])]
        assert not any([p.wait() for p in halves])
        entries = []
        if target:
            names, lifted = fast_entry.missing('llvm-nm-21', [tmp / 'new.o'])
            assert names == ['sub_00AAAAAA.r'] and lifted == count
            (tmp / 'entries.S').write_text(fast_entry.text(names))
            entries = [tmp / 'entries.S']
        subprocess.run([*base, src, tmp / 'old.o', tmp / 'new.o', *entries, *(['-fuse-ld=lld', '-static'] if target else []),
                        '-o', tmp / 'test'], check=True)
        subprocess.run([*run, tmp / 'test'], check=True)
    units = ['sound/sound_0004.c', 'unsorted/unsorted_0002.c', 'unsorted/unsorted_0007.c', 'xdk/xgraphics/xgraphics_0000.c']
    if (stage / 'gen' / units[0]).exists():
        cc = ['clang-21', *arm, *opts, '-I' + str(stage / 'gen'), '-S', '-emit-llvm', '-o', '-']
        # GuestVectors changes what the compiler makes of a routine from the start (test_sse.py is for that).
        first = dict(os.environ, SANDS_ONLY_VECTORS='1')
        jobs = [(u, subprocess.Popen([*cc, use, stage / 'gen' / u], stdout=subprocess.PIPE, text=True, env=env))
                for u in units for env in (first, None)]
        outs = [(u, p.communicate()[0], p.returncode) for u, p in jobs]
        for (unit, a, ra), (_, b, rb) in zip(outs[::2], outs[1::2]):
            assert not ra and not rb and a != b
            before, after = accesses(a), accesses(b)
            assert before == after, unit
            print(f'{unit}: {sum(map(len, before.values()))} accesses and calls in {len(before)} functions, same order')
