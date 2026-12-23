"""Counts of the file cache that two of the title's threads change (shared_counts.py)."""
from pathlib import Path
import re
import subprocess
import tempfile

import shared_counts

GEN = Path(__file__).resolve().parents[1] / 'local/lift/gen'

# The two forms the changes have in the lift, one more reader and one less, in
# bodies of our own: only the names are the title's.
RAISE = '''void sub_00097CB0(void)
{
loc_00000001: ;
    ecx = MEM32(edi + 0xC);
    ecx++;
    seen = ecx;
    MEM32(edi + 0xC) = ecx;
}
'''
LOWER = '''void sub_00095750(void)
{
loc_00000002: ;
    edx = MEM32(esi + 0xC);
    edx--;
    left = edx;
    MEM32(esi + 0xC) = edx;
    if (left) goto loc_00000004;

loc_00000003: ;
    zero++;
loc_00000004: ;
}
'''
HARNESS = '''#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
static uint32_t ram[16]; static _Thread_local uint32_t ecx, edx, esi, edi, seen, left, zero;
#define XBOX_PTR(a) ((uintptr_t)ram + (a))
#define MEM32(a) (*(volatile uint32_t *)XBOX_PTR(a))
%s
enum { ROUNDS = 2000000 };
static void *reader(void *p) { for (int i = 0; i < ROUNDS; i++) { edi = 16; sub_00097CB0(); } return p; }
static void *game(void *p) { for (int i = 0; i < ROUNDS; i++) { esi = 16; sub_00095750(); } return p; }
int main(void) {
    pthread_t a, b;
    ram[7] = 5;
    pthread_create(&a, 0, reader, 0); pthread_create(&b, 0, game, 0);
    pthread_join(a, 0); pthread_join(b, 0);
    /* The old value is what both go on with. */
    uint32_t count = ram[7]; edi = esi = 16; sub_00097CB0();
    if (seen != count + 1 || ecx != seen) return 2;
    ram[7] = 1; sub_00095750();
    if (edx || left || zero != 1 || ram[7]) return 3;
    return count != 5;
}
'''


def check():
    fixed, done = shared_counts.repair(RAISE + LOWER)
    assert done == ['sub_00097CB0', 'sub_00095750'] and fixed.count('__atomic_fetch_add') == 2
    with tempfile.TemporaryDirectory() as tmp:
        for text, expected in ((RAISE + LOWER, 1), (fixed, 0)):
            (Path(tmp) / 't.c').write_text(HARNESS % text)
            subprocess.run(['clang-21', '-w', '-O1', '-pthread', 't.c', '-o', 't'], cwd=tmp, check=True)
            assert subprocess.run(['./t'], cwd=tmp).returncode == expected
    # Left alone: other functions, a call or a jump on the way.
    for old, new in (('sub_00095750', 'sub_00095751'), ('    edx--;', '    edx--;\n    goto loc_00000003;'),
                     ('    edx--;', '    edx--;\n    RECOMP_ABI_CALL(2u, sub_00000002);')):
        text = LOWER.replace(old, new)
        assert text != LOWER and shared_counts.repair(text) == (text, []), new


def retail():
    done = []
    for path in sorted(GEN.rglob('*.c')):
        text = path.read_text()
        fixed, names = shared_counts.repair(text)
        assert bool(names) == (fixed != text) and shared_counts.repair(fixed) == (fixed, [])
        # Each change turns one load into the addition and drops one store.
        old, new = text.split('\n'), fixed.split('\n')
        assert len(old) - len(new) == len(names)
        assert fixed.count('__atomic_fetch_add') == len(names)
        kept = [line for line in new if '__atomic_fetch_add' not in line]
        rest = iter(old)
        assert all(line in rest for line in kept)
        done += names
        # Whoever else touches the count of a cache block must be in the list.
        for name, body in ((m.group(1), m.group()) for m in shared_counts.FUNCTION.finditer(fixed)):
            if 'MEM32(0x46B1B8)' in body:
                assert not re.search(r'(e\w\w) = MEM32\((e\w\w \+ 0xC)\);\n    \1(--|\+\+);\n', body), name
    shared_counts.check_retail(done)
    print(f'shared counts: {len(done)} changes in {len(set(done))} functions')


check()
if (GEN / 'recomp_types.h').exists():
    retail()
print('test_shared_counts OK')
