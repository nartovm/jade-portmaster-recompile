/* Built by test_walk.py: ref_* is the lift, sub_0002FA00 the walk of walk.inc.
 * The title's memory has to be the same to the last bit after both, and the
 * objects noted for hidden.h the same as by a walk of their own. */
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
extern void ref_0002FA00(void);
void sub_0002FA00_gen(void) { abort(); }
static int s_mode;
int nv2a_hw_hidden_mode(void) { return s_mode; }
const float *nv2a_hw_hidden_take(uint32_t *frame) { (void)frame; return NULL; }
void nv2a_hw_hidden_checked(uint64_t *a, uint64_t *b, uint64_t *c, uint32_t *d) { *a = *b = *c = 0; *d = 0; }
int sands_verbose(void) { return 0; }
#include "hidden_title.inc"
SandsElem nv2a_hw_elems[SANDS_ELEMS];
SandsTrack g_sands_track, g_sands_heap_track;
uint8_t nv2a_hw_hidden_glass[SANDS_HID_OBJECTS + 1];
int nv2a_hw_cull_mode(void) { return 0; }
float nv2a_hw_cull_maps[8][SANDS_HID_CELLS];
uint32_t nv2a_hw_cull_saved;
SandsHidPanes nv2a_hw_hidden_panes[16];
#include "walk.inc"
#define M(va) (*(uint32_t *)(g_xbox_mem_offset + (uint32_t)(va)))
#define F(va) (*(float *)(g_xbox_mem_offset + (uint32_t)(va)))
enum { BYTES = 0x800000, STACK = 0x8000, WORLD = 0x10000, CAMERA = 0x11000, DISPLAY = 0x12000, NODES = 0x100000, OBJECTS = 0x110000, MATRICES = 0x180000, BOUNDS = 0x240000, RANGES = 0x300000 };
static unsigned seed = 4711;
static unsigned rnd(void) { seed ^= seed << 13; seed ^= seed >> 17; return seed ^= seed << 5; }
static float some(float wide) { return ((float)(rnd() % 200001) / 100000.0f - 1) * wide; }
static uint32_t object_at(uint32_t i) { return OBJECTS + i * 0xB0; }

int main(void)
{
    uint8_t *mem = calloc(1, BYTES), *before = malloc(BYTES), *want = malloc(BYTES);
    unsigned bad = 0, seen = 0, all = 0, noted = 0;
    g_xbox_mem_offset = (ptrdiff_t)mem;
    F(0x429340) = 255; F(0x429344) = 1; F(0x429350) = 0;
    for (int i = 0; i < 2048; i++) { float r = __builtin_sqrtf((i < 1024 ? 2.0f : 1.0f) * (1 + (i & 1023) / 1024.0f)); uint32_t b; memcpy(&b, &r, 4); M(0x649168 + 4 * i) = b & 0x7FFFFF; }
    uint32_t turn = 0;
    for (int trial = 0; trial < 3000; trial++) {
        const uint32_t n = trial % 11 ? rnd() % 60 : 0;
        const int same = trial % 3 != 0;                 /* a frame like the last one, or another world */
        if (!same) turn = rnd() % 200;
        M(0x758E34) = trial % 17 ? DISPLAY : 0;
        F(DISPLAY + 0xE4) = 400 + some(100); F(DISPLAY + 0x7C) = 1 + some(0.5f);
        M(0x430EA8) = trial % 5 == 0;
        for (int i = 0; i < 0x20; i++) mem[0x46B120 + i] = 0;
        for (uint32_t s = 0; s < 5; s++) {
            static const uint32_t side[5] = {0x46B140, 0x46B164, 0x46B158, 0x46B17C, 0x46B170}, sign[5] = {0x46B138, 0x46B12C, 0x46B128, 0x46B134, 0x46B130};
            for (int i = 0; i < 3; i++) { F(side[s] + 4 * i) = rnd() % 9 ? some(1) : 0; mem[sign[s] + i] = rnd() % 7 ? F(side[s] + 4 * i) > 0 : rnd() & 1; }
        }
        F(0x46B13C) = trial % 4 ? 0 : some(3);
        for (int i = 0; i < 3; i++) F(0x46B14C + 4 * i) = F(CAMERA + 0x30 + 4 * i) = some(20);
        M(WORLD + 0x30) = CAMERA; M(WORLD + 0x480) = trial % 6 ? 0xFFFFFFFF : rnd() % 40;
        M(WORLD + 0x38) = n ? NODES : 0;
        for (uint32_t i = 0; i < n; i++) {
            /* Keep the geometry in place for one view, then move it while
             * the same object can stay in the list. Old addresses still work. */
            const uint32_t slot = i + (trial / 2 & 1) * 64;
            const uint32_t o = object_at(i + turn), m = MATRICES + slot * 0x50, b = BOUNDS + slot * 0x60, r = RANGES + slot * 0x40;
            M(NODES + i * 12) = i + 1 < n ? NODES + (i + 1) * 12 : 0; M(NODES + i * 12 + 4) = o;
            M(o) = (rnd() % 8 ? 0x4000 : 0) | (rnd() % 5 ? 0 : 0x80000) | (rnd() & 0xF);
            M(o + 4) = (rnd() % 8 ? 0x40000 : 0) | (rnd() % 5 ? 0 : 0x20000) | (rnd() % 7 ? 0 : 0x10000000) | (rnd() & 0xF);
            M(o + 8) = rnd() % 9 ? rnd() & 7 : rnd() & 0xF;
            M(o + 0xC) = m; M(o + 0x10) = b; M(o + 0x18) = rnd() % 3 ? r : 0; mem[o + 0x1C] = rnd();
            F(r + 0x34) = rnd() % 3 ? some(3000) : rnd() % 2 ? -1.5f : 0;
            for (int k = 0; k < 16; k++) F(m + 4 * k) = some(k < 12 ? 1.5f : 25);
            if (rnd() % 29 == 0) for (int k = 12; k < 15; k++) M(m + 4 * k) = M(CAMERA + 4 * k);
            M(m + 0x40) = rnd() % 3 ? 0x3E : rnd() & 0x43;
            for (int k = 0; k < 3; k++) { F(b + 4 * k) = some(4); F(b + 0xC + 4 * k) = F(b + 4 * k) + fabsf(some(6)); F(b + 0x30 + 4 * k) = some(4); F(b + 0x3C + 4 * k) = some(4); }
            if (rnd() % 4 == 0) M(b + 0x14) = rnd() % 5 ? 0xFFFFFFFF : 0xFFFFFFFE;
        }
        all += n;
        s_mode = trial % 2; s_hid_worth.rest = s_hid_worth.views = 0;
        memset(&g_regs, 0, sizeof g_regs);
        g_esp = STACK; M(STACK) = 0x2FC3B; M(STACK + 4) = DISPLAY; g_ebx = WORLD; g_esi = DISPLAY; g_edi = 3; g_ebp = 0x7777; g_seh_ebp = 0x7777; g_fp_control_word = 0x27F;
        const SandsRegs start = g_regs;
        memcpy(before, mem, BYTES);
        ref_0002FA00();
        const SandsRegs after = g_regs;
        memset(mem + STACK - 0x400, 0, 0x400);
        memcpy(want, mem, BYTES);
        memcpy(mem, before, BYTES);
        g_regs = start;
        sub_0002FA00();
        memset(mem + STACK - 0x400, 0, 0x400);
        if (memcmp(want, mem, BYTES) || memcmp((uint32_t *)&after + 3, (uint32_t *)&g_regs + 3, 16)) {      /* esp, ebx, esi, edi; the lift keeps ebp elsewhere */
            uint32_t at = 0;
            while (at < BYTES && want[at] == mem[at]) at++;
            if (bad++ < 5) {
                printf("trial %d, %u objects: byte %X (object %u, +%X); esp, ebx, esi, edi", trial, n, at, (at - OBJECTS) / 0xB0, (at - OBJECTS) % 0xB0);
                for (int i = 3; i < 7; i++) printf(" %X/%X", ((uint32_t *)&after)[i], ((uint32_t *)&g_regs)[i]);
                puts("");
            }
        }
        for (uint32_t i = 0; i < n; i++) seen += !(M(object_at(i + turn) + 4) & 4);
        if (s_mode && s_hid_worth.on) {                  /* the same objects as a walk of its own would note */
            const int skip = M(0x430EA8) != 0;
            uint32_t node = M(WORLD + 0x38), i = 0;
            for (; node; node = M(node), i++) {
                const uint32_t o = M(node + 4);
                float box[6];
                const int due = !(M(o + 4) & 4) && sands_hid_wanted(o, M(o + 4), skip) && sands_hid_bounds(o, box);
                const uint32_t place = s_walk[s_walk_now].seen[i].place;
                if (due != (place != 0) || (due && (s_hid.object[place - 1].object != o || s_hid.object[place - 1].seen != s_hid.frame))) { if (bad++ < 5) printf("trial %d object %u: noted %u, due %d\n", trial, i, place, due); }
                noted += due;
            }
        }
    }
    printf("walk: 3000 views, %u objects, %u on the screen, %u noted, %u differ\n", all, seen, noted, bad);
    return bad != 0 || !seen || !noted;
}
