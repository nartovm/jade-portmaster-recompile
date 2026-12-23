"""The built-in table of vertex programs: every program comes back as it was,
nothing else is found, damaged tables are refused."""
from pathlib import Path
import random
import struct
import subprocess
import tempfile

import vsh_table

here = Path(__file__).resolve().parent
rng = random.Random(7)
pool = [rng.randbytes(16) for _ in range(300)]
programs = {}
for n in range(700):
    count = rng.choice([1, 2, 40, 54, 136])
    text = b'xvs.1.1\n' + rng.randbytes(rng.randrange(1, 300))
    programs[text] = struct.pack('<I', count << 16 | 0x2078) + b''.join(rng.choices(pool, k=count))


def cache(items):
    out = [b'SVASM001']
    for text, code in items:
        h = 2166136261
        for b in text + code:
            h = (h ^ b) * 16777619 & 0xFFFFFFFF
        out.append(struct.pack('<3I', len(text), len(code), h) + text + code)
    return b''.join(out)


whole = cache(programs.items())
assert vsh_table.read(whole) == programs
for bad in (whole[:-1], whole[:20] + b'\xee' + whole[21:], b'SVASM000' + whole[8:]):
    try:
        vsh_table.read(bad)
    except (ValueError, struct.error):
        continue
    raise AssertionError('damaged file accepted')
data = vsh_table.table(programs)
TEST = r'''
#include <assert.h>
#include "vsh_cache.h"
int main(int argc, char **argv)
{
    static _Alignas(16) uint8_t table[1 << 22], code[SANDS_ASM_CODE], bad[1 << 22];
    static SandsAsmCache c;
    static SandsAsmTable t;
    FILE *f = fopen(argv[1], "rb");
    size_t n = fread(table, 1, sizeof table, f);
    assert(argc == 3 && sands_asm_table(&t, table, n) && t.programs == 700);
    sands_asm_load(&c, argv[2]);
    assert(c.count == 700 && !c.damaged);
    for (uint32_t i = 0; i < c.count; i++) {
        const SandsAsmEntry *e = &c.entry[i];
        assert(sands_asm_table_find(&t, e->data, e->h.text_size, code) == e->h.code_size);
        assert(!memcmp(code, e->data + e->h.text_size, e->h.code_size));
        assert(!sands_asm_table_find(&t, e->data, e->h.text_size - 1, code));
        e->data[i % e->h.text_size] ^= 1;
        assert(!sands_asm_table_find(&t, e->data, e->h.text_size, code));
    }
    assert(t.hits == 700);
    assert(!sands_asm_table(&t, table, n - 2) && !sands_asm_table(&t, table, 7));
    assert(!sands_asm_table_find(&t, "x", 1, code));          /* a refused table finds nothing */
    memcpy(bad, table, n); bad[0] ^= 1;
    assert(!sands_asm_table(&t, bad, n));
    puts("vertex program table: 700 programs");
    return 0;
}
'''
with tempfile.TemporaryDirectory() as tmp:
    tmp = Path(tmp)
    (tmp / 'table').write_bytes(data)
    (tmp / 'cache').write_bytes(whole)
    (tmp / 'test.c').write_text(TEST)
    subprocess.run(['clang-21', '-std=c11', '-O2', '-Wall', '-Wextra', '-Werror', '-fsanitize=address,undefined', f'-I{here}',
                    'test.c', '-o', 'test'], cwd=tmp, check=True)
    subprocess.run(['./test', 'table', 'cache'], cwd=tmp, check=True)
