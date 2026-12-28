"""A journal with made-up programs goes through recipe.py and back to the
renderer, first with just the disc and then with the assembler too."""
from pathlib import Path
import struct
import subprocess
import tempfile

import recipe
import warm_seed

here = Path(__file__).resolve().parent
disc = (0xFEDCBA98, 1, 2, 3)
later = tuple(range(20, 28))
pixel = tuple(range(100, 100 + recipe.PS_WORDS))


def key(mask, vs=(), has_ps=0):
    state = (0, 5 if has_ps > 1 else 4 if vs else 0, mask, 0, 1, 0, 0x8006, 3, 1, 0x203, 0, 0,
             0x8000009B if vs else 0, 0, 0)
    return struct.pack('=18I', *state, 42, len(vs) // 4, has_ps) + \
        struct.pack(f'={len(vs)}I', *vs).ljust(recipe.VS_WORDS * 4, b'\0') + \
        (struct.pack('=41I', *pixel) if has_ps == 1 else bytes(recipe.PS_WORDS * 4))


keys = [key(1, disc, 1), key(2, disc, 0x6500), key(3, later, 1), key(4)]
records = []
for serial, draw in enumerate(keys + keys[:1], 1):
    record = struct.pack('=I', serial) + draw
    records.append(record + struct.pack('=I', warm_seed.checksum(record)))
header = warm_seed.HEADER.pack(warm_seed.MAGIC, 1, 12345, len(records[0]), warm_seed.LIMIT)

source = (here / 'test_prewarm.c').read_text().split('static NgTranslatedVertex vs;')[0] + r'''
#include "recipe.h"
static SandsWarmKey expected[4];
static unsigned seen;
static void check(const SandsWarmKey *k)
{
    NgPipelineKey native;
    unsigned i = k->state[2] - 1;
    assert(i < 4 && !(seen & (1u << i)));
    assert(!memcmp(k, &expected[i], sizeof *k) && sands_warm_unpack(&native, k));
    seen |= 1u << i;
}

int main(void)
{
    uint32_t table[5 + 2 * 4 + 41 + 4 * 19];
    FILE *f = fopen("table", "rb");
    assert(f && fread(table, sizeof table, 1, f) == 1 && fgetc(f) == EOF);
    fclose(f);
    f = fopen("draws", "rb");
    assert(f && fread(expected, sizeof expected, 1, f) == 1);
    fclose(f);
    SandsRecipe *r = sands_recipe_open(table, sizeof table);
    assert(r && r->programs == 2 && r->draws == 4 && !r->found);
    assert(sands_recipe_missing(r, 0)->key == UINT32_MAX && sands_recipe_missing(r, 1)->key == 0xA50D);
    assert(!sands_recipe_missing(r, 2));
    uint32_t words[4] = {0, 1, 2, 3};
    sands_recipe_match(r, words, 1);
    sands_recipe_match(r, words, NV2A_VSH_SLOTS + 1);
    assert(!r->found && sands_recipe_visit(r, check) == 1 && seen == 8);
    memcpy(words, expected[0].vs, sizeof words);
    sands_recipe_match(r, words, 1);
    sands_recipe_match(r, words, 1);
    words[0] = 0;
    assert(r->found == 1 && !sands_recipe_missing(r, 0) && sands_recipe_visit(r, check) == 2 && seen == 11);
    assert(!sands_recipe_visit(r, check));
    sands_recipe_match(r, expected[2].vs, 2);
    assert(r->found == 2 && !sands_recipe_missing(r, 1));
    assert(sands_recipe_visit(r, check) == 1 && seen == 15);
    assert(!sands_recipe_visit(r, check));
    free(r);

    for (size_t i = 0; i < sizeof table; i++) assert(!sands_recipe_open(table, i));
    const unsigned last = sizeof table / 4 - 19;
    const uint32_t bad[][2] = {
        {0, 0}, {2, UINT32_MAX}, {3, UINT32_MAX}, {4, UINT32_MAX}, {4, 3},
        {7, 0}, {11, NV2A_VSH_SLOTS + 1}, {last + 17, 2}, {last + 18, 1},
        {last + 16, 1}, {last - 1, 1}
    };
    for (size_t i = 0; i < sizeof bad / sizeof *bad; i++) {
        uint32_t *field = &table[bad[i][0]], was = *field;
        *field = bad[i][1];
        assert(!sands_recipe_open(table, sizeof table));
        *field = was;
    }
    table[7] = 2;  /* right sum, wrong instruction count */
    r = sands_recipe_open(table, sizeof table);
    assert(r);
    sands_recipe_match(r, expected[0].vs, 1);
    assert(!r->found);
    free(r);
}
'''

with tempfile.TemporaryDirectory() as tmp:
    tmp = Path(tmp)
    (tmp / 'journal').write_bytes(header + b''.join(records))
    (tmp / 'disc').write_bytes(struct.pack('=5I', 1, *disc))
    (tmp / 'generated').write_bytes(struct.pack('=9I', 2, *later))
    (tmp / 'keys').write_text('a50d\n')
    text = recipe.make([tmp / 'journal'], tmp / 'disc', tmp / 'keys', tmp / 'generated')
    (tmp / 'table').write_bytes(recipe.table(text))
    (tmp / 'draws').write_bytes(b''.join(keys))
    (tmp / 'test.c').write_text(source)
    subprocess.run(['clang-21', '-std=c11', '-O2', '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
                    f'-I{here}', 'test.c', '-o', 'test'], cwd=tmp, check=True)
    subprocess.run(['./test'], cwd=tmp, check=True)
print('pipeline recipe OK')
