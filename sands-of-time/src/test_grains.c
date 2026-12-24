/* Built by test_grains.py: ref_* is the lift, sub_00045980 the routine of
 * grains.inc. Every portion that would be drawn and the title's memory have to
 * be the same to the last bit. */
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
#if defined(__aarch64__)
#include <arm_neon.h>
#endif
__thread SandsRegs g_regs;
ptrdiff_t g_xbox_mem_offset;
static unsigned fallbacks, drawn, points;
extern void ref_00045980(void);
void sub_00045980_gen(void) { fallbacks++; ref_00045980(); }
void sub_00042D00_gen(void) {}
#define M(va) (*(uint32_t *)(g_xbox_mem_offset + (uint32_t)(va)))
#define F(va) (*(float *)(g_xbox_mem_offset + (uint32_t)(va)))
/* The portion that is drawn: its points and colours go into a sum. */
static uint64_t sum;
void sub_00045600(void)
{
    const uint32_t n = g_eax, *p = &M(0x451E78), *c = &M(M(0x451E74) - n * 4);
    for (uint32_t i = 0; i < n * 3; i++) sum = (sum ^ p[i]) * 1099511628211ull;
    for (uint32_t i = 0; i < n; i++) sum = (sum ^ c[i]) * 1099511628211ull;
    M(0x451E74) -= n * 4;
    M(0x451E70) = 0;
    g_esp += 4;
    drawn++;
}
void ref_00045600(void) { sub_00045600(); }
#define WAVE_TEST
#include "wave.inc"
#include "grains.inc"
enum { BYTES = 0x800000, STACK = 0x8000, OBJECT = 0x10000, PATH = 0x11000, WAYS = 0x12000, CORNERS = 0x13000, SHADES = 0x13100, HOW = 0x13200, COLOURS = 0x14000 };
static unsigned seed = 77;
static unsigned rnd(void) { seed ^= seed << 13; seed ^= seed >> 17; return seed ^= seed << 5; }
static float some(float wide) { return ((float)(rnd() % 200001) / 100000.0f - 1) * wide; }

int main(void)
{
    uint8_t *mem = calloc(1, BYTES), *before = malloc(BYTES), *want = malloc(BYTES);
    const double magic = 6755399441055744.0;
    int bad = 0;
    g_xbox_mem_offset = (ptrdiff_t)mem;
    F(0x429344) = 1; F(0x429500) = 1 / 3.0f; F(0x4293DC) = 0.25f; F(0x429350) = 0;
    F(0x645160) = 162.97466f;
    memcpy(mem + 0x645158, &magic, 8);
    for (int i = 0; i < 1024; i++) F(0x645168 + i * 4) = some(1);
    for (int i = 0; i < 260; i++) F(0x452ED8 + i * 4) = some(1);
    for (int trial = 0; trial < 6000; trial++) {
        const uint32_t n = trial % 9 ? 1 + rnd() % 24 : rnd() % 3;
        const float size = trial % 5 ? 3 : 40;
        for (uint32_t i = 0; i < n * 3; i++) { F(PATH + i * 4) = some(30); F(WAYS + i * 4) = some(1); }
        for (uint32_t i = 0; i < n; i++) {               /* the ways between the places, of length one */
            float *a = &F(PATH + i * 12), *d = &F(WAYS + i * 12), len = 0;
            if (trial % 4) { for (int k = 0; k < 3; k++) { d[k] = a[3 + k] - a[k]; len += d[k] * d[k]; } len = __builtin_sqrtf(len); if (len > 0) for (int k = 0; k < 3; k++) d[k] /= len; }
        }
        M(0x451DAC) = n; M(0x451DA8) = PATH; M(0x451DA4) = WAYS;
        for (int m = 0; m < 2; m++) {
            const uint32_t at = m ? 0x451DB0 : 0x451E00;
            for (int i = 0; i < 16; i++) F(at + i * 4) = some(i < 12 ? 1.5f : 20);
            M(at + 0x40) = rnd() % 4 ? 0x3C ^ (rnd() & 8) : rnd() & 0x43;
        }
        M(OBJECT + 0x5FC) = rnd() % 4 != 0;
        F(OBJECT + 0x570) = some(1); F(OBJECT + 0x600) = some(2); F(OBJECT + 0x604) = some(9); F(OBJECT + 0x60C) = some(3);
        for (int i = 0; i < 9; i++) F(CORNERS + i * 4) = some(size);
        M(CORNERS + 36) = rnd();
        for (int i = 0; i < 3; i++) M(SHADES + i * 4) = rnd();
        F(HOW) = rnd() % 5 ? (float)(rnd() % 1000) / 200.0f : 0; F(HOW + 4) = some(1); M(HOW + 8) = rnd() % 6; M(HOW + 12) = rnd() & 7;
        M(0x451E70) = rnd() % 3 ? rnd() % 257 : 250 + rnd() % 7;
        M(0x451E74) = COLOURS + M(0x451E70) * 4;
        M(STACK) = 0x1234; M(STACK + 4) = OBJECT; M(STACK + 8) = SHADES; M(STACK + 12) = HOW;
        memset(&g_regs, 0, sizeof g_regs);
        g_esp = STACK; g_ebp = 0x7777; g_seh_ebp = 0x7777; g_ebx = 1; g_esi = 2; g_edi = 3; g_fp_control_word = 0x27F;
        g_edx = CORNERS; g_ecx = CORNERS + 12; g_eax = CORNERS + 24;
        const SandsRegs start = g_regs;
        memcpy(before, mem, BYTES);
        sum = 1;
        ref_00045980();
        const SandsRegs after = g_regs;
        const uint64_t first = sum;
        points += M(0x451E70);
        memset(mem + STACK - 0x400, 0, 0x400);
        memcpy(want, mem, BYTES);
        memcpy(mem, before, BYTES);
        g_regs = start;
        sum = 1;
        sub_00045980();
        memset(mem + STACK - 0x400, 0, 0x400);
        if (sum != first || memcmp(want, mem, BYTES) || memcmp((uint32_t *)&after + 3, (uint32_t *)&g_regs + 3, 20)) {   /* esp, ebx, esi, edi, ebp */
            uint32_t at = 0;
            while (at < BYTES && want[at] == mem[at]) at++;
            if (bad++ < 5) {
                printf("trial %d path %u sways %u halvings %u edges %u: portions %s, byte %X differs; esp, ebx, esi, edi, ebp", trial, n, M(OBJECT + 0x5FC), M(HOW + 8), M(HOW + 12), sum == first ? "same" : "differ", at);
                for (int i = 3; i < 8; i++) printf(" %X/%X", ((uint32_t *)&after)[i], ((uint32_t *)&g_regs)[i]);
                puts("");
            }
        }
    }
    printf("grains: 6000 triangles, %d differ, %u portions drawn, %u by the lift itself\n", bad, drawn / 2, fallbacks);
    return bad != 0 || !drawn;
}
