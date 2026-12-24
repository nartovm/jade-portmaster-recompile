"""d3d.inc beside the routines of rePOP that it took the place of (test_d3d.c).

Needs the lift, rePOP's sources and the title's program: its tables are part of
the library."""
import os
from pathlib import Path
import struct
import subprocess
import sys
import tempfile

import direct3d

here = Path(__file__).resolve().parent
local = here.parent / 'local'
stage = local / os.getenv('SANDS_STAGE', 'linux-src')
title = local / 'xbox-retail/default.xbe'
upstream = local / 'deps/upstream/source/xbox-retail/target_hooks.c'
if not title.exists() or not upstream.exists():
    print('test_d3d: no title or no rePOP here, skipped')
    sys.exit()
seeds, steps = (sys.argv[1:] + ['6', '4000'])[:2] if len(sys.argv) < 3 else sys.argv[1:3]
kernel = stage / 'port/third_party/xboxrecomp/src/kernel'
text = upstream.read_text()
old = text[text.index(direct3d.FIRST):text.index(direct3d.AFTER)].replace('../../port/third_party/xboxrecomp/src/kernel/nv2a_direct.h', 'nv2a_direct.h')
xbe = title.read_bytes()
base = struct.unpack_from('<I', xbe, 0x104)[0]
count, headers = struct.unpack_from('<II', xbe, 0x11C)
with tempfile.TemporaryDirectory() as work:
    tmp = Path(os.environ.get('KEEP', work))
    tmp.mkdir(exist_ok=True)
    (tmp / 'old_hooks.inc').write_text(old)
    with open(tmp / 'image', 'wb') as image:
        for i in range(count):
            _, va, _, at, size = struct.unpack_from('<IIIII', xbe, headers - base + i * 0x38)
            image.write(struct.pack('<II', va, size) + xbe[at:at + size])
    (tmp / 'state.c').write_text('''#define SANDS_REGS_DEFINE
#include "sands_regs.h"
#include <stddef.h>
#include <sys/mman.h>
__thread SandsRegs g_regs;
ptrdiff_t g_xbox_mem_offset;
/* All the rest takes the base for a constant. */
__attribute__((constructor)) static void reserve(void)
{
    void *at = mmap(0, (size_t)1 << 32, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
    if (at != MAP_FAILED) g_xbox_mem_offset = (ptrdiff_t)at;
}
''')
    flags = ['-std=gnu11', '-g', '-O1', '-fwrapv', '-fsigned-char', '-ffp-contract=off', '-fno-strict-aliasing', '-ffunction-sections', '-w',
             '-DRESOT_LINUX=1', '-DRESOT_RUNTIME_RETAIL=1', '-D_GNU_SOURCE', f'-I{tmp}', f'-I{here}', f'-I{stage}', f'-I{stage}/gen', f'-I{kernel}']
    renamed = [f'-D{name}_gen={name}' for name in direct3d.NEW + ('sub_00376920', 'sub_0036CC00')]
    jobs = []
    for kind, extra in (('old', ['-DOLD', *renamed]), ('new', [])):
        for name, src in (('test', here / 'test_d3d.c'), ('state', tmp / 'state.c'), ('lib0', stage / 'd3d8_0000.c'), ('lib1', stage / 'gen/xdk/d3d8/d3d8_0001.c')):
            jobs.append(subprocess.Popen(['clang-21', *flags, *extra, '-c', str(src), '-o', str(tmp / f'{kind}-{name}.o')]))
    if any(job.wait() for job in jobs):
        sys.exit('test_d3d: does not build')
    for kind in ('old', 'new'):
        subprocess.run(['clang-21', '-fuse-ld=lld', '-rdynamic', '-Wl,--unresolved-symbols=ignore-all', '-no-pie',
                        *(str(tmp / f'{kind}-{name}.o') for name in ('test', 'state', 'lib0', 'lib1')), '-lm', '-o', str(tmp / kind)], check=True)
    env = dict(os.environ, TITLE_IMAGE=str(tmp / 'image'))
    runs = [(seed, [subprocess.Popen([str(tmp / kind), str(seed), steps], env=env, stdout=open(tmp / f'{kind}-{seed}.txt', 'w')) for kind in ('old', 'new')])
            for seed in range(1, int(seeds) + 1)]
    for seed, pair in runs:
        codes = [p.wait() for p in pair]
        a, b = ((tmp / f'{kind}-{seed}.txt').read_text().splitlines() for kind in ('old', 'new'))
        if codes != [0, 0] or a != b:
            at = next((i for i, (x, y) in enumerate(zip(a, b)) if x != y), min(len(a), len(b)))
            print(f'seed {seed}: exit codes {codes}, first difference in line {at + 1}')
            print('\n'.join(['old:', *a[max(0, at - 1):at + 2], 'new:', *b[max(0, at - 1):at + 2]]))
            sys.exit(1)
print(f'test_d3d OK: {seeds} x {steps} calls')
