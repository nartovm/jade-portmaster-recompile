"""Compare the staged triangle loops with the retail lift, on host and AArch64."""
import os
from pathlib import Path
import subprocess
import tempfile

import expand
import localize

here = Path(__file__).resolve().parent
local = here.parent / 'local'
stage = local / os.getenv('SANDS_STAGE', 'linux-src')
unit = 'gen/sound/sound_0004.c'
lift, staged = (local / 'lift' / unit).read_text(), (stage / unit).read_text()
names = ['sub_' + fn for fn in expand.LOOPS]
ref = ''.join(localize.extract(lift, 'sub_' + fn) for fn in ('000CF790', '000CF850', '000CF910', '000CF9A0'))
ref += ''.join(localize.extract(lift, fn) for fn in names)
for fn in names + ['sub_000CF790', 'sub_000CF850', 'sub_000CF910', 'sub_000CF9A0']:
    ref = ref.replace(fn, 'ref_' + fn[4:])
native = here.joinpath('expand_triangles.inc').read_text()
assert native in staged
for fn in names:
    body = localize.extract(staged, fn + '_gen' if fn + '_gen(void)\n{' in staged else fn).replace(fn + '_gen', fn)
    assert 'sands_expand(' in body and 'sub_000CF' not in body
    native += body
with tempfile.TemporaryDirectory() as work:
    tmp = Path(work)
    (tmp / 'loops.inc').write_text(localize.GUEST + ref + localize.BEGIN + native + localize.END)
    flags = ['-std=gnu11', '-O2', '-ffp-contract=off', '-fwrapv', '-fsigned-char', '-fno-strict-aliasing',
             '-Wno-parentheses-equality', '-I' + str(stage / 'gen'), '-I' + work,
             str(here / 'test_expand.c'), '-lm', '-o', str(tmp / 'test')]
    subprocess.run(['clang-21', '-fsanitize=address,undefined', '-fno-sanitize=alignment', *flags], check=True)
    subprocess.run([tmp / 'test'], check=True)
    host = local / 'deps/host'
    qemu = local / 'deps/qemu/root/usr/bin/qemu-aarch64'
    if not qemu.exists():
        qemu = local / 'deps/qemu-aarch64'
    if qemu.exists():
        subprocess.run(['clang-21', '--target=aarch64-linux-gnu', '-mcpu=cortex-a35', '--sysroot=' + str(host),
                        '--gcc-toolchain=' + str(host / 'usr'), '-fuse-ld=lld', '-static', *flags], check=True)
        subprocess.run([qemu, tmp / 'test'], check=True)
