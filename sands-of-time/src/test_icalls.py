"""Every address of the title's code, and around it: sands_icall and sands_itail
against the lift's own lookup, on host and AArch64."""
import os
from pathlib import Path
import re
import subprocess
import tempfile

here = Path(__file__).resolve().parent
local = here.parent / 'local'
stage = local / os.getenv('SANDS_STAGE', 'linux-src')
dispatch = stage / 'gen/recomp_dispatch.c'
names = sorted(set(re.findall(r'\(recomp_func_t\)(\w+) \}', dispatch.read_text())))
with tempfile.TemporaryDirectory() as work:
    tmp = Path(work)
    # Distinct one-byte routines: only their addresses matter.
    (tmp / 'routines.s').write_text('.text\n' + ''.join(f'.globl {n}\n.p2align 2\n{n}: ret\n' + (f'.globl {n}.r\n{n}.r: ret\n' if n.startswith('sub_') else '') for n in names))
    (tmp / 'part.inc').write_text(f'#include "{dispatch}"\n')
    flags = ['-std=gnu11', '-O2', '-DSANDS_FAST_ENTRIES', '-I' + str(stage / 'gen'), '-I' + work, '-w', str(tmp / 'routines.s'),
             str(here / 'test_icalls.c'), '-lm', '-o', str(tmp / 'test')]
    subprocess.run(['clang-21', *flags], check=True)
    host = local / 'deps/host'
    qemu = local / 'deps/qemu/root/usr/bin/qemu-aarch64'
    if not qemu.exists():
        qemu = local / 'deps/qemu-aarch64'
    runs = [[tmp / 'test']]
    if qemu.exists():
        flags[-1] = str(tmp / 'test-arm')
        subprocess.run(['clang-21', '--target=aarch64-linux-gnu', '-mcpu=cortex-a35', '--sysroot=' + str(host),
                        '--gcc-toolchain=' + str(host / 'usr'), '-fuse-ld=lld', '-static', *flags], check=True)
        runs.append([qemu, tmp / 'test-arm'])
    for run in runs:
        for off in ('1', '0'):
            subprocess.run(run, check=True, env=dict(os.environ, SANDS_ICALL_TABLE=off))
