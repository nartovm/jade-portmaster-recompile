"""Expose disjoint guest and host storage in eligible lifted functions.

The older, separate matrix transformation below also caches frame slots.

The lifter models the x87 stack as a thread-local array with a thread-local
top, and every [ebp+K] frame slot as a volatile guest memory access. In a
leaf math routine that is nearly all of the work. Here the same statements
run on a local array whose top starts at 0, so every index folds to a
constant and the stack becomes registers, and on local unions for the frame
slots. Guest memory other than the frame, the integer registers, the order
and the rounding of every operation stay as they were.

Refused: frame slots whose address is taken, frame accesses other than 32-bit
integer or float, a frame pointer that changes after the prologue, calls to
functions not listed as safe (a callee may read the caller's frame through
g_ebp or use the x87 stack).
"""
from pathlib import Path
import re


ROUND24_FAST = """static inline double recomp_fp_round24(double x) {
    /* RE-SoT: inside float's normal range the cast is the exact rounding;
     * decided on the exponent bits, the checks below handle the rest. */
    uint64_t bits_;
    memcpy(&bits_, &x, sizeof bits_);
    if ((uint32_t)((bits_ >> 52) & 0x7FFu) - 897u < 253u) return (double)(float)x;
    double ax = fabs(x);"""


# recomp_types.h's declarations of the registers in the structure (regs.h).
REGS_DECLARED = [
    'extern RECOMP_TLS uint32_t g_ebx, g_esi, g_edi;\n',
    'extern RECOMP_TLS double g_fp_stack[8];\n',
    'extern RECOMP_TLS int g_fp_top;\n',
    'extern RECOMP_TLS uint32_t g_fs_base;\n',
    'extern RECOMP_TLS uint32_t g_seh_ebp;\n',
    'extern RECOMP_TLS uint32_t g_ebp;\n',
    'extern RECOMP_TLS int g_df;\n',
    'extern RECOMP_TLS uint16_t g_fp_control_word;\n',
    'extern RECOMP_TLS int g_fp_cmp;\n',
    'extern RECOMP_TLS uint16_t g_fp_cc;\n',
    'extern RECOMP_TLS RecompXmm g_xmm0, g_xmm1, g_xmm2, g_xmm3;\n',
    'extern RECOMP_TLS RecompXmm g_xmm4, g_xmm5, g_xmm6, g_xmm7;\n',
    'extern RECOMP_TLS RecompMmx g_mm0, g_mm1, g_mm2, g_mm3;\n',
    'extern RECOMP_TLS RecompMmx g_mm4, g_mm5, g_mm6, g_mm7;\n',
    'extern RECOMP_TLS uint32_t g_recomp_eflags;\n',
]


def lift_types(types):
    """Use exactly the same header in the game and differential test."""
    head = 'static inline double recomp_fp_round24(double x) {\n    double ax = fabs(x);'
    if types.count(head) != 1:
        raise ValueError('Unexpected x87 rounding helper')
    types = types.replace(head, ROUND24_FAST)
    first = 'extern RECOMP_TLS uint32_t g_eax, g_ecx, g_edx, g_esp;\n'
    for line in [first] + REGS_DECLARED:
        if types.count(line) != 1:
            raise ValueError(f'Unexpected register declaration {line!r}')
    types = types.replace(first, '#include "sands_regs.h"\n')
    for line in REGS_DECLARED:
        types = types.replace(line, '')
    return types


FUNCTION = re.compile(r'^void (sub_[0-9A-F]{8}(?:_gen)?)\(void\)\n\{.*?^\}\n', re.M | re.S)
# In this lift scalar SSE arithmetic writes the low lane, packed arithmetic
# uses the XMM helpers. Reject both spellings and the instruction comments.
FP = re.compile(r'fp_|XMM_(?:MUL|ADD)|\.[fd]\[\d+\] [*+]|\b(?:add|mul)[ps][sd]\b')


def eligible(fn, fp=True):
    """Anything that touches guest memory.

    LLVM can commute floating-point adds and multiplies even without
    fast-math. Where both operands are NaNs, another one's payload can then
    come out (sub_000E17C0 can even read it back as an integer). Nothing else
    differs. x86 and Arm disagree on the default NaN's sign to begin with, and
    these routines were 44 % of the title thread in the Sultan's chamber, so
    they are included. fp=False leaves them out, as before Wave L.
    """
    return (fp or not FP.search(fn)) and any(t in fn for t in ('MEM', 'PUSH', 'POP', 'XBOX_PTR'))


def check_guest_helpers(types):
    """Fail closed if a new lift changes a helper specialised in guest.h."""
    expected = [
        '#define XBOX_PTR(addr) ((uintptr_t)(uint32_t)(addr) + g_xbox_mem_offset)',
        '#define MEM32(addr) (*(volatile uint32_t *)XBOX_PTR(addr))',
        '#define XMM_STORE_LOW(addr, src) recomp_xmm_store_half((addr), (src), 0)',
        '#define XMM_STORE_HIGH(addr, src) recomp_xmm_store_half((addr), (src), 1)',
        '''static inline void XMM_STORE(uint32_t addr, RecompXmm v) {
            MEM32(addr) = v.u[0]; MEM32(addr + 4) = v.u[1];
            MEM32(addr + 8) = v.u[2]; MEM32(addr + 12) = v.u[3];
        }''',
        '''static inline void recomp_xmm_store_half(uint32_t addr, RecompXmm src, int high) {
            MEM32(addr) = src.u[high * 2];
            MEM32(addr + 4) = src.u[high * 2 + 1];
        }''',
    ]
    compact = ' '.join(types.split())
    for helper in expected:
        if compact.count(' '.join(helper.split())) != 1:
            raise ValueError(f'Unexpected Xbox memory helper: {helper.splitlines()[0]}')


GUEST = Path(__file__).with_name('guest.h').read_text()
BEGIN = '''#pragma push_macro("XBOX_PTR")
#undef XBOX_PTR
#define XBOX_PTR(addr) sands_guest_ptr(sands_base_, (addr))
'''
END = '#pragma pop_macro("XBOX_PTR")\n'


def small_callees(text):
    """Small same-file callees of FP routines.

    These are candidates for inlining, which could otherwise change the
    caller's register allocation. Memory operations are a better proxy for
    cost than lines of generated flag calculations (most disappear at -O2).
    The cutoffs are empirical for the pinned lift and clang 21.
    """
    small = {}
    callers = []
    for m in FUNCTION.finditer(text):
        if FP.search(m[0]):
            callers.append(m[0])
        elif m[0].count('MEM') <= 16 and ('CALL' not in m[0] or len(m[0]) <= 2048):
            small[m[1]] = m[0]
    skip = set()
    while callers:
        for name in re.findall(r'\bsub_[0-9A-F]{8}(?:_gen)?\b', callers.pop()):
            if name in small and name not in skip:
                skip.add(name)
                callers.append(small[name])
    return skip


def optimise(text, fp=True):
    """Give just the selected bodies a local, immutable Xbox memory base."""
    skip = set() if fp else small_callees(text)

    def rewrite(match):
        fn = match[0]
        if match[1] in skip or not eligible(fn, fp):
            return fn
        # The fast path of rep movs is already memcpy. Unrolling its
        # direction/overlap fallback can double the size of hot loops.
        loop = 'for (_i = 0; _i < ecx; _i++) MEM'
        fn = fn.replace(loop, '_Pragma("clang loop unroll(disable)") ' + loop)
        # XMM stores are defined before these macros, so rebind them too.
        for suffix, start, count in (('_LOW', 0, 2), ('_HIGH', 2, 2), ('', 0, 4)):
            fn = fn.replace(f'XMM_STORE{suffix}(', f'sands_store(sands_base_, {start}, {count}, ')
        return BEGIN + fn.replace('{\n', '{\n    const uintptr_t sands_base_ = g_xbox_mem_offset;\n', 1) + END

    result = FUNCTION.sub(rewrite, text)
    if result == text:
        return text
    pos = result.index(BEGIN)
    return result[:pos] + GUEST + result[pos:]


SLOT = re.compile(r'\bMEM(32|F)\(ebp \+ (-?(?:0x[0-9A-Fa-f]+|[0-9]+))\)')
OTHER_FRAME = re.compile(r'\b[S]?MEM(?:8|16|D|64|S?32|F)?\w*\(ebp[^)]*\)')
CALL = re.compile(r'RECOMP_ABI_CALL\(0x[0-9A-Fa-f]+u, (sub_[0-9A-Fa-f]+)\)')


# Same values as recomp_fp_round24: inside float's normal range the cast is
# exact rounding to 24 bits. Decided on the double's exponent bits, then the
# original handles zero, denormals, overflow, NaN and infinity.
ROUND24 = r"""
#ifndef SANDS_FP_ROUND24
#define SANDS_FP_ROUND24
static inline double sands_fp_round24(double x)
{
    uint64_t bits;
    memcpy(&bits, &x, sizeof bits);
    if ((uint32_t)((bits >> 52) & 0x7FFu) - 897u < 253u) return (double)(float)x;
    return recomp_fp_round24(x);
}
#endif
"""


def extract(source, name):
    """The function's definition, from 'void name(void)' to its closing brace."""
    head = f'void {name}(void)\n{{'
    if source.count(head) != 1:
        raise ValueError(f'{name}: definition not found once')
    start = source.index(head)
    end = source.index('\n}\n', start) + 3
    return source[start:end]


def slot_name(offset):
    value = int(offset, 0)
    return f'S_m{-value}' if value < 0 else f'S_p{value}'


def localize(fn, name, safe_callees=()):
    body = fn
    calls = set(CALL.findall(body))
    if calls - set(safe_callees):
        raise ValueError(f'{name}: calls {sorted(calls - set(safe_callees))}')
    if 'ICALL' in body or 'RECOMP_SEH' in body or 'setjmp' in body:
        raise ValueError(f'{name}: indirect calls or exception frames')
    # The frame pointer: set once in the prologue, used again only to leave.
    assigns = re.findall(r'^\s*ebp = ([^;]+);', body, re.M)
    if assigns != ['g_ebp', 'esp']:
        raise ValueError(f'{name}: frame pointer assigned {assigns}')
    if body.count('POP32(esp, ebp)') != body.count('esp = ebp;'):
        raise ValueError(f'{name}: unexpected epilogue')
    slots = sorted({offset for _, offset in SLOT.findall(body)}, key=lambda o: int(o, 0))
    rest = SLOT.sub('', body)
    if OTHER_FRAME.search(rest):
        raise ValueError(f'{name}: frame access {OTHER_FRAME.search(rest).group(0)}')
    # Any other use of ebp in an expression could pass a slot's address on.
    for line in rest.splitlines():
        code = line.split('/*')[0]
        if re.search(r'\bebp\b', code) and not re.match(
                r'\s*(uint32_t ebp = 0;|ebp = g_ebp;|ebp = esp;|g_ebp = ebp;|g_seh_ebp = ebp;|'
                r'esp = ebp;|POP32\(esp, ebp\);|PUSH32\(esp, ebp\);)', code):
            raise ValueError(f'{name}: ebp used in {code.strip()!r}')
    body = SLOT.sub(lambda m: f'{slot_name(m.group(2))}.{"u" if m.group(1) == "32" else "f"}', body)
    body = body.replace('g_fp_stack', 'fp_stack_').replace('g_fp_top', 'fp_top_')
    # The precision control is read once when neither the routine nor its
    # callees load a control word (listed callees are checked by hand).
    if 'g_fp_control_word' in body:
        raise ValueError(f'{name}: changes the x87 control word')
    decl = ('    double fp_stack_[8];\n    unsigned fp_top_ = 0;\n'
            '    const uint16_t fp_cw_ = g_fp_control_word;\n' +
            ''.join(f'    union {{ uint32_t u; float f; }} {slot_name(o)};\n' for o in slots))
    head = f'void {name}(void)\n{{\n'
    body = body.replace(head, head + decl, 1)
    body = ('#undef RECOMP_FP_PC\n'
            '#define RECOMP_FP_PC(x) ((fp_cw_ & 0x300u) ? (double)(x) : sands_fp_round24(x))\n'
            + body +
            '#undef RECOMP_FP_PC\n'
            '#define RECOMP_FP_PC(x) ((g_fp_control_word & 0x300u) ? (double)(x) : recomp_fp_round24(x))\n')
    prologue = '    ebp = esp;\n'
    if body.count(prologue) != 1:
        raise ValueError(f'{name}: prologue')
    load = ''.join(f'    {slot_name(o)}.u = MEM32(ebp + {o});\n' for o in slots)
    body = body.replace(prologue, prologue + load, 1)
    # Values still on the local stack leave on the thread's x87 stack, deepest
    # first, as the original would have left them there.
    export = ('{ unsigned _d = (0u - fp_top_) & 7u, _i; for (_i = _d; _i-- > 0; ) { '
              'g_fp_top = (g_fp_top + 7u) & 7u; g_fp_stack[g_fp_top] = fp_stack_[(fp_top_ + _i) & 7u]; } } ')
    body = re.sub(r'(esp \+= \d+; )?return;', lambda m: export + m.group(0), body)
    return body


def harness(original, local, name, callees, inputs):
    """A host test: both versions from the same state, every observable compared.
    inputs: C statements that set up guest memory and the stack for one call,
    with 'r' a 32-bit random source; see prepare.py for the matrix routine."""
    return f'''#define RECOMP_GENERATED_CODE
#include "recomp_types.h"
#include <stdio.h>
#include <stdlib.h>
RECOMP_TLS uint32_t g_eax, g_ecx, g_edx, g_esp, g_ebx, g_esi, g_edi, g_ebp, g_seh_ebp;
RECOMP_TLS double g_fp_stack[8];
RECOMP_TLS int g_fp_top;
RECOMP_TLS uint16_t g_fp_control_word;
ptrdiff_t g_xbox_mem_offset;
{ROUND24}
{callees}
#define {name} sands_original
{original}
#undef {name}
#define {name} sands_local
{local}
#undef {name}
enum {{ BASE = 0x100000u, SIZE = 1u << 16 }};
static uint8_t mem[SIZE], before[SIZE], after[SIZE];
static uint32_t seed = 1;
static uint32_t r(void) {{ seed = seed * 1103515245u + 12345u; return seed >> 1 ^ seed << 7; }}
static int float_nan(uint32_t x) {{ return (x & 0x7F800000u) == 0x7F800000u && (x & 0x007FFFFFu); }}
static int double_nan_high(uint32_t x) {{ return (x & 0x7FF00000u) == 0x7FF00000u && (x & 0x000FFFFFu); }}
typedef struct {{ uint32_t eax, ecx, edx, esp, ebx, esi, edi, ebp, seh; int top; double st[8]; }} State;
static void save(State *s) {{
    s->eax = g_eax; s->ecx = g_ecx; s->edx = g_edx; s->esp = g_esp; s->ebx = g_ebx; s->esi = g_esi;
    s->edi = g_edi; s->ebp = g_ebp; s->seh = g_seh_ebp; s->top = g_fp_top;
    memcpy(s->st, g_fp_stack, sizeof s->st);
}}
static void load(const State *s) {{
    g_eax = s->eax; g_ecx = s->ecx; g_edx = s->edx; g_esp = s->esp; g_ebx = s->ebx; g_esi = s->esi;
    g_edi = s->edi; g_ebp = s->ebp; g_seh_ebp = s->seh; g_fp_top = s->top;
    memcpy(g_fp_stack, s->st, sizeof s->st);
}}
int main(void)
{{
    g_xbox_mem_offset = (ptrdiff_t)((uintptr_t)mem - BASE);
    {{  /* The fast rounding against the original, bit for bit. */
        static const double edge[] = {{0.0, -0.0, 1.0, 1.1754943508222875e-38, 1.1754943508222874e-38,
            3.4028234663852886e38, 3.4028235677973366e38, 1.7014118346046923e38, 1.7014118346046922e38,
            1e-300, 1e300, 5e-324, INFINITY, -INFINITY, NAN}};
        for (unsigned i = 0; i < 4000000; i++) {{
            double x;
            if (i < sizeof edge / sizeof edge[0]) x = edge[i];
            else {{ uint64_t b = (uint64_t)r() << 32 | r(); if (i & 1) b = (b & 0x800FFFFFFFFFFFFFull) | (uint64_t)(870 + r() % 310) << 52; memcpy(&x, &b, 8); }}
            double p = recomp_fp_round24(x), q = sands_fp_round24(x);
            if (memcmp(&p, &q, 8) && !(p != p && q != q)) {{ printf("round24 %a: %a/%a\\n", x, p, q); return 1; }}
        }}
    }}
    for (unsigned trial = 0; trial < 50000; trial++) {{
        State start, a, b;
        uint32_t esp0;
        for (unsigned i = 0; i < SIZE / 4; i += 61) ((uint32_t *)mem)[i] = r();
        {inputs}
        g_fp_control_word = (trial & 1) ? 0x027Fu : 0x007Fu;
        g_ecx = r(); g_edx = r(); g_ebx = r(); g_esi = r(); g_edi = r(); g_ebp = r(); g_seh_ebp = r();
        g_fp_top = (int)(r() & 7u);
        for (unsigned i = 0; i < 8; i++) g_fp_stack[i] = (double)(int32_t)r() / 7.0;
        esp0 = g_esp;
        save(&start);
        memcpy(before, mem, SIZE);
        sands_original(); save(&a); memcpy(after, mem, SIZE);
        memcpy(mem, before, SIZE); load(&start);
        sands_local(); save(&b);
        /* The frame and arguments below the returned esp are dead. */
        if (a.esp != b.esp || a.esp <= esp0) {{ printf("trial %u: esp\\n", trial); return 1; }}
        memset(after + (esp0 - 0x400u - BASE), 0, a.esp - (esp0 - 0x400u));
        memset(mem + (esp0 - 0x400u - BASE), 0, a.esp - (esp0 - 0x400u));
        /* NaN payloads may differ: the compiler may commute an operation's
         * operands, which picks another NaN; the x87 itself had 64-bit ones. */
        for (unsigned i = 0; i < SIZE / 4; i++) {{
            uint32_t x = ((uint32_t *)after)[i], y = ((uint32_t *)mem)[i];
            if (x != y && !(float_nan(x) && float_nan(y))) {{
                printf("trial %u: memory %08X: %08X/%08X\\n", trial, BASE + 4 * i, x, y); return 1;
            }}
        }}
        if (double_nan_high(a.eax) && double_nan_high(b.eax)) b.eax = a.eax;
        if (double_nan_high(a.ecx) && double_nan_high(b.ecx)) b.ecx = a.ecx;
        if (double_nan_high(a.edx) && double_nan_high(b.edx)) b.edx = a.edx;
        /* Every register, scratch ones too, and the x87 top. */
        if (memcmp(&a, &b, offsetof(State, st))) {{
            printf("trial %u: registers eax %08X/%08X ecx %08X/%08X top %d/%d\\n", trial,
                   a.eax, b.eax, a.ecx, b.ecx, a.top, b.top);
            return 1;
        }}
        for (int i = 0; i < 8; i++) {{
            int slot = (a.top + i) & 7;
            if (((start.top - a.top) & 7) > i &&
                memcmp(&a.st[slot], &b.st[slot], sizeof(double))) {{
                printf("trial %u: x87 st(%d)\\n", trial, i); return 1;
            }}
        }}
    }}
    puts("equivalent");
    return 0;
}}
'''
