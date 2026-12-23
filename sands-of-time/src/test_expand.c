/* Built by test_expand.py: ref_* is the lift, sub_* the staged routine. Memory
 * and registers must match; the guest stack below the return ESP is dead. */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define RECOMP_GENERATED_CODE
#include "recomp_types.h"
__thread SandsRegs g_regs;
ptrdiff_t g_xbox_mem_offset;
/* dev + 0xB0464 lies in the vertex data: written after it */
enum { stack = 0x8000, d3d = 0x10000, dev = 0x20000, tex = 0x11000, desc = 0x12000,
       tris = 0x13000, out = 0x200000, size = 0x800000, guest = 0x800000 };
static uint8_t *mem, *before, *want;
/* The push buffer and the allocator, reduced to what the loops see. */
void sub_0036FF30(void) { eax = out + 4 * (MEM32(esp + 4) & 3); ecx = 11; edx = 12; esp += 8; }
void sub_00346DF4(void) { eax = out + 256; ecx = 21; edx = MEM32(esp + 4); esp += 4; }
void sub_0036FF50(void) { MEM32(0x400) = MEM32(esp + 4); eax = 31; ecx = 32; edx = 33; esp += 8; }
#include "loops.inc"

static unsigned seed = 4321;
static unsigned rnd(void) { seed ^= seed << 13; seed ^= seed >> 17; return seed ^= seed << 5; }

int main(void)
{
    static const struct { const char *name; void (*ref)(void), (*native)(void); } loops[] = {
#define CASE(x) { #x, ref_##x, sub_##x }
        CASE(000D1190), CASE(000D1360), CASE(000D1530), CASE(000D1700) };
    static const unsigned counts[] = { 0, 1, 2, 74, 75, 76, 149, 150, 151, 225, 226, 400 };
    mem = calloc(1, guest); before = malloc(guest); want = malloc(guest);
    assert(mem && before && want);
    g_xbox_mem_offset = (ptrdiff_t)mem;
    int bad = 0;
    for (unsigned k = 0; k < 4; ++k) {
        int memory = 0, regs = 0;
        for (int trial = 0; trial < 384; ++trial) {
            for (unsigned i = d3d; i < 0x120000; i += 4) MEM32(i) = rnd();
            memset(mem + out, 0xA5, 0x20000);
            unsigned n = counts[trial / 32 % 12];
            MEM32(0x441864) = trial & 1 ? 0xFF000000u : rnd();
            MEM32(0x758E34) = d3d;
            MEM32(d3d + 0x930) = dev;
            MEM32(d3d + 0x94) = tex;
            MEM32(tex + 0x10) = trial & 4 ? 0x50000 : 0; /* normals */
            MEM32(dev + 0xF23C) = trial & 2 ? 0xA0000 : 0;
            MEM32(dev + 0xB0464) = rnd();
            MEM32(desc) = n;
            MEM32(desc + 8) = tris;
            for (unsigned i = 0; i < n; ++i)
                for (unsigned j = 0; j < 6; ++j) MEM16(tris + i * 16 + j * 2) = rnd() % 4000;
            memset(&g_regs, 0x55, sizeof g_regs);
            g_esp = stack;
            g_ecx = desc;
            MEM32(stack) = 0x1234;
            MEM32(stack + 4) = 0x40000;                  /* positions */
            MEM32(stack + 8) = 0x60000;                  /* texture coordinates */
            MEM32(stack + 12) = 0x5555 & ~0xFFu;
            if (trial & 8) MEM8(stack + 12) = 1;         /* no headers */
            SandsRegs start = g_regs;
            memcpy(before, mem, guest);
            loops[k].ref();
            SandsRegs end = g_regs;
            memcpy(want, mem, guest);
            memcpy(mem, before, guest);
            g_regs = start;
            loops[k].native();
            memset(mem + 0x4000, 0, stack - 0x4000);
            memset(want + 0x4000, 0, stack - 0x4000);
            if (memcmp(want, mem, guest)) {
                if (!memory++) {
                    unsigned j = 0;
                    while (want[j] == mem[j]) ++j;
                    printf("%s trial %d changed byte %x\n", loops[k].name, trial, j);
                }
            }
            if (memcmp(&end, &g_regs, sizeof end)) {
                if (!regs++) {
                    printf("%s trial %d register offsets", loops[k].name, trial);
                    for (unsigned j = 0; j < sizeof end; j += 4)
                        if (memcmp((char *)&end + j, (char *)&g_regs + j, 4)) printf(" %u", j);
                    puts("");
                }
            }
        }
        printf("%s 384 meshes, %d memory and %d register differences\n", loops[k].name, memory, regs);
        bad |= memory || regs;
    }
    free(mem); free(before); free(want);
    return bad;
}
