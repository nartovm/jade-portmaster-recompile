"""Give the lifted code back its 80-bit constants.

The lift reads `fld xword ptr [x]` as a 32-bit float: the low half of the
number's mantissa. The C library keeps pi / 2 that way for the arc sine of
exactly 1 and -1, and the lift made both about zero, so a direction that lay
exactly along an axis came out a quarter turn wrong. `fstp xword ptr [x]` was
left as a comment, with its value still on the stack."""
import re

LOAD = re.compile(r'fp_push\(MEMF\(([^()]*)\)\); /\* fld \*/')
STORE = re.compile(r'^    /\* fstp xword ptr \[(e\w\w) ([-+]) (0x[0-9a-f]+|\d+)\] \*/$', re.M)
ANCHOR = '#define RECOMP_FP_PC(x)'
# What the retail lift holds: loads of the C library and of XACT's maths.
RETAIL = 17

HELPERS = '''/* sands: 80-bit memory operands (extended.py). */
static inline double sands_ld80(const volatile uint8_t *p)
{
    uint64_t mantissa; uint16_t sign; double v;
    memcpy(&mantissa, (const void *)p, 8); memcpy(&sign, (const void *)(p + 8), 2);
    if ((sign & 0x7FFF) == 0x7FFF) v = (mantissa << 1) ? (double)NAN : (double)INFINITY;
    else v = ldexp((double)mantissa, (sign & 0x7FFF) - 16383 - 63);
    return (sign & 0x8000) ? -v : v;
}
static inline void sands_st80(volatile uint8_t *p, double v)
{
    uint64_t mantissa = 0; uint16_t sign = signbit(v) ? 0x8000 : 0; int e;
    if (v != v) { mantissa = 0xC000000000000000ull; sign |= 0x7FFF; }
    else if (isinf(v)) { mantissa = 0x8000000000000000ull; sign |= 0x7FFF; }
    else if (v != 0.0) { mantissa = (uint64_t)ldexp(frexp(fabs(v), &e), 64); sign |= (uint16_t)(e - 1 + 16383); }
    memcpy((void *)p, &mantissa, 8); memcpy((void *)(p + 8), &sign, 2);
}
'''


def types(text):
    """recomp_types.h with the two helpers."""
    assert text.count(ANCHOR) == 1
    return text.replace(ANCHOR, HELPERS + ANCHOR)


def repair(text):
    """The text with those operands, and how many there were."""
    text, loads = LOAD.subn(r'fp_push(sands_ld80((const volatile uint8_t *)XBOX_PTR(\1))); /* fld m80 */', text)
    text, stores = STORE.subn(lambda m: f'    sands_st80((volatile uint8_t *)XBOX_PTR({m[1]} {m[2]} {m[3].upper().replace("X", "x")}), fp_top()); fp_pop(); /* fstp m80 */', text)
    return text, loads + stores


def check_retail(count):
    if count != RETAIL:
        raise ValueError(f'80-bit operands: {count}, expected {RETAIL}')
