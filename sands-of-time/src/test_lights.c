/* Built by test_lights.py: ref_* is the lift, sub_003080C0 the one of
 * lights.inc. The lights found, their weights, their number and the place of
 * the last one have to be the same to the last bit. */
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
extern void ref_003080C0(void);
void sub_003080C0_gen(void) { ref_003080C0(); }
#define LIGHTS_TEST
#include "lights.inc"
#define M(va) (*(uint32_t *)(g_xbox_mem_offset + (uint32_t)(va)))
#define F(va) (*(float *)(g_xbox_mem_offset + (uint32_t)(va)))
enum { BYTES = 0x800000, STACK = 0x8000, LIST = 0x10000, ARRAY = 0x11000, OBJECT = 0x12000, MATRIX = 0x12100, BOUND = 0x12200, EYE = 0x12300,
       OUT = 0x13000, WEIGHTS = 0x13100, NUMBER = 0x13200, LIGHTS = 0x20000 };
static unsigned seed = 4711;
static unsigned rnd(void) { seed ^= seed << 13; seed ^= seed >> 17; return seed ^= seed << 5; }
static float some(float wide) { return ((float)(rnd() % 200001) / 100000.0f - 1) * wide; }

int main(void)
{
    uint8_t *mem = calloc(1, BYTES), *start = malloc(BYTES), *want = malloc(BYTES);
    unsigned found = 0, asked = 0;
    g_xbox_mem_offset = (ptrdiff_t)mem;
    F(0x429344) = 1; F(0x429350) = 0; F(0x429360) = -1; F(0x42935C) = 4294967296.0f; F(0x4293F8) = 0.5f; F(0x42944C) = 1000000.0f;
    for (int trial = 0; trial < 60000; trial++) {
        const uint32_t n = trial % 13 ? 1 + rnd() % 60 : trial % 2 * 300;
        M(LIGHTS_CLOCK) = trial;
        M(LIST + 4) = n; M(LIST + 8) = ARRAY;
        for (uint32_t i = 0; i < n; i++) {
            const uint32_t o = LIGHTS + i * 0x100, more = o + 0x40, data = o + 0x60, at = o + 0xA0;
            static const uint32_t kinds[8] = {0, 0, 0, 0, 1, 2, 3, 5};
            M(ARRAY + i * 4) = o; M(o + 0x18) = more; M(o + 0x0C) = at; M(more + 0x10) = data;
            M(data + 8) = kinds[rnd() % 8] | (rnd() % 4 ? 0 : 0x2000) | (rnd() % 3 ? 0 : 0x8000) | (rnd() % 10) << 24;
            M(data + 0xC) = rnd();
            F(data + 0x10) = 1 + some(1) * 0.9f; F(data + 0x14) = rnd() % 9 ? 3 + some(3) : 0; F(data + 0x18) = 5 + some(4); F(data + 0x1C) = some(1.5f);
            for (int k = 0; k < 12; k++) F(at + k * 4) = some(1);
            for (int k = 0; k < 3; k++) F(at + 0x30 + k * 4) = rnd() % 200 ? some(12) : __builtin_nanf("");
        }
        M(OBJECT + 0xC) = MATRIX; M(OBJECT + 0x10) = trial % 29 ? BOUND : 0;
        for (int k = 0; k < 3; k++) {
            float a = some(4), b = some(4);
            F(MATRIX + 0x30 + k * 4) = some(8); F(EYE + k * 4) = some(8);
            F(BOUND + k * 4) = a < b ? a : b; F(BOUND + 12 + k * 4) = a < b ? b : a;
        }
        for (int k = 6; k < 16; k++) F(BOUND + k * 4) = some(3);
        mem[LIGHTS_ALL] = rnd() & 1;
        memset(mem + OUT, 0xCD, 0x300);
        M(STACK) = 0x1234; M(STACK + 4) = OBJECT; M(STACK + 8) = OUT; M(STACK + 12) = WEIGHTS; M(STACK + 16) = NUMBER;
        M(STACK + 20) = rnd() % 3 ? 0 : rnd() & 0xFF; M(STACK + 24) = rnd() & 1 ? EYE : 0; F(STACK + 28) = some(3);
        memset(&g_regs, 0, sizeof g_regs); g_eax = LIST; g_esp = STACK;
        const SandsRegs regs = g_regs;
        memcpy(start, mem, BYTES > 0x40000 ? 0x40000 : BYTES);
        const uint32_t had = M(LIGHTS_LAST);
        ref_003080C0();
        assert(g_esp == STACK + 4);
        memcpy(want, mem + OUT, 0x300);
        const uint32_t last = M(LIGHTS_LAST);
        memcpy(mem, start, 0x40000); M(LIGHTS_LAST) = had; g_regs = regs;
        sub_003080C0();
        assert(g_esp == STACK + 4);
        if (memcmp(want, mem + OUT, 0x300) || last != M(LIGHTS_LAST)) { printf("trial %d: %u lights, number %u, was %u\n", trial, n, M(NUMBER), *(uint32_t *)(want + 0x200)); return 1; }
        found += M(NUMBER); asked += n;
    }
    printf("lights: 60000 objects the same, %u lights of %u found\n", found, asked);
    return found ? 0 : 1;
}
