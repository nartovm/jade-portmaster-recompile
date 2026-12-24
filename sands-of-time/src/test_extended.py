"""80-bit memory operands (extended.py), against the host's own long double."""
from pathlib import Path
import platform
import subprocess
import tempfile

import extended

GEN = Path(__file__).resolve().parents[1] / 'local/lift/gen'

PROBE = r'''#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
%s
int main(void)
{
    /* pi / 2 as the C library keeps it. */
    static const uint8_t half_pi[10] = {0x35, 0xC2, 0x68, 0x21, 0xA2, 0xDA, 0x0F, 0xC9, 0xFF, 0x3F};
    uint8_t b[16] = {0};
    static const double with[] = {0.0, -0.0, 1.0, -1.0, 1.5707963267948966, -2.5e-310, 5e-324, 1e300, -1.7976931348623157e308, INFINITY, -INFINITY};
    if (sands_ld80(half_pi) != 1.5707963267948966) return 1;
    for (unsigned i = 0; i < sizeof with / sizeof *with; i++) {
        sands_st80(b, with[i]);
        double back = sands_ld80(b);
        if (memcmp(&back, &with[i], 8)) return 2;
#if defined(__x86_64__)
        long double x = 0; memcpy(&x, b, 10);
        if (x != (long double)with[i] || !signbit(x) != !signbit(with[i])) return 3;
#endif
    }
    sands_st80(b, NAN);
    if (!isnan(sands_ld80(b))) return 4;
    return 0;
}
'''

text = '    fp_push(MEMF(0x42D732)); /* fld */\n    fp_push(MEMF(esp + 4)); /* fld float */\n    /* fstp xword ptr [ebp - 0x9e] */\n'
fixed, n = extended.repair(text)
assert n == 2 and 'XBOX_PTR(0x42D732)' in fixed and 'fld float' in fixed and 'XBOX_PTR(ebp - 0x9E), fp_top()); fp_pop();' in fixed
assert extended.repair(fixed) == (fixed, 0)
with tempfile.TemporaryDirectory() as tmp:
    c, exe = Path(tmp) / 'p.c', Path(tmp) / 'p'
    c.write_text(PROBE % extended.HELPERS)
    subprocess.run(['cc', '-O2', '-Wall', '-Werror', '-o', exe, c, '-lm'], check=True)
    subprocess.run([exe], check=True)
if (GEN / 'recomp_types.h').exists():
    extended.check_retail(sum(extended.repair(p.read_text())[1] for p in sorted(GEN.rglob('*.c'))))
print('test_extended OK', platform.machine())
