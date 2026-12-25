"""Routines of the staged lift with and without sse.py, on this machine
(test_sse.c): those of a few files that use XMM registers and call nothing
outside these files."""
from pathlib import Path
import re
import subprocess
import sys
import tempfile

here = Path(__file__).resolve().parent
sys.path.insert(0, str(here))
import extended, icalls, localize, sse

lift = here.parent / 'local/lift/gen'
FILES = int(sys.argv[1]) if len(sys.argv) > 1 else 4
FLAGS = ['-std=gnu11', '-fwrapv', '-fsigned-char', '-ffp-contract=off', '-fno-strict-aliasing', '-fPIC', '-w', '-march=x86-64-v2',
         '-DRECOMP_GENERATED_CODE']
OUTSIDE = re.compile(r'sands_|ICALL|ITAIL|__asm|RECOMP_SEH|setjmp|kernel_thunk|bridge_|XBE_|cpuid|UNIMPL|0xFE8')
NAME = re.compile(r'\bsub_[0-9A-F]{8}(?:_gen)?\b')

texts = {p: p.read_text() for p in sorted(lift.rglob('*.c')) if 'dispatch' not in p.name and 'stubs' not in p.name}
chosen = sorted(texts, key=lambda p: -texts[p].count('xmm') / (len(texts[p]) + 200000))[:FILES]
bodies = {m[1]: m[0] for p in chosen for m in localize.FUNCTION.finditer(texts[p])}
known = {}


def closed(name, depth=0):
    if name not in known:
        known[name] = False
        body = bodies.get(name)
        if body and depth < 12 and len(body) < 60000 and not OUTSIDE.search(body):
            known[name] = True
            known[name] = all(closed(n, depth + 1) for n in set(NAME.findall(body)) - {name})
    return known[name]


names = [n for n in bodies if closed(n) and 'xmm' in bodies[n]]
with tempfile.TemporaryDirectory() as tmp:
    work = Path(tmp)
    subprocess.run([sys.executable, here / 'guest_addr.py', work / 'pass.so'], check=True)
    (work / 'names.h').write_text(''.join(f'F({n})\n' for n in names))
    types, jobs, plain = (lift / 'recomp_types.h').read_text(), [], localize.GUEST
    for kind in ('old', 'new'):
        d = work / kind
        d.mkdir()
        for header in lift.glob('*.h'):
            (d / header.name).write_text(header.read_text())
        new = kind == 'new'
        (d / 'recomp_types.h').write_text(icalls.types(extended.types(localize.lift_types(sse.types(types) if new else types))))
        regs = (here / 'regs.h').read_text()
        (d / 'sands_regs.h').write_text(sse.regs(regs) if new else regs)
        localize.GUEST = sse.guest(plain) if new else plain
        for k, p in enumerate(chosen):
            (d / 'x').mkdir(exist_ok=True)              # the lift includes ../recomp_funcs.h from its folders
            (d / f'x/{k}.c').write_text(localize.optimise(sse.code(texts[p]) if new else texts[p]))
    for out, kind, extra in (('old', 'old', ['-O2']), ('again', 'old', ['-O1']), ('new', 'new', ['-O2', '-fpass-plugin=' + str(work / 'pass.so')])):
        for k in range(len(chosen)):
            jobs.append(subprocess.Popen(['clang-21', *FLAGS, *extra, '-I', work / kind, '-c', work / kind / f'x/{k}.c', '-o', work / f'{out}{k}.o']))
    assert not any([j.wait() for j in jobs])
    for out in ('old', 'again', 'new'):
        subprocess.run(['clang-21', '-shared', *(work / f'{out}{k}.o' for k in range(len(chosen))), '-o', work / f'{out}.so'], check=True)
    undefined = set(subprocess.check_output(['nm', '-D', '-u', *(work / f'{o}.so' for o in ('old', 'again', 'new'))], text=True).split())
    stubs = sorted(n for n in undefined if re.match(r'(sub_|sands_|recomp_|g_(?!regs|xbox_mem)|mcpx_|RECOMP_)', n))
    (work / 'stub.c').write_text(''.join(f'char {n}[4096];\n' for n in stubs))
    subprocess.run(['clang-21', '-w', '-shared', '-fPIC', work / 'stub.c', '-o', work / 'stub.so'], check=True)
    subprocess.run(['clang-21', '-O1', '-w', '-I', work / 'new', '-I', work, here / 'test_sse.c', '-rdynamic', '-Wl,--no-as-needed', work / 'stub.so',
                    '-Wl,-rpath,.', '-ldl', '-lm', '-o', work / 'test'], check=True)
    sys.exit(subprocess.run([work / 'test'], cwd=work).returncode)
