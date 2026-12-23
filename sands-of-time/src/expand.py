"""Native loops for the title's indexed-to-flat mesh copies.

expand_triangles.inc explains what they do. The lift's own code still writes
the push buffer's header words between two runs of triangles."""
from pathlib import Path
import re

import localize

# routine: the loop's triangle and output registers, the offsets of the mesh
# description and of the "no headers" flag from esp, the texture coordinates
LOOPS = {
    '000D1190': ('ebp', 'edi', 0x28, 0x4C, 'SANDS_UV_NONE'),
    '000D1360': ('ebp', 'edi', 0x28, 0x50, 'SANDS_UV_NEXT'),
    '000D1530': ('edi', 'ebp', 0x28, 0x4C, 'SANDS_UV_SHARED'),
    '000D1700': ('edi', 'ebp', 0x28, 0x4C, 'SANDS_UV_INDEXED'),
}


def loops(text):
    for fn, (tri, out, ctx, flat, uvs) in LOOPS.items():
        old = localize.extract(text, 'sub_' + fn)
        start = re.findall(r'\n(loc_\w+): ;\n    esi = 0; /\* xor self \*/\n', old)
        stop = re.findall(r'\n(loc_\w+): ;\n    SET_LO8\(eax, MEM8\(esp \+ 0x%X\)\);\n'
                          r'[^\n]*\n    %s = %s \+ 0x10;' % (flat, tri, tri), old)
        if len(start) != 1 or len(stop) != 1:
            raise ValueError(f'sub_{fn}: triangle loop not recognised')
        head, tail = f'\n{start[0]}: ;\n', f'\n{stop[0]}: ;\n'
        a, b = old.index(head) + len(head), old.index(tail)
        if old.count('RECOMP_ABI_CALL', a, b) != 1 or f'if (CMP_B(_fa, _fb)) goto {start[0]};' not in old[b:]:
            raise ValueError(f'sub_{fn}: unexpected triangle loop')
        extra = '    xmm0 = XMM_ZERO();\n' if uvs == 'SANDS_UV_NONE' else ''
        run = f"""    {{
        int flat = MEM8(esp + 0x{flat:X}) != 0;
        uint32_t cx, dx, n = sands_expand((uint8_t *)g_xbox_mem_offset, esp + 0x{ctx:X}, {tri}, ebx, {out},
                                          MEM32(esp + 0x10), flat, &cx, &dx, {uvs});
        ecx = cx; edx = dx; esi = 3;
        {out} += n * 0x6Cu;
        {tri} += (n - 1u) * 0x10u; /* the last triangle's step is below */
        if (!flat) MEM32(esp + 0x10) -= n - 1u;
    }}
{extra}"""
        text = text.replace(old, old[:a] + run + old[b:])
    first = 'void sub_000D1190(void)\n{'
    return text.replace(first, Path(__file__).with_name('expand_triangles.inc').read_text() + first, 1)
