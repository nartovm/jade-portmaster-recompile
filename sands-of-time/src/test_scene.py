"""Compare the staged transpose with the unmodified localised lift."""
import os
from pathlib import Path
import subprocess
import tempfile

import localize
import scene

local = Path(__file__).resolve().parents[1] / 'local'
gen = local / os.getenv('SANDS_STAGE', 'linux-src') / 'gen'
raw = localize.extract((local / 'lift/gen' / scene.UNIT).read_text(), scene.NAME)
before = localize.optimise(raw)
after = (gen / scene.UNIT).read_text()
body = localize.extract(after, scene.NAME)
assert scene.INIT + body in after
assert scene.INIT + body in scene.transpose(before)
# A leaf on both sides. Any outward guest call would also fail to link.
assert 'CALL' not in raw + body
bad = body.replace('XMM_UNPACK_LOW', 'XMM_UNPACK_HIGH', 1)
assert bad != body

source = r'''
#include <assert.h>
#include <stdlib.h>
#include <stdio.h>
#define RECOMP_GENERATED_CODE
#include "recomp_types.h"
ptrdiff_t g_xbox_mem_offset;
__thread SandsRegs g_regs;
''' + before.replace(scene.NAME, 'reference') + localize.BEGIN + scene.INIT + \
    body.replace(scene.NAME, 'candidate') + bad.replace(scene.NAME, 'fault') + localize.END + r'''

static uint32_t seed = 0x429154;
static uint32_t rnd(void)
{
    seed ^= seed << 13; seed ^= seed >> 17; seed ^= seed << 5;
    return seed;
}

static uint32_t initial[256], answer[256], trial[256];
static SandsRegs input, output;
static int differs(void (*fn)(void), uint32_t base)
{
    memcpy(trial, initial, sizeof trial);
    g_xbox_mem_offset = (ptrdiff_t)trial - base;
    g_regs = input;
    fn();
    return memcmp(answer, trial, sizeof answer) || memcmp(&output, &g_regs, sizeof output);
}

int main(int argc, char **argv)
{
    const int on = atoi(argv[1]);
    assert(sands_scene_span == (on ? 0x04000000u - 0x10000u - 63u : 0));
    unsigned hits = 0, rejected = 0, caught = 0;
    for (unsigned i = 0; i < 30000; ++i) {
        uint32_t base = 0x440000, from = 64, to = 128, stack = 192;
        for (unsigned j = 0; j < 256; ++j) initial[j] = rnd();
        for (unsigned j = 0; j < sizeof g_regs; j++) ((unsigned char *)&g_regs)[j] = rnd();
        switch (i % 16) {
        case 0: to = from; break;
        case 1: to = from + 1; break;
        case 2: from = to + 1; break;
        case 3: to = stack; break;
        case 4: from = stack; break;
        case 5: base = 0; from = 0; break;
        case 6: base = 0xff00; to = 63; break;
        case 7: base = 0xff00; from = 63; break;
        case 8: base = 0x03fffe00; to = 112; break;
        case 9: base = 0x03fffe00; to = 113; break;
        case 10: base = 0x03fffe00; from = 113; to = 64; break;
        case 11:
            for (unsigned j = 0; j < 16; ++j)
                initial[from+j] = (uint32_t[]){0,0x80000000,0x7f800000,0xff800000,
                                              1,0x7f800001,0x7fc01234,0xffc05678}[j%8];
            break;
        default: from = rnd() % 241; to = rnd() % 241; stack = rnd() % 254;
        }
        initial[stack+1] = base + to*4;
        initial[stack+2] = base + from*4;
        esp = base + stack*4;
        input = g_regs;
        memcpy(answer, initial, sizeof answer);
        g_xbox_mem_offset = (ptrdiff_t)answer - base;
        reference();
        output = g_regs;
        assert(!differs(candidate, base));
        int changed = differs(fault, base);
        uint32_t a = initial[stack+1], b = initial[stack+2];
        if (on && a >= 0x10000 && b >= 0x10000 && a <= 0x3ffffc0 && b <= 0x3ffffc0) {
            hits++;
            caught += changed;
        } else {
            assert(!changed);
            rejected++;
        }
    }
    assert(rejected && caught == hits && (on ? hits >= 20000 : !hits));
    printf("scene: %u fast, %u lifted, %u detected faults\n", hits, rejected, caught);
}
'''
with tempfile.TemporaryDirectory() as work:
    tmp = Path(work)
    (tmp / 'test.c').write_text(source)
    flags = ['-std=gnu11', '-O2', '-ffp-contract=off', '-fwrapv', '-fsigned-char',
             '-fno-strict-aliasing', '-w', f'-I{gen}', 'test.c', '-o', 'test', '-lm']
    host = local / 'deps/host'
    qemu = next((p for p in (local / 'deps/qemu/root/usr/bin/qemu-aarch64', local / 'deps/qemu-aarch64')
                 if p.exists()), None)
    for runner in ([], [qemu]) if qemu else ([],):
        arm = ['--target=aarch64-linux-gnu', '-mcpu=cortex-a35', f'--sysroot={host}',
               f'--gcc-toolchain={host}/usr', '-fuse-ld=lld', '-static'] if runner else []
        subprocess.run(['clang-21', *arm, *flags], cwd=tmp, check=True)
        for enabled in ('0', '1'):
            subprocess.run([*runner, tmp / 'test', enabled], env=dict(os.environ, SANDS_SCENE=enabled), check=True)
