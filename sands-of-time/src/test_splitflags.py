"""Jumps whose compare the lift left before the padding (splitflags.py)."""
from pathlib import Path
import subprocess
import tempfile

import splitflags

GEN = Path(__file__).resolve().parents[1] / 'local/lift/gen'

# A search of eight slots whose compare stands before the padding, the way the
# camera's came out of the lift. The routine itself is made up.
LOOP = '''void sub_00000001(void)
{
    int _flags = 0; /* fallback flag var */
    uint32_t _fa = 0, _fb = 0;
    int32_t _fas = 0, _fbs = 0;

loc_00000010: ;
    if (MEM32(esi + ebx * 4u) == wanted) goto loc_00000030;

loc_00000014: ;
    ebx++;
    _fa = (uint32_t)(ebx) & 0xFFFFFFFFu; _fb = (uint32_t)(8) & 0xFFFFFFFFu;
    _fas = (int32_t)(int32_t)(_fa); _fbs = (int32_t)(int32_t)(_fb); /* cmp ebx, 8 (32-bit) */
    _cf = (int)(_fa < _fb);
    goto loc_00000020;

    /* nop */

loc_00000020: ;
    MEM32(ebp) = ebx;
    if (_flags /* jl: less (signed <) */) goto loc_00000010;

loc_00000022: ;
    return;

loc_00000030: ;
    found = 1;
}
'''
HARNESS = '''#include <stdint.h>
#include <stdio.h>
static uint32_t ram[16], ebx, esi, ebp, wanted = 1; static int _cf, found;
#define MEM32(a) ram[(a) / 4]
#define CMP_L(a, b) ((a) < (b))
%s
int main(void) {
    for (int slot = 0; slot < 10; slot++) {
        for (int i = 0; i < 16; i++) ram[i] = i == slot;
        ebx = esi = 0; ebp = 60; found = 0;
        sub_00000001();
        if (found != (slot < 8)) { printf("slot %%d: found %%d\\n", slot, found); return 1; }
    }
    return 0;
}
'''


def check():
    fixed, jumps = splitflags.repair(LOOP)
    assert jumps == [('00000020', 'jl')] and '_flags /*' not in fixed
    with tempfile.TemporaryDirectory() as tmp:
        for text, expected in ((LOOP, 1), (fixed, 0)):
            (Path(tmp) / 't.c').write_text(HARNESS % text)
            subprocess.run(['clang-21', '-w', '-O1', 't.c', '-o', 't'], cwd=tmp, check=True)
            assert subprocess.run(['./t'], cwd=tmp, capture_output=True).returncode == expected
    # comiss: below is also true for unordered operands, above-or-equal is not.
    cmp = LOOP[LOOP.index('    _fas = (int32_t)(int32_t)(_fa); _fbs'):LOOP.index('    _cf = (int)')]
    sse = LOOP.replace(cmp, '    _fca = xmm1.f[0]; _fcb = xmm0.f[0]; /* comiss */\n')
    for jcc, condition in (('jb', '_fca < _fcb || (_fca != _fca || _fcb != _fcb)'), ('jae', '_fca >= _fcb')):
        text, jumps = splitflags.repair(sse.replace('jl:', jcc + ':'))
        assert jumps == [('00000020', jcc)] and f'if (({condition}) /*' in text
    # Left alone: another way in, a flag written on the way, a jump the
    # compare does not decide, an 8-bit compare (other operand width).
    for old, new in (('    found = 1;', '    goto loc_00000020;'),
                     ('    MEM32(ebp) = ebx;', '    _fa = (uint32_t)(ebp) & 0xFFFFFFFFu;'),
                     ('    MEM32(ebp) = ebx;', '    PUSH32(esp, 1u); RECOMP_ABI_CALL(2u, sub_00000002);'),
                     ('jl:', 'jp:'), ('jl:', 'jo:'), ('(32-bit)', '(8-bit)')):
        text = LOOP.replace(old, new)
        assert text != LOOP and splitflags.repair(text) == (text, []), new
    # The second half of a 64-bit compare.
    halves = '''void sub_00000002(void)
{
    _fa = (uint32_t)(ebx) & 0xFFFFFFFFu; _fas = (int32_t)(int32_t)(_fa); /* sbb result */
    MEM32(ebp) = ebx;
    if ((_fas < 0)) goto loc_00000050; /* js: sign (negative) */

loc_00000040: ;
    if (_flags /* jg: greater (signed >) */) goto loc_00000060;
}
'''
    text, jumps = splitflags.repair(halves)
    assert jumps == [('00000040', 'jg')] and 'if ((_fas > 0) /*' in text
    assert splitflags.repair(halves.replace('goto loc_00000050', 'goto loc_00000040'))[1] == []


def retail():
    done = []
    for path in sorted(GEN.rglob('*.c')):
        text = path.read_text()
        fixed, jumps = splitflags.repair(text)
        assert bool(jumps) == (fixed != text) and splitflags.repair(fixed) == (fixed, [])
        # Nothing but those conditions changes.
        changed = [(a, b) for a, b in zip(text.split('\n'), fixed.split('\n')) if a != b]
        assert len(changed) == len(jumps) and len(text.split('\n')) == len(fixed.split('\n'))
        assert all('if (_flags /*' in a for a, b in changed)
        done += jumps
    splitflags.check_retail(done)
    print(f'split flags: {len(done)} jumps at {len(set(done))} addresses')


check()
if (GEN / 'recomp_types.h').exists():
    retail()
print('test_splitflags OK')
