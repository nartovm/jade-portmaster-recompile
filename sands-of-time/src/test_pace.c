/* pace.inc: what goes by frames goes at the console's pace at any frame rate. The
 * game's own routines are played by small ones that count and swing as it does. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static uint8_t mem[1 << 16] __attribute__((aligned(16)));
#define GMEM32(a) (*(volatile uint32_t *)(mem + (uint32_t)(a)))
#define GMEMF(a) (*(volatile float *)(mem + (uint32_t)(a)))
typedef struct { uint32_t esp; } GuestRegs;
static uint32_t g_esp, g_eax;
static void regs_save(GuestRegs *r) { r->esp = g_esp; }
static void regs_load(const GuestRegs *r) { g_esp = r->esp; }
enum { REAL = 0x10, STEP = 0x14, PULL = 0x18, WATER = 0x1C, OBJECT = 0x100, ROPE = 0x200, POINTS = 0x400, STACK = 0x8000, PUSH = 0x300 };
#define PACE_REAL REAL
#define PACE_STEP STEP
#define PACE_PULL PULL
#define PACE_WATER_STEP WATER
#define PACE_ROPE_AT 0xC
#define PACE_ROPE_COUNT 0x40u
#define PACE_PUSH_AT GMEM32(g_esp + 4u)
#define PACE_CLOCK clock_
#define PACE_CLOCK_GEN clock_gen
#define PACE_ROPE rope
#define PACE_ROPE_GEN rope_gen
#define PACE_PUSH push
#define PACE_PUSH_GEN push_gen
#define PACE_WATER water
#define PACE_WATER_GEN water_gen
static int waters;
static float watered;
void clock_gen(void) { }
void water_gen(void) { waters++; watered += GMEMF(WATER); g_esp += 4; }
void push_gen(void) { GMEMF(POINTS + 0x28) += GMEMF(GMEM32(g_esp + 4)); g_esp += 4; }
/* A weight on a spring, by the places of the last two frames, with what the title does by the frame. */
void rope_gen(void)
{
    const uint32_t r = GMEM32(GMEM32(g_esp + 4) + 0xC), p = GMEM32(r + 0x44);
    GMEMF(g_esp + 4) = GMEMF(STEP);          /* the title keeps the seconds where its argument was */
    float dt = GMEMF(STEP), lost = GMEMF(r + 0x20), x = GMEMF(p + 4), was = GMEMF(p + 0x1C);
    if (dt > 1.0f / 30) dt = 1.0f / 30;
    was = was * (1 - lost) + x * lost;
    GMEMF(p + 0x1C) = x;
    GMEMF(p + 4) = 2 * x - was + (GMEMF(p + 0x28) - 20.0f * x - GMEMF(PULL) * dt * x * 0.1f) * dt * dt;
    GMEMF(p + 0x28) = 0;
    g_esp += 4;
}
#include "pace.inc"

static float swing(int fps, int jitter, float *at)        /* where the weight is after each quarter of a second */
{
    float time = 0, energy = 0;
    int n = 0, i = 0;
    memset(mem, 0, sizeof mem);
    s_pace = s_pace_rope = s_pace_went = 1; s_pace_sum = 0;
    GMEMF(PULL) = 960; GMEM32(OBJECT + 0xC) = ROPE; GMEMF(ROPE + 0x20) = 0.02f; GMEM32(ROPE + 0x40) = 1; GMEM32(ROPE + 0x44) = POINTS;
    GMEM32(POINTS) = 8;
    while (n < 16) {
        float dt = 1.0f / fps * (jitter ? (i % 3 == 0 ? 1.4f : 0.8f) : 1);
        GMEMF(REAL) = GMEMF(STEP) = dt; clock_();
        if (i++ == 0) { GMEMF(PUSH) = 60; g_esp = STACK; GMEM32(STACK + 4) = PUSH; push(); if (GMEMF(PUSH) != 60) exit(1); }
        g_esp = STACK; GMEM32(STACK + 4) = OBJECT; rope();
        if (g_esp != STACK + 4 || GMEMF(PULL) != 960 || GMEMF(ROPE + 0x20) != 0.02f || GMEMF(STEP) != dt) { printf("not put back\n"); exit(1); }
        time += dt;
        if (time >= 0.25f * (n + 1)) at[n++] = GMEMF(POINTS + 4);
        energy += fabsf(GMEMF(POINTS + 4)) * dt;
    }
    return energy;
}

int main(void)
{
    static const int rates[] = {30, 20, 24, 37, 45, 60};
    int bad = 0, i, k, pictures[6][3], pools[6];
    float at[6][16];
    for (i = 0; i < 6; i++) {
        static const struct { uint32_t kind, pictures, delay; } sheet[3] = {{1, 16, 0}, {1, 16, 4}, {4, 9, 12}};
        for (k = 0; k < 3; k++) {
            uint32_t seen = 0, f, last;
            memset(mem, 0, sizeof mem); s_pace_sum = 0; waters = 0; watered = 0;
            for (f = 0; f < (uint32_t)rates[i] * 20; f++) {
                GMEMF(REAL) = GMEMF(STEP) = 1.0f / rates[i]; clock_();
                last = GMEM32(0x40) >> 8 & 0x7F;
                sands_sprite_time(1.0f / rates[i]); sands_sprite(0x40, sheet[k].kind, sheet[k].pictures, sheet[k].delay);
                seen += ((GMEM32(0x40) >> 8 & 0x7F) + sheet[k].pictures - last) % sheet[k].pictures != 0 ? g_sands_ticks > 1 && !sheet[k].delay ? g_sands_ticks : 1 : 0;
                if ((GMEM32(0x40) >> 8 & 0x7F) >= sheet[k].pictures) { printf("picture out of the sheet\n"); return 1; }
                g_esp = STACK; water(); if (g_esp != STACK + 4) return 1;
            }
            pictures[i][k] = (int)seen;
        }
        pools[i] = waters;
        swing(rates[i], i > 2, at[i]);
        printf("%2d FPS: pictures in 20 s %d %d %d, steps of water %d, the rope", rates[i], pictures[i][0], pictures[i][1], pictures[i][2], pools[i]);
        for (k = 0; k < 16; k += 3) printf(" %6.3f", at[i][k]);
        printf("\n");
        for (k = 0; k < 3; k++) if (abs(pictures[i][k] - pictures[0][k]) > pictures[0][k] / 12) bad++;
        if (rates[i] >= 30 && abs(pools[i] - 600) > 8) bad++;
        for (k = 0; k < 16; k++) if (fabsf(at[i][k] - at[0][k]) > 0.12f) bad++;
    }
    printf(bad ? "%d differ from the console's pace\n" : "OK\n", bad);
    return bad != 0;
}
