"""The guest's XMM registers as vectors of the host.

The lift keeps an XMM register as a union of arrays of four numbers and
computes lane by lane; what is written as one kind of number and read as
another then goes through memory or the integer registers. With vectors of the
same names in the union (`x.f[0]` reads and writes a lane of a vector just as
well) every access is one of the whole register, and the compiler keeps it in
one. The results are the same bits (test_sse.py), except which NaN comes out
where both operands are NaNs. More than half of Warrior Within's title thread
is this arithmetic; The Sands of Time does most of its own on the x87.

Guest memory is read and written in the widths of the x86 instructions, still
volatile, in one access where the lift made two or four."""
import re

UNION = '''typedef union RecompXmm {
    float    f[4];
    double   d[2];
    uint32_t u[4];
    int32_t  i[4];
    uint64_t q[2];
} RecompXmm;
'''
VECTORS = '''/* sse.py: vectors, whose lanes are still f[0]..f[3] and so on. */
typedef float    SandsF4 __attribute__((vector_size(16)));
typedef double   SandsD2 __attribute__((vector_size(16)));
typedef uint32_t SandsU4 __attribute__((vector_size(16)));
typedef int32_t  SandsI4 __attribute__((vector_size(16)));
typedef uint64_t SandsQ2 __attribute__((vector_size(16)));
typedef union RecompXmm {
    SandsF4 f;
    SandsD2 d;
    SandsU4 u;
    SandsI4 i;
    SandsQ2 q;
} RecompXmm;
'''


def once(text, old, new):
    assert text.count(old) == 1, (text.count(old), old)
    return text.replace(old, new)


def regs(text):
    """sands_regs.h of the lifted code."""
    return once(text, UNION, VECTORS)


MEMORY = '''/* sse.py: one access of the instruction's width, through the XBOX_PTR of the
 * place it is used at (guest.h). The guest may be off by any four bytes. */
typedef float  SandsF4u __attribute__((vector_size(16), aligned(1)));
typedef double SandsD1u __attribute__((aligned(1)));
static inline RecompXmm sands_xmm_load(const volatile void *p) {
    RecompXmm r; r.f = *(const volatile SandsF4u *)p; return r;
}
#define XMM_MEM(addr) sands_xmm_load((const volatile void *)XBOX_PTR(addr))
#define XMM_LOAD_LOW(dst, addr)  ((void)((dst).d[0] = *(const volatile SandsD1u *)XBOX_PTR(addr)))
#define XMM_LOAD_HIGH(dst, addr) ((void)((dst).d[1] = *(const volatile SandsD1u *)XBOX_PTR(addr)))
#define XMM_STORE(addr, src)      ((void)(*(volatile SandsF4u *)XBOX_PTR(addr) = (src).f))
#define XMM_STORE_LOW(addr, src)  ((void)(*(volatile SandsD1u *)XBOX_PTR(addr) = (src).d[0]))
#define XMM_STORE_HIGH(addr, src) ((void)(*(volatile SandsD1u *)XBOX_PTR(addr) = (src).d[1]))
'''
WHOLE = {'ADD': 'a.f + b.f', 'SUB': 'a.f - b.f', 'MUL': 'a.f * b.f', 'DIV': 'a.f / b.f'}
BITS = {'AND': 'a.u & b.u', 'OR': 'a.u | b.u', 'XOR': 'a.u ^ b.u', 'ANDN': '~a.u & b.u',
        'CMP_EQ': '(SandsU4)(a.f == b.f)', 'CMP_LT': '(SandsU4)(a.f < b.f)', 'CMP_LE': '(SandsU4)(a.f <= b.f)', 'CMP_NEQ': '(SandsU4)(a.f != b.f)'}


def types(text):
    """recomp_types.h, after localize.check_guest_helpers has seen the lift's own."""
    text = once(text, UNION, VECTORS)
    a = text.index('static inline RecompXmm XMM_MEM(uint32_t addr) {')
    b = text.index('/** movlhps: dst high = src low. */')
    text = text[:a] + MEMORY + '\n' + text[b:]
    for name, value in WHOLE.items():
        text, n = re.subn(r'RECOMP_XMM_LANEWISE\(XMM_%s, [^\n]*\)\n' % name,
                          f'static inline RecompXmm XMM_{name}(RecompXmm a, RecompXmm b) {{ RecompXmm r; r.f = {value}; return r; }}\n', text)
        assert n == 1, name
    for name, value in BITS.items():
        text, n = re.subn(r'RECOMP_XMM_BITWISE\(XMM_%s, [^\n]*\)\n' % name,
                          f'static inline RecompXmm XMM_{name}(RecompXmm a, RecompXmm b) {{ RecompXmm r; r.u = {value}; return r; }}\n', text)
        assert n == 1, name
    for name, sign in (('MIN', '<'), ('MAX', '>')):         # the second operand where unordered or equal
        text, n = re.subn(r'RECOMP_XMM_LANEWISE\(XMM_%s, [^\n]*\)\n' % name,
                          f'static inline RecompXmm XMM_{name}(RecompXmm a, RecompXmm b) {{\n    const SandsU4 m = (SandsU4)(a.f {sign} b.f);\n'
                          '    RecompXmm r; r.u = (a.u & m) | (b.u & ~m); return r;\n}\n', text)
        assert n == 1, name
    return text


STORE = '''    for (unsigned i = 0; i < count; ++i)
        *(volatile uint32_t *)sands_guest_ptr(base, addr + 4 * i) = value.u[first + i];
'''


def guest(text):
    """guest.h: the stores of the routines with a memory base of their own."""
    return once(text, STORE, '''    if (count == 4) *(volatile SandsF4u *)sands_guest_ptr(base, addr) = value.f;
    else *(volatile SandsD1u *)sands_guest_ptr(base, addr) = value.d[first / 2];
''')


def code(text):
    """Lifted code: a copy of a register is one of a vector, not of a union."""
    return re.sub(r'\b(xmm[0-7]) = (xmm[0-7]);', r'\1.f = \2.f;', text)
