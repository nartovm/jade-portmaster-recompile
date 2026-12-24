/* Built by test_wave.py: ref_* is the lift, sub_00042D00 the routine of wave.inc.
 * The title's memory has to be the same to the last bit. */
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
static unsigned fallbacks;
extern void ref_00042D00(void);
void sub_00042D00_gen(void) { fallbacks++; ref_00042D00(); }
#define WAVE_TEST
#include "wave.inc"
enum { BYTES = 0x800000, STACK = 0x8000, WAVE = 0x10000, MESH = 0x10100, ENGINE = 0x11000, BUFFER = 0x20000, SOURCE = 0x60000, COLOURS = 0x80000, PARTS = 0x90000 };
#define M(va) (*(uint32_t *)(g_xbox_mem_offset + (uint32_t)(va)))
#define F(va) (*(float *)(g_xbox_mem_offset + (uint32_t)(va)))
static unsigned seed = 4321;
static unsigned rnd(void) { seed ^= seed << 13; seed ^= seed >> 17; return seed ^= seed << 5; }
static float some(float wide) { return ((float)(rnd() % 200001) / 100000.0f - 1) * wide; }

int main(void)
{
    static const uint32_t axis[] = {1, 2, 4, 3, 0};
    uint8_t *mem = calloc(1, BYTES), *before = malloc(BYTES), *want = malloc(BYTES);
    const double magic = 6755399441055744.0;
    int bad = 0;
    g_xbox_mem_offset = (ptrdiff_t)mem;
    F(0x429344) = 1; F(0x429504) = 1 / 255.0f; F(0x429424) = 6.2831855f; F(0x429594) = 0.001f; F(0x4293F8) = -2; F(0x470D74) = 16.7f;
    F(0x645160) = 162.97466f;
    memcpy(mem + 0x645158, &magic, 8);
    for (int i = 0; i < 1024; i++) F(0x645168 + i * 4) = some(1);
    for (int trial = 0; trial < 6000; trial++) {
        const uint32_t n = trial % 7 ? rnd() % 70 : rnd() % 5, parts = 1 + rnd() % 3;
        for (uint32_t i = 0; i < n * 3; i++) F(SOURCE + i * 4) = some(trial % 5 ? 80 : 90000);
        for (uint32_t i = 0; i < n * 3; i++) F(BUFFER + 0xF240 + i * 4) = some(80);
        for (uint32_t i = 0; i < n + 1; i++) M(COLOURS + i * 4) = rnd();
        M(0x758E34) = ENGINE;
        M(ENGINE + 0x6C) = rnd() & 0x7FF; M(ENGINE + 0x70) = 0; M(ENGINE + 0x930) = BUFFER; M(ENGINE + 0x8C) = 0x12000;
        M(0x12014) = 0x12100; M(0x12100) = 0x12200; M(0x12200) = 0x12300; M(0x12300) = 0x12400; M(0x12400) = trial % 3 != 0; M(0x12314) = COLOURS;
        M(WAVE) = axis[rnd() % 5] | (rnd() & 0x38); F(WAVE + 4) = some(7); F(WAVE + 8) = some(3); F(WAVE + 0xC) = some(2); F(WAVE + 0x10) = some(20);
        M(WAVE + 0x14) = rnd() % 3 ? 0xFFFFFFFF : rnd() % 4;
        M(MESH + 8) = n; M(MESH + 0xC) = SOURCE; M(MESH + 0x20) = parts; M(MESH + 0x24) = PARTS;
        for (uint32_t i = 0; i <= parts; i++) {
            const uint32_t p = PARTS + i * 0x14, first = n * i / parts;
            M(p + 4) = i; M(p + 8) = PARTS + 0x200 + i * 4; M(PARTS + 0x200 + i * 4) = first;
            M(p + 0xC) = rnd() % 3 ? 0 : 0x13000; M(0x13000) = rnd() & 1; M(0x13008) = 0x13100; M(0x13104) = 0x13200;
            M(0x13200 + i * 4) = first; M(0x13200 + (i ? i - 1 : 3) * 4) = first;
        }
        M(0x12100 - 4) = 0;
        M(STACK) = 0x1234; M(STACK + 4) = 0x10200; M(STACK + 8) = MESH; M(0x10208) = WAVE;
        memset(&g_regs, 0, sizeof g_regs);
        g_esp = STACK; g_ebp = 0x7777; g_ebx = 1; g_esi = 2; g_edi = 3; g_fp_control_word = 0x27F;
        const SandsRegs start = g_regs;
        memcpy(before, mem, BYTES);
        ref_00042D00();
        const SandsRegs after = g_regs;
        memset(mem + STACK - 0x400, 0, 0x400);
        memcpy(want, mem, BYTES);
        memcpy(mem, before, BYTES);
        g_regs = start;
        sub_00042D00();
        memset(mem + STACK - 0x400, 0, 0x400);
        if (memcmp(want, mem, BYTES) || memcmp((uint32_t *)&after + 3, (uint32_t *)&g_regs + 3, 20)) {   /* esp, ebx, esi, edi, ebp */
            uint32_t at = 0;
            while (at < BYTES && want[at] == mem[at]) at++;
            if (bad++ < 5) {
                printf("trial %d flags %X n %u: byte %X differs; esp, ebx, esi, edi, ebp", trial, M(WAVE), n, at);
                for (int i = 3; i < 8; i++) printf(" %X/%X", ((uint32_t *)&after)[i], ((uint32_t *)&g_regs)[i]);
                puts("");
            }
        }
    }
    printf("wave: 6000 trials, %d differ, %u by the lift itself\n", bad, fallbacks);
    return bad != 0;
}
