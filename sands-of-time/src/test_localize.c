/* Each invocation sees the same guest addresses, registers and memory.
 * Only DATA..DATA+SIZE is writable. Protect the rest, including constants. */
#define SANDS_REGS_DEFINE
#include "regs.h"
#include <errno.h>
#include <setjmp.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>

__thread SandsRegs g_regs;
ptrdiff_t g_xbox_mem_offset;
volatile uint32_t g_icall_trace[16], g_icall_trace_idx;
volatile uint64_t g_icall_count;
uint32_t g_xbox_code_lo, g_xbox_code_hi;

enum { DATA = 0x100000, SIZE = 16384, TRIALS = 10000 };
static uint8_t *guest;
#define WORD(a) (*(uint32_t *)(guest + (a)))
#define FLOAT(a) (*(float *)(guest + (a)))
typedef void (*Routine)(void);
typedef struct {
    SandsRegs regs, calls[2];
    uint32_t trace[16], index;
    uint64_t count;
    int error;
    uint8_t memory[SIZE];
} State;
static State start, expected, actual;
static uint32_t seed = 0x76acd531;

static uint32_t random32(void)
{
    seed ^= seed << 13;
    seed ^= seed >> 17;
    seed ^= seed << 5;
    return seed;
}

/* Model the opaque manual multiply and the last direct call in 000E0EF0.
 * Snapshot their inputs and change volatile registers across the boundary. */
static SandsRegs calls[2];
void sub_000CD970_enter(void) { calls[1] = g_regs; }
static void multiply(void)
{
    calls[0] = g_regs;
    uint32_t sp = g_regs.g_esp;
    uint32_t dst = WORD(sp + 4), a = WORD(sp + 8), b = WORD(sp + 12);
    for (unsigned i = 0; i < 64; i += 4)
        WORD(dst + i) = WORD(a + i) ^ WORD(b + i);
    g_regs.g_eax = dst;
    g_regs.g_ecx = 0x22334455;
    g_regs.g_esp += 16;
}

void sub_000E1620(void)
{
    calls[1] = g_regs;
    WORD(g_regs.g_esi + 64) |= 8;
    g_regs.g_xmm[3].u[0] ^= g_regs.g_esi;
    g_regs.g_esp += 4;
}

Routine recomp_lookup_manual(uint32_t va) { return va == 0x352302 ? multiply : NULL; }
Routine recomp_lookup(uint32_t va) { (void)va; abort(); }
Routine recomp_lookup_kernel(uint32_t va) { (void)va; abort(); }
void recomp_icall_fail_log(uint32_t va) { (void)va; abort(); }
void recomp_icall_not_code_log(uint32_t va) { (void)va; abort(); }

#define CASE(name) void before_##name(void), after_##name(void);
#include "cases.inc"
#undef CASE
static const struct { const char *name; Routine before, after; } cases[] = {
#define CASE(name) { #name, before_##name, after_##name },
#include "cases.inc"
#undef CASE
};

#ifdef FP_DIFF
// Snapshot an indirect call. Change every kind of cached FP state before
// resuming the caller, or take an exceptional exit from the guest.
static jmp_buf unwind;
static void fp_observer(void)
{
    calls[0] = g_regs;
    if (g_regs.g_eax & 2) longjmp(unwind, 1);
    g_regs.g_fp_top = (g_regs.g_fp_top + 3) & 7;
    g_regs.g_fp_stack[g_regs.g_fp_top] = g_regs.g_xmm[1].d[0];
    g_regs.g_fp_cc ^= 0x4500;
    g_regs.g_fp_cmp = 2;
    g_regs.g_fp_control_word ^= 0x500;
    g_regs.g_xmm[0] = g_regs.g_xmm[3];
}
Routine fp_hook = fp_observer;

void sub_000915F0(void) { calls[0] = g_regs; g_regs.g_esp += 4; }
void sub_0034E2D3(void) { calls[0] = g_regs; g_regs.g_esp += 4; }

static const uint32_t edges[] = {
    0, 0x80000000, 1, 0x807fffff, 0x00800000, 0x7f7fffff,
    0x7f800000, 0xff800000, 0x7f800051, 0xffc00377, 0x7fcbb207,
    0x7fd4c988, 0x3f800000, 0xbf800000, 0x3f000000, 0xc0200000
};
static const uint64_t wide[] = {
    0, 0x8000000000000000, 1, 0x800fffffffffffff, 0x0010000000000000,
    0x7fefffffffffffff, 0x7ff0000000000000, 0xfff0000000000000,
    0x7ff0000000000041, 0xfff8000000000012, 0x7ff8000020000093,
    0xbfe0000000000000, 0x4004000000000000, 0xc00c000000000000,
    0x3ff0000010000000, 0x3ff0000010000001
};
#endif

#ifndef FP_DIFF
/* Routines with floating-point arithmetic: only which of two NaN operands
 * gives the payload may differ (localize.eligible), so give them none. */
static const char *const fp_names[] = {
#include "fp.inc"
    NULL
};

static int without_nans(const char *name)
{
    for (unsigned i = 0; fp_names[i]; i++)
        if (!strcmp(name, fp_names[i])) return 1;
    return 0;
}

static void remove_nans(void *p, size_t bytes)
{
    for (size_t i = 0; i < bytes; i += 4) {
        uint32_t x;
        memcpy(&x, (char *)p + i, 4);
        /* Also covers a double's high word. */
        if ((x & 0x7f800000) == 0x7f800000) x &= ~0x40000000u;
        memcpy((char *)p + i, &x, 4);
    }
}
#endif

static void inputs(Routine fn, unsigned trial)
{
    SandsRegs *r = &start.regs;
    for (size_t i = 0; i < sizeof *r; i += 4) {
        uint32_t x = random32();
        memcpy((char *)r + i, &x, 4);
    }
    uint32_t sp = DATA + SIZE - 256 - (random32() & 0xFC);
    uint32_t a = DATA + 0x200, b = DATA + 0x400, out = DATA + 0x600;
    if (trial % 4 == 1) out = a;
    if (trial % 4 == 2) out = b;
    if (trial % 4 == 3) out = a + 4;
    r->g_esp = sp;
    r->g_fp_top = (int)(trial % 8);
    r->g_fp_control_word = (uint16_t)(0x7f | ((trial / 8 % 16) << 8));
    r->g_df = 0;
    r->g_eax = a;
    r->g_ecx = out;
    r->g_edx = b;
    for (unsigned i = 0; i < 128; i += 4) {
        for (unsigned base = a; base <= b; base += 0x200) {
            uint32_t x = random32();
            switch (trial % 5) {
            case 0: FLOAT(base+i) = i % 20 == 0 ? 1.f : 0.f; break;
            case 1: WORD(base+i) = x; break;
            case 2: FLOAT(base+i) = ((int32_t)(x % 5) - 2); break;
            case 3: WORD(base+i) = 0x7fc00000 | (x & 0x3fffff); break;
            default: FLOAT(base+i) = ((int32_t)x % 10000) / 997.f; break;
            }
        }
        WORD(sp - 128 + i) = random32();
    }
#ifdef FP_DIFF
    unsigned group = trial / 128;
    for (unsigned j = 0; j < 8; ++j) {
        uint64_t value = wide[(group+j) % 16];
        memcpy(&r->g_fp_stack[(r->g_fp_top + j) & 7], &value, 8);
        r->g_xmm[j].q[0] = wide[(group+j+3) % 16];
        r->g_xmm[j].q[1] = wide[(group+j+7) % 16];
    }
    if (group < 16 || group % 4 == 0) {
        for (unsigned j = 0; j < 32; ++j) {
            WORD(a + 4*j) = edges[(group+j) % 16];
            WORD(b + 4*j) = edges[(group+j+1) % 16];
        }
    }
    if (fn == before_sub_0000000F) {
        r->g_eax = group % 4;
        r->g_xmm[2].u[0] = edges[group % 16];
    }
#endif
    WORD(sp) = random32();
    WORD(sp + 4) = out;
    WORD(sp + 8) = a;
    WORD(sp + 12) = b;
#ifdef LIFTED
    if (fn == before_sub_000E17C0 && trial % 5 == 3) {
        // Distinct NaNs can survive as the low word of a stored double.
        WORD(a) = 0x7fcbb207;
        WORD(a + 4) = 0x7fd4c988;
#ifdef FP_DIFF
    } else if (fn == before_sub_000DF500) {
        r->g_esi = a;
        for (unsigned j = 0; j < 3; j++) WORD(sp + 4 + j*4) = WORD(a + 16 + j*4);
    } else if (fn == before_sub_0034E3BB) {
        WORD(sp) = trial % 2 ? 0x27f : random32();
    } else if (fn == before_sub_00091E00) {
        unsigned obj = DATA + 0x1000, mesh = obj + 0x300, indices = obj + 0x400;
        r->g_eax = obj;
        r->g_ecx = indices;
        WORD(sp + 4) = a;
        WORD(sp + 8) = b;
        WORD(sp + 16) = b;
        WORD(sp + 20) = b + 12;
        WORD(obj + 8) = mesh;
        WORD(mesh) = trial % 3 == 0 ? 0 : trial % 3 == 1 ? 4 : 0x400004;
        WORD(mesh + 0x14) = mesh + 0x20;
        WORD(mesh + 0x24) = mesh + 0x28;
        WORD(mesh + 0x28) = 0x80000000;
        WORD(obj + 0x84) = mesh + 0x40;
        WORD(mesh + 0x40) = 0;
        WORD(mesh + 0x48) = mesh + 0x50;
        WORD(mesh + 0x5c) = b + 32;
        WORD(obj + 0x90) = b;
        WORD(obj + 0x10c) = b + 32;
        WORD(obj + 0x1e4) = 0;
        WORD(obj + 0xf8) = WORD(a + 12);
        memcpy(guest + obj + 0x20, guest + b, 36);
        if (trial & 1) FLOAT(b + 0x28) = 1.f;
        WORD(indices) = 1u << 16;
        WORD(indices + 4) = 2;
#else
    } else if (fn == before_sub_000CD970) {
        r->g_esi = DATA + 0x1000;
        WORD(r->g_esi + 0xca0) = DATA + 0x3000;
        WORD(r->g_esi + 0xca4) = trial & 1;
        memcpy(guest + r->g_esi + 0x20, guest + a, 64);
        memcpy(guest + r->g_esi + 0x60, guest + b, 64);
    } else if (fn == before_sub_0036E460) {
        WORD(sp + 4) = a;
        WORD(sp + 8) = trial % 4;
        unsigned p = a + 0x114;
        r->g_df = trial & 1;
        for (int i = 0; i < 3; i++) {
            unsigned count = 2 + random32() % 10;
            WORD(p) = count << 18 | (random32() & 1 ? 0xb00 : 0x100);
            p += 4;
            for (unsigned j = 0; j < count; j++, p += 4) WORD(p) = random32();
        }
        WORD(p) = 0;
    } else if (fn == before_sub_000D2250) {
        WORD(sp + 4) = WORD(a);
        WORD(sp + 8) = WORD(b);
#endif
    } else if (fn == before_sub_0036CC00) {
        uint32_t dev = DATA + 0x1000;
        WORD(dev + 8) = random32();
        for (unsigned i = 0; i < 16; i += 4)
            WORD(dev + 0xee0 + i) = trial % 3 ? random32() % 1024 : random32();
        for (unsigned i = 0; i < 16; i += 4)
            WORD(dev + 0xef0 + i) = WORD(a + i);
        FLOAT(dev + 0x948) = 1;
        FLOAT(dev + 0x95c) = 2.f / 640;
        FLOAT(dev + 0x960) = -2.f / 480;
        WORD(sp + 8) = b;
#ifndef FP_DIFF
    } else if (fn == before_sub_000CF790) {
        r->g_edi = DATA + 0x100;
        r->g_esi = random32() % 20;
        r->g_edx = out == b ? b : DATA + 0x600;
        *(uint16_t *)(guest + r->g_edi + 2 * r->g_esi) = random32() % 8;
        *(uint16_t *)(guest + r->g_edi + 2 * r->g_esi + 6) = random32() % 8;
        WORD(a) = b;
        WORD(a + 4) = trial & 1 ? b : 0;
        WORD(a + 8) = b;
        WORD(a + 12) = trial & 2 ? b : 0;
    } else if (fn == before_sub_0035244B) {
        WORD(sp + 8) = random32() & 1 ? DATA + 0x800 : 0;
        WORD(sp + 12) = a;
#endif
    } else if (fn == before_sub_000E0EF0) {
        r->g_eax = out;
        WORD(sp + 4) = a;
        WORD(sp + 8) = b;
    } else if (fn == before_sub_000E16E0) {
        r->g_eax = out;
        r->g_ecx = a;
        r->g_df = (trial >> 2) & 1;
    }
#else
    (void)fn;
#endif
    memcpy(start.memory, guest + DATA, SIZE);
}

static void run(Routine fn, State *s)
{
    g_regs = start.regs;
    memcpy(guest + DATA, start.memory, SIZE);
    memset(calls, 0, sizeof calls);
    for (unsigned i = 0; i < 16; i++) g_icall_trace[i] = i;
    g_icall_count = g_icall_trace_idx = 31;
    errno = 0;
#ifdef FP_DIFF
    if (setjmp(unwind) == 0) fn();
#else
    fn();
#endif
    s->error = errno;
    s->regs = g_regs;
    memcpy(s->calls, calls, sizeof calls);
    for (unsigned i = 0; i < 16; i++) s->trace[i] = g_icall_trace[i];
    s->index = g_icall_trace_idx;
    s->count = g_icall_count;
    memcpy(s->memory, guest + DATA, SIZE);
}

int main(void)
{
    guest = mmap(NULL, 0x700000, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (guest == MAP_FAILED) return 1;
    g_xbox_mem_offset = (ptrdiff_t)guest;
    WORD(0x37b648) = DATA + 0x1000;
    WORD(0x37b610) = 1;
    FLOAT(0x429344) = 1.f;
    FLOAT(0x429354) = .5f;
    FLOAT(0x42935c) = 0x1p32f;
#ifdef FP_DIFF
    FLOAT(0x429384) = 1e-4f;
    FLOAT(0x429428) = 1e-5f;
    FLOAT(0x4293f8) = 2.f;
#endif
    FLOAT(0x429388) = 0x1p-10f;
    FLOAT(0x4293c4) = -.5f;
    FLOAT(0x42941c) = 3.14159265f;
    FLOAT(0x429444) = 1024.f;
    FLOAT(0x440a24) = .75f;
    *(double *)(guest + 0x645158) = 0x1.8p52;
    if (mprotect(guest, 0x700000, PROT_READ) ||
        mprotect(guest + DATA, SIZE, PROT_READ | PROT_WRITE)) return 1;
    for (unsigned i = 0; i < sizeof cases / sizeof *cases; i++) {
        for (unsigned j = 0; j < TRIALS; j++) {
            inputs(cases[i].before, j);
#ifndef FP_DIFF
            if (without_nans(cases[i].name)) {
                remove_nans(start.memory, sizeof start.memory);
                remove_nans(start.regs.g_fp_stack, sizeof start.regs.g_fp_stack);
                remove_nans(start.regs.g_xmm, sizeof start.regs.g_xmm);
            }
#endif
            run(cases[i].before, &expected);
            run(cases[i].after, &actual);
            const uint8_t *a = (void *)&expected, *b = (void *)&actual;
            if (memcmp(a, b, sizeof expected)) {
                size_t k = 0;
                while (a[k] == b[k]) k++;
                fprintf(stderr, "%s trial %u offset %zu (%s) %02x/%02x\n", cases[i].name,
                        j, k, k >= offsetof(State, memory) ? "memory" : "state", a[k], b[k]);
                return 1;
            }
        }
        printf("%s %d bitwise comparisons OK\n", cases[i].name, TRIALS);
    }
}
