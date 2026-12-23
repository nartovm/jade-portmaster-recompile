/* Built by test_icalls.py around the staged recomp_dispatch.c. */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "part.inc"
volatile uint32_t g_icall_trace[16], g_icall_trace_idx;
volatile uint64_t g_icall_count;
uint32_t g_xbox_code_lo = 0x11000, g_xbox_code_hi;
__thread SandsRegs g_regs;
static unsigned failed, outside, kernels, calls;
static uint32_t traced;
static void thunk(void) {}
static void called(void) { ++calls; }
recomp_func_t recomp_lookup_manual(uint32_t va) { return traced && va == traced ? called : NULL; }
recomp_func_t recomp_lookup_kernel(uint32_t va) { if (va < 0xFE000000u) return NULL; ++kernels; return thunk; }
void recomp_icall_fail_log(uint32_t va) { ++failed; }
void recomp_icall_not_code_log(uint32_t va) { ++outside; }

int main(void)
{
    const int on = *getenv("SANDS_ICALL_TABLE") != '0';
    unsigned n = 0, found = 0, wrong = 0, direct = 0;
    assert(recomp_dispatch_init() && recomp_dispatch_init());
    for (uint32_t va = 0x10000; va < 0x780000; ++va, ++n) {
        recomp_func_t want = recomp_lookup(va);
        unsigned slow = g_icall_count, f = failed;
        recomp_func_t got = sands_icall(va);
        direct += want && g_icall_count == slow;
        assert(want || failed == f + 1);
        wrong += got != want || sands_itail(va) != want;
        found += want != NULL;
    }
    printf("%u addresses, %u routines, %u without the lift's steps, %u wrong\n", n, found, direct, wrong);
    assert(!wrong && found == g_recomp_table_size && (on ? direct > found / 2 : !direct));
    /* the entries for lifted code: another address, or the same slow answer */
    for (unsigned i = 0; i < g_recomp_table_size; ++i) {
        uint32_t va = g_recomp_table[i].xbox_va, slow = g_icall_count;
        recomp_func_t got = sands_icall_fast(va);
        int fast = g_icall_count == slow;
        assert(got == (fast ? sands_fast[i] : g_recomp_table[i].func) && got == sands_itail_fast(va));
        assert(sands_icall(va) == g_recomp_table[i].func);
        if (!on) assert(!fast);
    }
    assert(!sands_icall_fast(0x10010) && !sands_itail_fast(0x10010));
    /* thunks, and pointers that are not code */
    assert(sands_icall(0xFE000010u) == thunk && sands_itail(0xFFFFFFFFu) == thunk && kernels == 2);
    failed = 0;
    g_xbox_code_hi = 0x418030;
    assert(!sands_icall(0) && !sands_icall(0x10FFF) && !sands_icall(0x418030) && outside == 3 && !failed);
    assert(!sands_itail(0) && failed == 1 && outside == 3);
    assert(g_icall_trace[(g_icall_trace_idx - 1) & 15] == 0x418030);
    /* the macros: the stack after a call that leads nowhere, an argument read once */
    g_esp = 100; g_eax = 7;
    { uint32_t _icall_esp = 120, p = 0; RECOMP_ICALL_SAFE_AT(p++, _icall_esp, 1); assert(p == 1 && g_esp == 120 && !g_eax); }
    { uint32_t _icall_esp = 90; g_eax = 7; RECOMP_ICALL_SAFE_AT_CC(0, _icall_esp, 1); assert(g_esp == 124 && !g_eax); }
    { g_eax = 7; RECOMP_ITAIL(0); assert(g_esp == 128 && !g_eax); }
    if (!on) { traced = 0x11000; g_eax = 7; RECOMP_ICALL_SAFE(0x11000, 5); assert(calls == 1 && g_esp == 128 && g_eax == 7); }
    puts("indirect calls OK");
    return 0;
}
