"""Compare the staged native hooks with the retail lift, on host and AArch64."""
import os
from pathlib import Path
import subprocess
import tempfile

import localize

here = Path(__file__).resolve().parent
local = here.parent / 'local'
stage = local / os.getenv('SANDS_STAGE', 'linux-src')
gen = local / 'lift/gen'
hooks = (stage / 'source/xbox-retail/target_hooks.c').read_text()
up = (local / 'deps/upstream/source/xbox-retail/target_hooks.c').read_text()

# The lift dispatches 352302 to the manual SSE-equivalent scalar hook.
units = {
    'unsorted/unsorted_0000': ['00035DD0'],
    'xdk/xdk_0001': ['003496CC'],
    'unsorted/unsorted_0007': ['000E1620', '000E16E0', '000E17C0', '000E0EF0', '000E0B30'],
    'unsorted/unsorted_0002': ['00047820'],
    'unsorted/unsorted_0003': ['00058400'],
    'sound/sound_0004': ['000CF790'],
    'xdk/libc/libc_0001': ['0035244B'],
    'xdk/d3d8/d3d8_0000': ['0036CC00']
}
names = ['00352302', '000E0EF0', '00058400', '000CF790', '0035244B', '0036CC00', '00047820', '000E0B30']
ref = localize.extract(up, 'sub_00352302')
for unit, addresses in units.items():
    text = (gen / (unit + '.c')).read_text()
    for addr in addresses:
        if addr in ('000CF790', '00047820', '000E0B30'):
            hooks += (stage / 'gen' / (unit + '.c')).read_text()
        ref += localize.extract(text, 'sub_' + addr)
assert ref.count('RECOMP_ICALL_SAFE(0x00352302u, _icall_esp)') == 2
ref = ref.replace('RECOMP_ICALL_SAFE(0x00352302u, _icall_esp)', 'sub_00352302()')
for addr in names:
    ref = ref.replace('sub_' + addr, 'ref_' + addr)
# Include the actual staged precision-control fallbacks, including localize's
# cached x87 control word in the inverse. The reference always uses the lift.
fallbacks = localize.GUEST + 'void sub_00352302(void);\n'
for path, addr in [(stage / 'gen/unsorted/unsorted_0003.c', '00058400'),
                   (stage / 'gen/unsorted/unsorted_0007.c', '000E0EF0'),
                   (stage / 'd3d8_0000.c', '0036CC00'),
                   (stage / 'gen/xdk/libc/libc_0001.c', '0035244B')]:
    text = path.read_text()
    fn = localize.extract(text, 'sub_' + addr + '_gen')
    if 'fp_cw_' in fn:
        start = text.rindex('#ifndef SANDS_FP_ROUND24', 0, text.index(fn))
        end = text.index('\n', text.index('#define RECOMP_FP_PC', text.index(fn) + len(fn)))
        fn = text[start:end] + '\n'
    fallbacks += fn
native = ''.join(localize.extract(hooks, 'sub_' + addr) for addr in names)
kernel = stage / 'port/third_party/xboxrecomp/src/kernel'


def renderer_function(filename, signature):
    text = (kernel / filename).read_text()
    start = text.index(signature)
    return text[start:text.index('\n}', start) + 2] + '\n'


pb = (kernel / 'nv2a_pb_exec.c').read_text()
renderer = (pb[pb.index('static int fetch_attr('):pb.index('\n}', pb.index('static inline void fetch_planned(')) + 2] + '\n' +
            renderer_function('nv2a_pb_exec.c', 'static void draw_inline_array(void)\n{') +
            renderer_function('nv2a_hw_native.inc', 'static int ng_resident_reserve('))
flags = ['-std=gnu11', '-O2', '-ffp-contract=off', '-fwrapv', '-fsigned-char',
         '-fno-strict-aliasing', '-Wno-parentheses-equality', '-I' + str(stage / 'gen')]
with tempfile.TemporaryDirectory() as work:
    tmp = Path(work)
    native_src = (kernel / 'nv2a_hw_native.inc').read_text()
    assert 'if (sands_present_async(sands_requested)) { sands_ring_finish(); return; }' in native_src
    assert native_src.count('sands_ring_finish();') == 2
    (tmp / 'reserve.inc').write_text(renderer_function('nv2a_hw_native.inc', 'static void ng_queue_reserve('))
    subprocess.run(['clang-21', '-std=c11', '-O2', '-Werror', '-I' + work,
                    str(here / 'test_ring.c'), '-o', tmp / 'test_ring'], check=True)
    subprocess.run([tmp / 'test_ring'], check=True)
    (tmp / 'renderer.inc').write_text(renderer)
    (tmp / 'hooks.inc').write_text(ref + fallbacks + native)
    flags += ['-I' + work, str(here / 'test_geometry.c'), '-lm', '-o', str(tmp / 'test')]
    subprocess.run(['clang-21', *flags], check=True)
    subprocess.run([tmp / 'test'], check=True)
    host = local / 'deps/host'
    qemu = local / 'deps/qemu/root/usr/bin/qemu-aarch64'
    if not qemu.exists():
        qemu = local / 'deps/qemu-aarch64'
    if qemu.exists():
        arm = ['clang-21', '--target=aarch64-linux-gnu', '-mcpu=cortex-a35',
               '--sysroot=' + str(host), '--gcc-toolchain=' + str(host / 'usr'), '-fuse-ld=lld', '-static']
        subprocess.run([*arm, '-std=c11', '-O2', '-Werror', '-I' + work,
                        str(here / 'test_ring.c'), '-o', tmp / 'test_ring'], check=True)
        subprocess.run([qemu, tmp / 'test_ring'], check=True)
        subprocess.run([*arm, *flags], check=True)
        subprocess.run([qemu, tmp / 'test'], check=True)
