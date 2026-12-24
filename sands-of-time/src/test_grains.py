"""The grains over a mesh (grains.inc) beside the lift, on the host and on AArch64."""
import os
from pathlib import Path
import subprocess
import tempfile

import localize

here = Path(__file__).resolve().parent
local = here.parent / 'local'
stage = local / os.getenv('SANDS_STAGE', 'linux-src')
lift = (local / 'lift/gen/unsorted/unsorted_0002.c').read_text()
ref = ''.join(localize.extract(lift, fn) for fn in ('sub_000452F0', 'sub_000456A0', 'sub_00047820', 'sub_00045980'))
ref = (localize.extract((local / 'lift/gen/unsorted/unsorted_0007.c').read_text(), 'sub_000E0B30') + ref).replace('sub_', 'ref_')
with tempfile.TemporaryDirectory() as work:
    tmp = Path(work)
    (tmp / 'ref.c').write_text('#define RECOMP_GENERATED_CODE\n#include "recomp_types.h"\n#include <math.h>\nvoid ref_000452F0(void), ref_000456A0(void), ref_00047820(void), ref_000E0B30(void), ref_00045600(void);\n'
                               '/* For the camera of a wide screen only. */\nvoid ref_000452F0_enter(void) {}\n' + ref)
    flags = ['-std=gnu11', '-O2', '-ffp-contract=off', '-fwrapv', '-fsigned-char', '-fno-strict-aliasing', '-w', '-DRESOT_LINUX=1',
             '-I' + str(stage / 'gen'), '-I' + str(here), str(here / 'test_grains.c'), str(tmp / 'ref.c'), '-lm', '-o', str(tmp / 'test')]
    subprocess.run(['clang-21', *flags], check=True)
    subprocess.run([tmp / 'test'], check=True)
    host = local / 'deps/host'
    qemu = next((q for q in (local / 'deps/qemu/root/usr/bin/qemu-aarch64', local / 'deps/qemu-aarch64') if q.exists()), None)
    if qemu:
        subprocess.run(['clang-21', '--target=aarch64-linux-gnu', '-mcpu=cortex-a35', '--sysroot=' + str(host),
                        '--gcc-toolchain=' + str(host / 'usr'), '-fuse-ld=lld', '-static', *flags], check=True)
        subprocess.run([qemu, tmp / 'test'], check=True)
