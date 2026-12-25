/* Built by test_water.py: ref_00051C00 is the lift, new_00051C00 the same with
 * the loops of water.inc. All of the title's memory but the dead part of the
 * stack has to be the same to the last bit. */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define RECOMP_GENERATED_CODE
#include "recomp_types.h"
#undef eax
#undef ebx
#undef ecx
#undef edx
#undef esi
#undef edi
#undef esp
#undef ebp
__thread SandsRegs g_regs;
ptrdiff_t g_xbox_mem_offset;
extern void ref_00051C00(void), new_00051C00(void);
#define WATER_TEST
#include "water.inc"
#define M(va) (*(uint32_t *)(g_xbox_mem_offset + (uint32_t)(va)))
#define F(va) (*(float *)(g_xbox_mem_offset + (uint32_t)(va)))
enum { BYTES = 0x800000, STACK = 0x8000, WATER = 0x10000, KIND = 0x10400, OWNER = 0x10500, DISPLAY = 0x11000, EYE = 0x12000, SPEEDS = 0x20000, HEIGHTS = 0x40000 };
static unsigned seed = 4711;
static unsigned rnd(void) { seed ^= seed << 13; seed ^= seed >> 17; return seed ^= seed << 5; }
static float some(float wide) { return ((float)(rnd() % 200001) / 100000.0f - 1) * wide; }

int main(void)
{
    uint8_t *mem = calloc(1, BYTES), *start = malloc(BYTES), *want = malloc(BYTES);
    unsigned ran = 0;
    g_xbox_mem_offset = (ptrdiff_t)mem;
    F(0x429344) = 1; F(0x429354) = 0.5f; F(0x429350) = 0; F(0x429384) = 0.1f; F(0x429388) = 0.05f; F(0x429428) = 0.001f; F(0x429444) = 10; F(0x42943C) = 1.0f / 32768;
    F(0x429660) = 5; F(0x429664) = 0.2f; F(0x429668) = 0.1f;
    for (int trial = 0; trial < 4000; trial++) {
        const uint32_t wide = 3 + rnd() % 60, high = 3 + rnd() % 40;
        SandsRegs regs;
        M(0x758E34) = DISPLAY; M(DISPLAY + 0x250) = EYE; M(0x7584F4) = DISPLAY; M(DISPLAY + 0x50) = rnd() % 7;
        for (int i = 0; i < 16; i++) F(EYE + i * 4) = some(4);
        F(0x4640E0) = 0.016f + some(0.01f);
        for (int i = 0; i < 0x140; i += 4) F(WATER + i) = some(6);
        mem[WATER + 0x124] = 0;      /* no splashes: their code is not touched */
         mem[WATER + 0x130] = wide; mem[WATER + 0x131] = high; mem[WATER + 0x30] = 1;
        M(WATER + 0x134) = SPEEDS; M(WATER + 0x138) = HEIGHTS; M(WATER + 0x13C) = trial % 5 ? 0 : 1; F(WATER + 0x12C) = 0.05f;
        for (uint32_t i = 0; i < wide * high; i++) { F(SPEEDS + i * 4) = rnd() % 5 ? some(0.3f) : -0.0f; F(HEIGHTS + i * 4) = rnd() % 5 ? some(trial % 2 ? 0.02f : 2) : 0; F(0x4540E0 + i * 4) = some(9); }
        M(KIND + 4) = OWNER; M(OWNER + 4) = 2; F(KIND + 0xC) = 0.9f + some(0.1f); F(KIND + 0x10) = 3 + some(2); F(KIND + 0x1C) = some(0.2f); M(KIND + 0x20) = 1 + rnd() % 3;
        F(KIND + 0x24) = trial % 4 ? 0 : 2; F(KIND + 0x28) = 0.8f; M(KIND + 0x2C) = rnd() & 1; F(KIND + 0x30) = trial % 6 ? 0 : 60;
        M(STACK) = 0x1234; M(STACK + 4) = KIND; M(STACK + 8) = KIND; M(STACK + 12) = KIND;
        memset(&g_regs, 0, sizeof g_regs);
        g_esi = WATER; g_esp = STACK; g_ebp = g_seh_ebp = STACK + 0x100; g_ebx = 5; g_edi = 7; g_fp_control_word = 0x27F;
        regs = g_regs;
        memcpy(start, mem, BYTES);
        ref_00051C00();
        memcpy(want, mem, BYTES);
        const SandsRegs after = g_regs;
        ran += memcmp(start + HEIGHTS, mem + HEIGHTS, wide * high * 4) != 0;
        memcpy(mem, start, BYTES); g_regs = regs;
        new_00051C00();
        memset(mem + STACK - 0x400, 0, 0x400); memset(want + STACK - 0x400, 0, 0x400);
        assert(!memcmp((const uint32_t *)&after + 3, (const uint32_t *)&g_regs + 3, 16));      /* esp, ebx, esi, edi */
        if (memcmp(want, mem, BYTES)) {
            for (uint32_t i = 0; i < BYTES; i += 4) if (memcmp(want + i, mem + i, 4)) { printf("trial %d, %u x %u: at %X %g, was %g\n", trial, wide, high, i, F(i), *(float *)(want + i)); return 1; }
        }
        memcpy(mem, want, BYTES);
    }
    printf("water: 4000 patches the same, %u of them moved\n", ran);
    return ran > 1000 ? 0 : 1;
}
