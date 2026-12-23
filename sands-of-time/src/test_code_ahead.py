"""code_ahead.cpp: a routine asks for its own lines, a few ahead and each once,
outside loops; the rest of its code is what the compiler makes without it."""
from pathlib import Path
import re
import subprocess
import tempfile

import guest_addr

LINES = 6 # how far ahead, as in code_ahead.cpp
SOURCE = '''
void other(unsigned *);
#define S(n) p[n] = p[n + 1] * 3u + (p[n + 2] ^ n);
#define S8(n) S(n) S(n + 3) S(n + 5) S(n + 7) S(n + 11) S(n + 13) S(n + 17) S(n + 19)
void way(volatile unsigned *p) { S8(0) S8(30) S8(60) other((unsigned *)p); S8(90) S8(120) if (p[5] & 1) { S8(7) } S8(150) S8(180) }
void never(volatile unsigned *p) { S8(0) S8(30) S8(60) other((unsigned *)p); S8(90) S8(120) S8(150) S8(180) }
void small(volatile unsigned *p) { S(0) }
void loop(volatile unsigned *p, unsigned n) { S8(1) for (unsigned i = 0; i < n; i++) { S8(0) S8(30) S8(60) S8(90) S8(120) S8(150) } S8(2) S8(31) S8(61) }
'''
CALLS = {'way': 5000, 'never': 0, 'small': 5000, 'loop': 300}


def routines(obj):
    """{name: [(address, text, the address it jumps to or asks for)]}"""
    out = {}
    text = subprocess.run(['llvm-objdump-21', '-d', '--no-show-raw-insn', obj], capture_output=True, text=True, check=True).stdout
    for line in text.splitlines():
        if m := re.match(r'[0-9a-f]+ <(\w+)>:', line): code = out[m[1]] = []
        elif m := re.match(r'\s*([0-9a-f]+):\s+(.*)', line):
            to = re.search(r'\b0x([0-9a-f]+) <', m[2])
            code.append((int(m[1], 16), re.sub(r'\b0x[0-9a-f]+ <.*', '', m[2]).strip(), int(to[1], 16) if to else None))
    return out


def plain(code):
    """The code without requests and fillers, jumps told by the number of the instruction they lead to."""
    kept = [i for i in code if not i[1].startswith(('prfm', 'nop'))]
    number = {}
    n = 0
    for at, text, _ in code:
        number[at] = n
        n += not text.startswith(('prfm', 'nop'))
    return [(text, number.get(to) if to is not None else None) for _, text, to in kept]


with tempfile.TemporaryDirectory() as work:
    tmp = Path(work)
    plugin = tmp / 'code_ahead.so'
    guest_addr.build(plugin, 'code_ahead.cpp')
    (tmp / 'a.c').write_text(SOURCE)
    cc = ['clang-21', '--target=aarch64-linux-gnu', '-mcpu=cortex-a35', '-O2', '-ffunction-sections', '-fno-vectorize', '-fno-slp-vectorize',
          '-fno-unroll-loops']
    ir = subprocess.run([*cc, '-S', '-emit-llvm', '-o', '-', tmp / 'a.c'], capture_output=True, text=True, check=True).stdout
    for name, count in CALLS.items():
        ir, n = re.subn(rf'^(define [^\n]*@{name}\([^\n]*) \{{$', rf'\1 !prof !{90000 + count} {{', ir, flags=re.M)
        assert n == 1, name
    ir += ''.join(f'!{90000 + c} = !{{!"function_entry_count", i64 {c}}}\n' for c in sorted(set(CALLS.values())))
    (tmp / 'a.ll').write_text(ir)
    jobs = [subprocess.Popen([*cc, *extra, '-c', tmp / 'a.ll', '-o', tmp / obj])
            for obj, extra in (('old.o', []), ('new.o', ['-fpass-plugin=' + str(plugin)]))]
    assert not any([j.wait() for j in jobs])
    old, new = routines(tmp / 'old.o'), routines(tmp / 'new.o')
    assert set(old) == set(new) == set(CALLS)
    for name in CALLS:
        assert plain(old[name]) == plain(new[name]), name
        asked = [(at, to) for at, text, to in new[name] if text.startswith('prfm')]
        end = new[name][-1][0] + 4
        if name in ('never', 'small'):
            assert not asked, name
            continue
        assert all(text.split()[1] == 'pldl2keep,' for _, text, _ in new[name] if text.startswith('prfm'))
        assert all(at < to < end + 16 and to - at <= 64 * LINES for at, to in asked), (name, asked)
        last = [to for _, to in asked if to % 64] # the end, in case the routine starts inside a line
        assert not last or last == [asked[-1][1]] and abs(last[0] - end) <= 32, (name, asked) # fillers move the end a little
        assert len({to for _, to in asked}) == len(asked), (name, asked)
        loops = [(to, at) for at, text, to in new[name] if to is not None and to <= at and not text.startswith(('prfm', 'bl\t'))]
        assert not any(a <= at <= b for a, b in loops for at, _ in asked), (name, 'inside a loop')
        if name == 'way': # every line but the first, long before it runs
            assert [to for _, to in asked] == [*range(64, end, 64), end - 4], (asked, end)
            assert sum(at < 64 for at, _ in asked) >= LINES
        else: assert loops and asked
        print(f'{name}: {end // 64 + 1} lines, {len(asked)} requests')
print('test_code_ahead OK')
