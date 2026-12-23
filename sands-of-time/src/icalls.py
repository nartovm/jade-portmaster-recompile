"""The title's indirect calls, about 4,460 places.

The lift's macros write a journal of the last 16 targets and two counters,
shared by all threads, check the code range and call three lookups, the first
of them only for RESOT_TRACE_ICALLS. That is about 45 instructions at every
place, and the flat table has 8 bytes for every byte of the title's code, so
each target has a cache line and usually a page to itself.

sands_icall() answers from a table with 4 bytes for every 16 bytes of code.
Whatever it does not hold (kernel thunks, routines at other addresses, bad
pointers) takes the lift's own steps, now in one place, journal included.
SANDS_ICALL_TABLE=0 sends every call that way, for a complete journal.
"""
import re

FAST = {
    'RECOMP_ICALL': ('xbox_va', 'g_esp += 4;'),
    'RECOMP_ICALL_SAFE': ('xbox_va, saved_esp', 'g_esp = (saved_esp);'),
    'RECOMP_ICALL_SAFE_CC': ('xbox_va, saved_esp', '(void)(saved_esp); g_esp += 4;'),
    'RECOMP_ICALL_SAFE_AT': ('xbox_va, saved_esp, site', 'g_esp = (saved_esp);'),
    'RECOMP_ICALL_SAFE_AT_CC': ('xbox_va, saved_esp, site', '(void)(saved_esp); g_esp += 4;'),
    'RECOMP_ITAIL': ('xbox_va', 'g_esp += 4;'),
}
OBSERVED = '''#if !defined(RECOMP_ICALL_FEEDBACK) && !defined(RECOMP_ABI_CHECK) && !defined(RECOMP_CALL_PROFILE)
/* sands: one short call at each place (icalls.py). NULL: already reported. */
void (*sands_icall(uint32_t xbox_va))(void);
void (*sands_itail(uint32_t xbox_va))(void);
'''


def types(text):
    """After the lift's macros, so that its own remain for the other builds."""
    out = OBSERVED
    for name, (args, fail) in FAST.items():
        if len(re.findall(r'^#define %s\(%s\) do \{' % (name, re.escape(args)), text, re.M)) != 1:
            raise ValueError(f'{name}: unexpected definition')
        find = 'sands_itail' if name == 'RECOMP_ITAIL' else 'sands_icall'
        out += (f'#undef {name}\n#define {name}({args}) do {{ \\\n'
                f'    void (*_fn)(void) = {find}((uint32_t)(xbox_va)); \\\n'
                f'    if (__builtin_expect(_fn != 0, 1)) _fn(); \\\n'
                f'    else {{ {fail} g_eax = 0; }} \\\n}} while(0)\n')
    tail = re.search(r'#define RECOMP_ITAIL\(xbox_va\) do \{ \\\n(?:.*\\\n)*\} while\(0\)\n', text)
    if text.count('#define ICALL_TRACE_SIZE 16\n') != 1 or 'void recomp_icall_not_code_log(uint32_t va);' not in text:
        raise ValueError('unexpected indirect call journal')
    return text[:tail.end()] + out + '#endif\n' + text[tail.end():]


DISPATCH = '''
/* sands: targets by 16 bytes of code (icalls.py), as distances from recomp_lookup. */
#include <stdio.h>
enum { SANDS_ICALLS = %(slots)d };
static int32_t sands_icalls[SANDS_ICALLS];
#ifdef SANDS_FAST_ENTRIES
/* The same for the lifted code itself, which calls with x27 and x28 set
 * (FastEntries in guest_addr.cpp): sub_X.r in place of sub_X. */
static int32_t sands_icalls_fast[SANDS_ICALLS];
%(fast)s
static const recomp_func_t sands_fast[] = {
%(list)s
};
_Static_assert(sizeof sands_fast / sizeof *sands_fast == sizeof g_recomp_table / sizeof *g_recomp_table, "a fast entry each");
#endif
extern volatile uint32_t g_icall_trace[16], g_icall_trace_idx;
extern volatile uint64_t g_icall_count;
extern uint32_t g_xbox_code_lo, g_xbox_code_hi;
recomp_func_t recomp_lookup(uint32_t xbox_va);
recomp_func_t recomp_lookup_manual(uint32_t xbox_va);
recomp_func_t recomp_lookup_kernel(uint32_t xbox_va);
void recomp_icall_fail_log(uint32_t va);
void recomp_icall_not_code_log(uint32_t va);

static void sands_icalls_init(void)
{
    const char *off = getenv("SANDS_ICALL_TABLE"), *trace = getenv("RESOT_TRACE_ICALLS");
    if ((off && *off == '0') || (trace && *trace)) return;
    for (size_t i = 0; i < sizeof g_recomp_table / sizeof *g_recomp_table; i++) {
        uint32_t at = g_recomp_table[i].xbox_va - 0x%(base)08Xu;
        ptrdiff_t far = (char *)g_recomp_table[i].func - (char *)recomp_lookup;
        if (!(at & 15) && far == (int32_t)far) sands_icalls[at >> 4] = (int32_t)far;
#ifdef SANDS_FAST_ENTRIES
        far = (char *)sands_fast[i] - (char *)recomp_lookup;
        if (!(at & 15) && far == (int32_t)far) sands_icalls_fast[at >> 4] = (int32_t)far;
#endif
    }
}

/* What the lift does at the place of the call. */
static __attribute__((noinline, cold)) recomp_func_t sands_icall_other(uint32_t va, int tail)
{
    recomp_func_t fn;
    if (!tail) {
        g_icall_trace[g_icall_trace_idx & 15] = va;
        g_icall_trace_idx++;
        g_icall_count++;
        if (va < 0xFE000000u && g_xbox_code_hi && (va < g_xbox_code_lo || va >= g_xbox_code_hi)) {
            recomp_icall_not_code_log(va);
            return NULL;
        }
    }
    fn = recomp_lookup_manual(va);
    if (!fn) fn = recomp_lookup(va);
    if (!fn) fn = recomp_lookup_kernel(va);
    if (!fn) recomp_icall_fail_log(va);
    return fn;
}

/* The rotation sends an address between two slots past the end of the table. */
#define SANDS_FIND(table, va, tail) \\
    uint32_t at = (va) - 0x%(base)08Xu; \\
    at = at >> 4 | at << 28; \\
    if (__builtin_expect(at < SANDS_ICALLS, 1)) { \\
        int32_t far = table[at]; \\
        if (__builtin_expect(far != 0, 1)) return (recomp_func_t)((char *)recomp_lookup + far); \\
    } \\
    return sands_icall_other((va), (tail))
__attribute__((aligned(64))) recomp_func_t sands_icall(uint32_t xbox_va) { SANDS_FIND(sands_icalls, xbox_va, 0); }
__attribute__((aligned(64))) recomp_func_t sands_itail(uint32_t xbox_va) { SANDS_FIND(sands_icalls, xbox_va, 1); }
#ifdef SANDS_FAST_ENTRIES
recomp_func_t sands_icall_fast(uint32_t xbox_va) __asm__("sands_icall.r");
recomp_func_t sands_itail_fast(uint32_t xbox_va) __asm__("sands_itail.r");
__attribute__((aligned(64))) recomp_func_t sands_icall_fast(uint32_t xbox_va) { SANDS_FIND(sands_icalls_fast, xbox_va, 0); }
__attribute__((aligned(64))) recomp_func_t sands_itail_fast(uint32_t xbox_va) { SANDS_FIND(sands_icalls_fast, xbox_va, 1); }
#endif

'''


def dispatch(text):
    """recomp_dispatch.c: the table, filled with the flat one."""
    base = re.search(r'^static const uint32_t g_flat_base = 0x([0-9A-F]+)u;$', text, re.M)
    span = re.search(r'^static const uint32_t g_flat_span = 0x([0-9A-F]+)u;$', text, re.M)
    init = '    if (g_flat_table) return 1;          /* already built */\n'
    head = 'int recomp_dispatch_init(void)\n{'
    if not base or not span or text.count(init) != 1 or text.count(head) != 1:
        raise ValueError('unexpected dispatch table')
    entries = re.findall(r'^    \{ 0x([0-9A-F]{8})u, \(recomp_func_t\)(\w+) \}', text, re.M)
    vas = [int(x, 16) for x, _ in entries]
    base = int(base[1], 16)
    if min(vas) != base or base & 15 or max(vas) >= base + int(span[1], 16):
        raise ValueError('unexpected dispatch range')
    # Two routines far behind the code start between slots: no need to reach them.
    slots = (max(va for va in vas if not va & 15) - base >> 4) + 1
    lifted = sorted({name for _, name in entries if name.startswith('sub_')})
    code = DISPATCH % {
        'slots': slots, 'base': base,
        'fast': '\n'.join(f'void fast_{name}(void) __asm__("{name}.r");' for name in lifted),
        'list': '\n'.join(f'    {"fast_" * name.startswith("sub_")}{name},' for _, name in entries)}
    return text.replace(head, code + head, 1).replace(init, init + '    sands_icalls_init();\n', 1)
