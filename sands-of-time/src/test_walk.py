"""The walk over a world's objects (walk.inc) beside the lift, on the host and on AArch64."""
import os
from pathlib import Path
import subprocess
import tempfile

import localize

here = Path(__file__).resolve().parent
local = here.parent / 'local'
stage = local / os.getenv('SANDS_STAGE', 'linux-src')
gen = local / 'lift/gen'
WANT = ('sub_0002FA00', 'sub_000307F0', 'sub_0007BBA0', 'sub_0007B500', 'sub_0007B649', 'sub_0007B730', 'sub_000E0DD0', 'sub_00348128')
found = {}
for path in sorted(gen.rglob('*.c')):
    text = path.read_text()
    for fn in WANT:
        if f'void {fn}(void)\n{{' in text:
            found[fn] = localize.extract(text, fn)
assert set(found) == set(WANT), set(WANT) - set(found)
ref = '\n'.join(found[fn] for fn in WANT).replace('sub_', 'ref_')
import re
names = sorted(set(re.findall(r'\bref_[0-9A-F]{8}(?:_enter)?\b', ref)))
known = {'ref_' + fn[4:] for fn in WANT}
with tempfile.TemporaryDirectory() as work:
    tmp = Path(work)
    (tmp / 'ref.c').write_text('#define RECOMP_GENERATED_CODE\n#include "recomp_types.h"\n#include <math.h>\n' +
                               ''.join(f'void {n}(void);\n' for n in names) + ''.join(f'void {n}(void) {{}}\n' for n in names if n not in known) + ref)
    flags = ['-std=gnu11', '-O2', '-ffp-contract=off', '-fwrapv', '-fsigned-char', '-fno-strict-aliasing', '-w', '-DRESOT_LINUX=1',
             '-I' + str(stage / 'gen'), '-I' + str(here), str(here / 'test_walk.c'), str(tmp / 'ref.c'), '-lm', '-o', str(tmp / 'test')]
    subprocess.run(['clang-21', *flags], check=True)
    subprocess.run([tmp / 'test'], check=True)
    host = local / 'deps/host'
    qemu = next((q for q in (local / 'deps/qemu/root/usr/bin/qemu-aarch64', local / 'deps/qemu-aarch64') if q.exists()), None)
    if qemu:
        subprocess.run(['clang-21', '--target=aarch64-linux-gnu', '-mcpu=cortex-a35', '--sysroot=' + str(host),
                        '--gcc-toolchain=' + str(host / 'usr'), '-fuse-ld=lld', '-static', *flags], check=True)
        subprocess.run([qemu, tmp / 'test'], check=True)
