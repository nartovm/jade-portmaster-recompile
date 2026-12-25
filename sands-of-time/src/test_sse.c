/* The lift with XMM registers as vectors (sse.py, guest_addr.cpp) against the
 * lift as it is: every routine of names.h from the same random registers and
 * memory. test_sse.py builds the three libraries. A routine that answers
 * differently is reported only if the plain lift agrees with itself at another
 * level of optimisation: which NaN two NaNs make is the compiler's choice, and
 * some routines read one back as an address. */
#define _GNU_SOURCE
#include "recomp_types.h"
#include <dlfcn.h>
#include <setjmp.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/time.h>
#include <unistd.h>
__thread SandsRegs g_regs;
ptrdiff_t g_xbox_mem_offset;
static const char *const names[] = {
#define F(x) #x,
#include "names.h"
};
enum { SIZE = 1 << 20 };
static uint32_t seed = 1;
static uint32_t r(void) { seed ^= seed << 13; seed ^= seed >> 17; seed ^= seed << 5; return seed; }
static uint32_t word(void)
{
    union { float f; uint32_t u; } v;
    switch (r() % 20) {
        case 0: return (r() % 64) * 4;
        case 1: return 0x3F800000u;
        case 2: return 0;
        case 3: case 4: case 5: case 6: return r() % 5 * 4;
        case 7: case 8: case 9: return r() & 0x3FFFFFFCu;
        default: v.f = ((int)(r() % 20001) - 10000) / 97.0f; return v.u;
    }
}
static sigjmp_buf back;
static void late(int s) { siglongjmp(back, s); }
static int call(void (*f)(void)) 
{
    struct itimerval on = {{0, 0}, {0, 4000}}, off = {{0, 0}, {0, 0}};
    int s = sigsetjmp(back, 1);
    if (!s) { setitimer(ITIMER_REAL, &on, NULL); f(); }
    setitimer(ITIMER_REAL, &off, NULL);
    return s;
}
static int nan32(uint32_t x) { return (x & 0x7F800000u) == 0x7F800000u && (x & 0x7FFFFFu); }
/* 0, or the number of the first word that differs. Two NaNs are equal, at an
 * odd address too: which of two operands' payloads comes out is not defined. */
static int differ(const void *a, const void *b, size_t n)
{
    const uint32_t *x = a, *y = b;
    for (size_t i = 0; i < n / 4; i++) {
        if (x[i] == y[i]) continue;
        uint32_t left = 0;                      /* the bytes no NaN explains */
        for (int k = 0; k < 4; k++) if (((const uint8_t *)&x[i])[k] != ((const uint8_t *)&y[i])[k]) left |= 1u << k;
        for (int k = -3; k <= 3; k++) {
            uint32_t p, q;
            if ((long)(i * 4) + k < 0 || i * 4 + (size_t)k + 4 > n) continue;
            memcpy(&p, (const char *)a + i * 4 + k, 4); memcpy(&q, (const char *)b + i * 4 + k, 4);
            if (nan32(p) && nan32(q)) left &= ~(k < 0 ? 15u >> -k : 15u << k);
        }
        if (left) return (int)i + 1;
    }
    return 0;
}
int main(void)
{
    int fd = memfd_create("m", 0); ftruncate(fd, SIZE);
    char *base = mmap(NULL, (1ull << 32) + (4u << 20), PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
    base += SIZE;
    for (long k = -1; k < 4098; k++) if (mmap(base + k * SIZE, SIZE, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_FIXED, fd, 0) == MAP_FAILED) { perror("mmap"); return 1; }
    g_xbox_mem_offset = (ptrdiff_t)base;
    void *old = dlopen("./old.so", RTLD_LAZY), *new = dlopen("./new.so", RTLD_LAZY), *again = dlopen("./again.so", RTLD_LAZY);
    if (!old || !new || !again) { puts(dlerror()); return 1; }
    signal(SIGALRM, late); signal(SIGFPE, late); signal(SIGSEGV, late); signal(SIGILL, late); signal(SIGBUS, late);
    static uint32_t start[SIZE / 4], after[SIZE / 4];
    long good = 0, skipped = 0, bad = 0, changed = 0, noise = 0; unsigned functions = sizeof names / sizeof *names;
    for (unsigned k = 0; k < functions; k++) {
        void (*a)(void) = (void (*)(void))dlsym(old, names[k]), (*b)(void) = (void (*)(void))dlsym(new, names[k]), (*o)(void) = (void (*)(void))dlsym(again, names[k]);
        if (!a || !b) { printf("%s is missing\n", names[k]); continue; }
        int faults = 0;
        for (int trial = 0; trial < 40; trial++) {
            if (trial % 8 == 0) for (unsigned i = 0; i < SIZE / 4; i++) start[i] = word();
            SandsRegs s, x, y; uint32_t *w = (uint32_t *)&s;
            for (unsigned i = 0; i < sizeof s / 4; i++) w[i] = word();
            g_regs = s;
            g_eax = r() % 4 ? (r() & 0x3FFFFFFCu) : r() % 9; g_ecx = (r() & 0x3FFFFFFCu); g_edx = r() % 4 ? (r() & 0x3FFFFFFCu) : r() % 9; g_ebx = (r() & 0x3FFFFFFCu); g_esi = (r() & 0x3FFFFFFCu); g_edi = (r() & 0x3FFFFFFCu);
            g_esp = (0x40000u + r() % 0x1000u) & ~15u; g_ebp = g_esp + 64; g_fp_top = r() & 7; g_df = 1; g_fp_control_word = 0x27F;
            for (int i = 0; i < 8; i++) g_fp_stack[i] = (int)r() / 7.0;
            s = g_regs;
            memcpy(base, start, SIZE); g_regs = s; int e = call(a); x = g_regs; memcpy(after, base, SIZE);
            if (e) { skipped++; continue; }
            memcpy(base, start, SIZE); g_regs = s; int g = call(b); y = g_regs;
            if (g == SIGALRM) { skipped++; continue; }
            changed += memcmp(after, start, SIZE) != 0;
            int m = differ(after, base, SIZE), q = differ(&x, &y, sizeof x);
            uint32_t before = m ? ((uint32_t *)base)[m - 1] : 0;
            if (g || m || q) {
                memcpy(base, start, SIZE); g_regs = s;
                if (call(o) || differ(after, base, SIZE) || differ(&x, &g_regs, sizeof x)) { noise++; continue; }
                if (!faults++) printf("%s, trial %d: signal %d, memory word %d, register word %d: %08X, not %08X\n", names[k], trial, g, m, q,
                    q ? ((uint32_t *)&y)[q - 1] : before, q ? ((uint32_t *)&x)[q - 1] : m ? after[m - 1] : 0);
                bad++;
            }
            else good++;
        }
    }
    printf("sse: %u routines, %ld runs the same (%ld wrote memory), %ld out of time, %ld undecided, %ld different\n", functions, good, changed, skipped, noise, bad);
    return bad != 0 || good < 500;
}
