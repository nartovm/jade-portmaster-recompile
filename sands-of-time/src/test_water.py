"""Ripples (water.py, water.inc) beside the lift, on the host and on AArch64.

Of the calls only the C library's per-thread data is a stand-in: a place of its own for the random numbers."""
import os
from pathlib import Path
import re
import subprocess
import tempfile

import localize
import water

here = Path(__file__).resolve().parent
local = here.parent / 'local'
stage = local / os.getenv('SANDS_STAGE', 'linux-src')
WANT = ('sub_00051C00', 'sub_00348AF2', 'sub_00348128', 'sub_000E0B30')
found = {}
for path in sorted((local / 'lift/gen').rglob('*.c')):
    text = path.read_text()
    for fn in WANT:
        if f'void {fn}(void)\n{{' in text:
            found[fn] = localize.extract(text, fn)
assert set(found) == set(WANT), set(WANT) - set(found)
ref = '\n'.join(found[fn] for fn in WANT).replace('sub_', 'ref_')
new = water.loops(found['sub_00051C00']).replace('void sub_00051C00', 'void new_00051C00').replace('sub_', 'ref_')
names = sorted(set(re.findall(r'\bref_[0-9A-F]{8}(?:_enter)?\b', ref + new)))
known = {'ref_' + fn[4:] for fn in WANT}
with tempfile.TemporaryDirectory() as work:
    tmp = Path(work)
    (tmp / 'ref.c').write_text('#define RECOMP_GENERATED_CODE\n#include "recomp_types.h"\n#include <math.h>\n' +
                               ''.join(f'void {n}(void);\n' for n in names) + ''.join(f'void {n}(void) {{ g_esp += 4; g_eax = 0x60000; }}\n' for n in names if n not in known) + ref + '\n' + new)
    flags = ['-std=gnu11', '-O2', '-ffp-contract=off', '-fwrapv', '-fsigned-char', '-fno-strict-aliasing', '-w', '-DRESOT_LINUX=1',
             '-I' + str(stage / 'gen'), '-I' + str(here), str(here / 'test_water.c'), str(tmp / 'ref.c'), '-lm', '-o', str(tmp / 'test')]
    subprocess.run(['clang-21', *flags], check=True)
    subprocess.run([tmp / 'test'], check=True)
    host = local / 'deps/host'
    qemu = next((q for q in (local / 'deps/qemu/root/usr/bin/qemu-aarch64', local / 'deps/qemu-aarch64') if q.exists()), None)
    if qemu:
        subprocess.run(['clang-21', '--target=aarch64-linux-gnu', '-mcpu=cortex-a35', '--sysroot=' + str(host),
                        '--gcc-toolchain=' + str(host / 'usr'), '-fuse-ld=lld', '-static', *flags], check=True)
        subprocess.run([qemu, tmp / 'test'], check=True)
