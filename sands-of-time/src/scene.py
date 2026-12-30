"""Keep intermediate copies of the scene matrices out of the guest register file."""
import re
from textwrap import indent

import localize

UNIT = 'xdk/libc/libc_0001.c'
NAME = 'sub_00352400'

# Run before the title starts. Both 64-byte ranges must fit between the
# image base and the end of retail RAM. A zero span admits no addresses.
# Keep the leaf hot even when the new branch invalidates its old profile.
INIT = '''#include <stdlib.h>
__attribute__((visibility("hidden"))) uint32_t sands_scene_span;
__attribute__((constructor)) static void sands_scene_init(void)
{
    const char *e = getenv("SANDS_SCENE");
    if (!e || *e != '0') sands_scene_span = 0x04000000u - 0x10000u - 63u;
}

__attribute__((hot))
'''


def transpose(text):
    """CD970 alone calls this two or three times per change of matrix.
    The four row loads precede every store, even for an in-place transpose.
    In ordinary RAM move whole rows and halves and publish just the final
    registers. Keep the lift's word accesses for other addresses.
    """
    old = localize.extract(text, NAME)
    start = old.index('    xmm0 = XMM_MEM(')
    stop = old.index('    esp +=', start)
    moves = re.sub(r'\bxmm([0-5])\b', r'x[\1]', old[start:stop])
    moves, loads = re.subn(r'(x\[\d\]) = XMM_MEM\(ecx([^)]*)\);',
                            r'memcpy(&\1, src\2, 16);', moves)
    moves, stores = re.subn(r'sands_store\(sands_base_, ([02]), 2, eax([^,]*), (x\[\d\])\);',
                             r'memcpy(dst\2, &\3.u[\1], 8);', moves)
    if (loads, stores) != (4, 8) or moves.count('XMM_UNPACK_') != 4 or 'CALL' in old:
        raise ValueError('Unexpected matrix transpose')
    fast = '''    if (__builtin_expect(eax - 0x10000u < sands_scene_span && ecx - 0x10000u < sands_scene_span, 1)) {
        const char *src = (const char *)sands_base_ + ecx;
        char *dst = (char *)sands_base_ + eax;
        RecompXmm x[6];
        __builtin_assume_separate_storage(dst, &g_regs);
''' + indent(moves, '    ') + '''        memcpy(g_regs.g_xmm, x, sizeof x);
    } else {
''' + indent(old[start:stop], '    ') + '    }\n'
    return text.replace(old, INIT + old[:start] + fast + old[stop:])
