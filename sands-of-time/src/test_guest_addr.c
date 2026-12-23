/* Built by test_guest_addr.py: each routine twice, with the pass (new_) and
 * without (old_). Same loads, same stores, also where an address wraps. */
#define _GNU_SOURCE
#include <assert.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>
#include "regs.h"
enum { EDGE = 0x10000, RAM = 1 << 18 };
extern __thread SandsRegs g_regs;
extern ptrdiff_t g_xbox_mem_offset;
#ifndef ROUTINE
#define CASES(X) X(0) X(1) X(2) X(3) X(4) X(5)
#define DECLARE(n) void old_##n(void); void new_##n(void);
CASES(DECLARE)
__thread SandsRegs g_regs;
ptrdiff_t g_xbox_mem_offset;
static unsigned seed = 77;
static unsigned rnd(void) { seed ^= seed << 13; seed ^= seed >> 17; return seed ^= seed << 5; }
static void *map(void *at, size_t bytes, int fd)
{
    void *p = mmap(at, bytes, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_FIXED, fd, 0);
    assert(p == at);
    return p;
}

int main(void)
{
    static const struct { void (*old)(void), (*new_)(void); } cases[] = {
#define ENTRY(n) { old_##n, new_##n },
        CASES(ENTRY) };
    static uint8_t start[RAM + EDGE], want[RAM + EDGE];
    uint8_t *raw = mmap(NULL, 0x100000000ull + 2 * EDGE, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
    assert(raw != MAP_FAILED);
    uint8_t *base = raw + EDGE, *end = base + 0x100000000ull;
    int ram = memfd_create("ram", 0), rom = memfd_create("rom", 0);
    assert(!ftruncate(ram, RAM) && !ftruncate(rom, EDGE));
    map(base, RAM, ram); map(end, EDGE, ram);
    uint8_t *top = map(end - EDGE, EDGE, rom); map(base - EDGE, EDGE, rom);
    g_xbox_mem_offset = (ptrdiff_t)base;
    unsigned wrapped = 0;
    for (unsigned c = 0; c < sizeof cases / sizeof *cases; ++c)
        for (unsigned trial = 0; trial < 20000; ++trial) {
            uint32_t *r = (uint32_t *)&g_regs;
            memset(&g_regs, 0, sizeof g_regs);
            /* inside RAM, next to zero, or next to 4 GB */
            for (unsigned i = 0; i < 9; ++i) {
                unsigned k = rnd() % 4;
                r[i] = k < 2 ? 0x8000 + rnd() % 0x30000 : k == 2 ? rnd() % 0x200 : 0u - rnd() % 0x200 - 1;
                wrapped += k >= 2;
            }
            for (unsigned i = 0; i < 64; ++i) base[rnd() % 0x4000] = top[EDGE - 1 - rnd() % 0x4000] = (uint8_t)rnd();
            for (unsigned i = 0; i < 4; ++i) memset(base + 0x8000 + rnd() % 0x30000, (int)rnd(), 256);
            SandsRegs before = g_regs;
            memcpy(start, base, RAM); memcpy(start + RAM, top, EDGE);
            cases[c].old();
            SandsRegs after = g_regs;
            memcpy(want, base, RAM); memcpy(want + RAM, top, EDGE);
            memcpy(base, start, RAM); memcpy(top, start + RAM, EDGE);
            g_regs = before;
            cases[c].new_();
            if (memcmp(&after, &g_regs, sizeof after) || memcmp(want, base, RAM) || memcmp(want + RAM, top, EDGE)) {
                printf("routine %u trial %u differs\n", c, trial);
                return 1;
            }
            if (trial > 2000 && trial % 8) trial += 7; /* the copies of memory are most of the time */
        }
    printf("guest addresses: 6 routines the same, %u registers near an edge\n", wrapped);
    return 0;
}
#else
#define JOIN2(a, b) a##b
#define JOIN(a, b) JOIN2(a, b)
#define NAME(n) JOIN(ROUTINE, n)(void)
#define AT(addr) (void *)((uintptr_t)g_xbox_mem_offset + (uint32_t)(addr))
#define MEM8(a) (*(volatile uint8_t *)AT(a))
#define MEM16(a) (*(volatile uint16_t *)AT(a))
#define MEM32(a) (*(volatile uint32_t *)AT(a))
#define MEMF(a) (*(volatile float *)AT(a))
#define eax g_eax
#define ecx g_ecx
#define edx g_edx
#define esp g_esp
#define ebx g_ebx
#define esi g_esi
#define edi g_edi
/* a random word as an address in RAM, near zero included */
#define NEAR(v) ((v) & 0x301FFu)
/* fields, both signs, repeated offsets */
void NAME(0) { MEM32(eax + 4) = MEM32(ecx + 0x24); MEM32(eax + 0x10) = MEM32(ecx - 0x40); MEM8(eax - 3) = MEM8(ecx + 0x25); edx = MEM32(eax + 4) + MEM16(ecx + 0x100); }
/* a stack frame */
void NAME(1) { esp -= 4; MEM32(esp) = ebx; esp -= 4; MEM32(esp) = esi; esp -= 4; MEM32(esp) = edi; ebx = NEAR(MEM32(esp + 0x10)); esi = MEM32(esp + 0x14); edi = ebx ^ esi;
               eax = MEM32(ebx + 8) + MEM32(ebx + 0xC); edi = MEM32(esp); esp += 4; esi = MEM32(esp); esp += 4; ebx = MEM32(esp); esp += 8; }
/* branches and a loop: the common address belongs above them */
void NAME(2) { for (unsigned i = 0; i < 9; ++i) { if (MEM8(esi + i) & 1) MEM32(edi + 4) += MEM32(esi + 8); else MEM32(edi + 12) ^= ecx; ecx = MEM32(edi + 0x20) + i; edi += 4; } }
/* large and unaligned offsets that no instruction holds */
void NAME(3) { MEM32(eax + 0x3FFC) = 1; MEM32(eax + 0x3FFD) = 2; MEM32(eax + 0x4000) = 3; MEM8(eax + 0xFFF) = 4; MEM8(eax + 0x1000) = 5; MEM16(eax - 0x101) = 6; MEM16(eax - 0x100) = 7; edx = MEM32(eax + 0x3FFE); }
/* an index in the address, an object behind an object */
void NAME(4) { uint32_t p = ecx + (edx & 63) * 4; MEMF(p + 4) = MEMF(p + 8) + 1.0f; MEMF(p + 0x30) = 2.0f; p = NEAR(MEM32(eax + 8)); eax = MEM32(p + 8) + MEM32(p + 0x14) + MEM32(p - 8); }
/* the same register changed between two accesses */
void NAME(5) { MEM32(ebx + 4) = 1; MEM32(ebx + 8) = 2; ebx = NEAR(MEM32(ebx + 12)); ebx -= 0x4C; ecx = MEM16(ebx + 0xA) | MEM16(ebx + 0xC) << 16; ebx += 0x4C; edx = MEM32(ebx + 4) + MEM32(ebx + 8); }
#endif
