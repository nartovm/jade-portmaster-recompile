/* Built by test_guest_addr.py: random routines in the lift's style (cases.inc),
 * each compiled with the passes (new_) and without (old_). Every call notes
 * the whole register file and changes some of it. */
#include <assert.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "regs.h"
extern __thread SandsRegs g_regs;
extern ptrdiff_t g_xbox_mem_offset;
void probe(void);
void sub_00AAAAAA(void); /* the same, called as one of the lift's */
void (*sands_icall(uint32_t n))(void);
extern uint32_t s_table[64];
#ifndef ROUTINE
#include "names.inc"
__thread SandsRegs g_regs;
ptrdiff_t g_xbox_mem_offset;
uint32_t s_table[64];
enum { RAM = 4096 };
static uint8_t ram[RAM + 64], first[RAM + 64], want[RAM + 64];
static uint64_t hash;
static uint32_t calls, seed = 99;
static int second; /* the routines compiled with the passes run now */
void (*sands_icall(uint32_t n))(void) { return second ? cases[n].new_ : cases[n].old; }
#ifdef __aarch64__
/* As icalls.py's: a routine's own entry, or one that can be called from anywhere. */
void (*sands_icall_fast(uint32_t n))(void) __asm__("sands_icall.r");
void (*sands_icall_fast(uint32_t n))(void)
{
    static uint32_t turn;
    return turn++ & 1 ? cases[n].fast : turn & 2 ? cases[n].new_ : cases[n].old;
}
/* Leaves nothing in the two registers the fast entries use, and checks that
 * a routine called from here gives them back (FastEntries in guest_addr.cpp). */
static void spoil(void) { __asm__ volatile("mov x27, #3\n\tmov x28, #5" ::: "x27", "x28"); }
static void call(void (*f)(void))
{
    register uint64_t a __asm__("x27") = 0x1234, b __asm__("x28") = 0x5678;
    register void (*to)(void) __asm__("x9") = f;
    __asm__ volatile("blr %2" : "+r"(a), "+r"(b), "+r"(to) :: "x0", "x1", "x2", "x3", "x4", "x5", "x6", "x7", "x8", "x10",
                     "x11", "x12", "x13", "x14", "x15", "x16", "x17", "x18", "x30", "v0", "v1", "v2", "v3", "v4", "v5", "v6",
                     "v7", "v16", "v17", "v18", "v19", "v20", "v21", "v22", "v23", "v24", "v25", "v26", "v27", "v28", "v29",
                     "v30", "v31", "cc", "memory");
    assert(a == 0x1234 && b == 0x5678);
}
#else
static void spoil(void) {}
static void call(void (*f)(void)) { f(); }
#endif
static uint32_t rnd(void) { seed ^= seed << 13; seed ^= seed >> 17; return seed ^= seed << 5; }
void probe(void)
{
    const uint32_t *w = (const uint32_t *)&g_regs;
    for (unsigned i = 0; i < sizeof g_regs / 4; ++i) hash = (hash ^ w[i]) * 0x100000001B3ull;
    ++calls;
    spoil();
    g_eax = (uint32_t)hash; g_ecx ^= calls; g_xmm0.u[1] = g_eax;
    if (hash & 1) g_edi += 4;
    if (hash & 2) g_fp_top = (g_fp_top + 7) & 7;
}
void sub_00AAAAAA(void) { hash += 77; probe(); g_edx += g_ecx; g_esp += 4; g_esp -= 4; }

int main(void)
{
    unsigned long total = 0;
    g_xbox_mem_offset = (ptrdiff_t)ram;
    for (unsigned c = 0; c < sizeof cases / sizeof *cases; ++c)
        for (unsigned trial = 0; trial < 300; ++trial) {
            uint32_t *w = (uint32_t *)&g_regs;
            for (unsigned i = 0; i < sizeof g_regs / 4; ++i) w[i] = rnd() & (rnd() & 1 ? 0xFFFFFFFFu : 0xFu);
            g_fp_top &= 7;
            g_esp = 2048;
            for (unsigned i = 0; i < 8; ++i) g_fp_stack[i] = (int)rnd() / 1024.0;
            for (unsigned i = 0; i < RAM; i += 4) { uint32_t v = rnd(); memcpy(ram + i, &v, 4); }
            for (unsigned i = 0; i < 64; ++i) s_table[i] = i * 5;
            SandsRegs before = g_regs, after;
            memcpy(first, ram, sizeof ram);
            hash = 14695981039346656037ull; calls = 0;
            second = 0;
            call(cases[c].old);
            uint64_t h = hash; uint32_t n = calls;
            after = g_regs;
            memcpy(want, ram, sizeof ram); memcpy(ram, first, sizeof ram);
            for (unsigned i = 0; i < 64; ++i) s_table[i] = i * 5;
            g_regs = before; hash = 14695981039346656037ull; calls = 0;
            second = 1;
            call(cases[c].new_);
            if (h != hash || n != calls || memcmp(&after, &g_regs, sizeof after) || memcmp(want, ram, sizeof ram)) {
                printf("random routine %u trial %u differs (%u and %u calls)\n", c, trial, n, calls);
                return 1;
            }
            total += n;
        }
    printf("guest registers: %u random routines the same, %lu calls\n", (unsigned)(sizeof cases / sizeof *cases), total);
    return 0;
}
#else
#define AT(addr) (void *)((uintptr_t)g_xbox_mem_offset + (uint32_t)(addr))
#define NEAR(v) ((v) & 0xFFCu)
static inline __attribute__((always_inline)) void *guest(uint32_t a)
{
    void *p = AT(a);
    __builtin_assume_separate_storage(p, &g_regs);
    return p;
}
#define MEM8(a) (*(volatile uint8_t *)guest(a))
#define MEM16(a) (*(volatile uint16_t *)guest(a))
#define MEM32(a) (*(volatile uint32_t *)guest(a))
#define SET_LO8(r, v) ((r) = ((r) & 0xFFFFFF00u) | (uint8_t)(v))
#define PUSH32(v) do { uint32_t _p = (v); g_esp -= 4; MEM32(g_esp) = _p; } while (0)
#define POP32(d) do { (d) = MEM32(g_esp); g_esp += 4; } while (0)
#include "cases.inc"
#endif
