#ifdef SANDS_STAGED
/* Use the same device, stack, direct records and method model as test_d3d. */
#define main differential_main
#include "test_d3d.c"
#undef main
#include <sys/mman.h>
#else
#include <assert.h>
#include <stdio.h>
#include <string.h>
#endif
#include "pb_lost.h"

enum { ALIAS = 0x800F7160u, SLOT = 0x810F7160u, WORDS = 9 };
static const uint32_t commands[WORDS] = {
    0x00081B00, 0x140000, 0x001E29, 0x00040304, 1, 0x00040344, 0x302, 0x00040348, 0x303
};
static const uint32_t result[] = {12000, 0, 0, 0};  /* timestamp, no pixels, done */
typedef struct { uint32_t ring[WORDS], slot[4], seen[WORDS]; } Run;
static unsigned orders, losses;

/* The title writes all words before PUT, the executor reads after it.
 * Interleave the four stores of an earlier query at every possible point. */
static void play(Run r, unsigned step, unsigned report, uint32_t at)
{
    if (report < 4) {
        Run next = r;
        (at == SLOT ? next.slot : next.ring + 2)[report] = result[report];
        play(next, step, report + 1, at);
    }
    if (step < 2 * WORDS + 1) {
        if (step < WORDS) r.ring[step] = commands[step];
        if (step > WORDS) r.seen[step - WORDS - 1] = r.ring[step - WORDS - 1];
        play(r, step + 1, report, at);
    } else if (report == 4) {
        orders++;
        if (at == SLOT) {
            assert(!memcmp(r.seen, commands, sizeof commands));
            assert(!memcmp(r.slot, result, sizeof result));
        } else if (!r.seen[3] && !r.seen[4] && !r.seen[5]) {
            assert(r.seen[0] == 0x00081B00 && r.seen[6] == 0x302);
            losses++;   /* count two, three zero headers, then a CALL */
        }
    }
}

#ifdef SANDS_STAGED
#undef RESOT_LINUX
#include "nv2a_pb_scan.c"
__thread SandsRegs g_regs;
ptrdiff_t ram __asm__("g_xbox_mem_offset");
ptrdiff_t xbox_GetMemoryOffset(void) { return ram; }
int xbox_Nv2aExecutorIdle(void) { return 1; }
int sands_verbose(void) { return 0; }
void sands_direct_ahead(const uint32_t *p) { (void)p; }
void sands_pb_progress(uint32_t at) { assert(at >= 0x80004000u && at < 0x80104000u); }
void nv2a_pb_method(uint32_t sub, uint32_t m, uint32_t v) { assert(!sub); method(m, v); }
void nv2a_pb_exec_method(uint32_t sub, uint32_t m, uint32_t v) { nv2a_pb_method(sub, m, v); }
uint32_t nv2a_pb_exec_payload(uint32_t s, uint32_t m, const uint32_t *p, uint32_t n, int repeat)
{
    (void)s; (void)m; (void)p; (void)n; (void)repeat;
    return 0;
}

static struct { uint32_t prim, idx_count, inline_count, imm_count, imm_used, inline_active; uint16_t *idx; } s_gpu;
static uint16_t s_gpu_idx[4];
static int s_direct_flips_done, s_direct_flips_issued = 2;
#define InterlockedExchange(p, v) (*(p) = (v))
#include "pb_lost.inc"

extern void sub_0036AF40(void), sub_00369FE0(void);
static void staged(void)
{
    uint32_t start = ALIAS - 8;
    ram = (ptrdiff_t)mmap(NULL, 1ull << 32, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
    assert(ram != -1);
    g_esp = STACK;
    V(0x0037B648) = DEVICE;
    D(0) = start; D(4) = 0x80103000u;
    heap = SLOT & ~4095u;                              /* force the allocator above 16 MB */
    /* The end of a test and GetVisibilityTestResult agree on the same
     * slot even when it is above the 24-bit limit. */
    assert(!CALL_(sub_0036AF40, 0x16));
    uint32_t at = sands_d3d_report(V(start + 8));
    assert(D(0x7D4) == (SLOT & ~4095u) && at == SLOT && V(at + 12) == UINT32_MAX);
    memcpy(&V(at), result, sizeof result);
    assert(!CALL_(sub_00369FE0, 0x16, 0x900100, 0x900108));
    assert(!V(0x900100) && V(0x900108) == result[0]);
    assert(!sands_d3d_report(ALIAS));

    s_exec_enabled = 1;
    memcpy(&V(start), commands, sizeof commands);
    memcpy(&V(ALIAS), result, sizeof result);           /* old completion */
    s_gpu.prim = 5;
    nv2a_pb_scan_to(start, start + sizeof commands);
    assert(s_pb_replay && !s_gpu.prim && !model.reg[0x348 / 4]);
    /* One unchanged state of each kind, missing from the damaged segment. */
    V(0x0041F200 + 0x39 * 4) = 0x40354; V(0x0037B494) = 0x203;
    V(0x0041F200 + 0x3E * 4) = 0x40344; V(0x0037B4A8) = 0x302;
    V(0x0041F200 + 0x43 * 4) = 0x40358; V(0x0037B4BC) = 0x10101;
    model.reg[0x354 / 4] = 0x80001D10;
    D(TEXTURE) = OBJECTS;
    V(OBJECTS) = 0x80001; V(OBJECTS + 4) = 0x123400; V(OBJECTS + 12) = 0x001E29;
    D(TARGET) = OBJECTS + 0x100; D(DEPTH) = OBJECTS + 0x200;
    V(D(TARGET) + 16) = 0x09000000; V(D(DEPTH) + 4) = 0x301000;
    V(DEPTH_TEST) = 1;
    D(VIEW_W) = 320; D(VIEW_H) = 240; D(SCALE_X) = D(SCALE_Y) = bits(1);
    D(0) = start;
    D(FLAGS) = 0x2000;
    sands_pb_recover();
    assert(s_pb_replay && !s_direct_flips_done && D(0) == start);
    D(FLAGS) = 0;
    sands_pb_recover();
    assert(!s_pb_replay && s_direct_flips_done == 2);
    assert((V(0x0037B1A8) & 0x687F) == 0x687F);
    nv2a_pb_scan_to(start, D(0));
    assert(model.reg[0x354 / 4] == 0x203 && model.reg[0x344 / 4] == 0x302 && model.reg[0x358 / 4] == 0x10101);
    assert(V(OBJECTS) == 0x80001 && model.reg[0x1B00 / 4] == 0x123400 && model.reg[0x1B04 / 4] == 0x001E29);
    assert(model.reg[0x20C / 4] == 640 && model.reg[0x214 / 4] == 0x301000 && model.reg[NV097_RESOT_DIRECT_DEPTH_TEST / 4]);
    assert(model.clip[0] == 320u << 16 && model.clip[1] == 240u << 16);
    /* A second loss must be reported too. The next clean scan runs normally. */
    g_nv2a_scan_serial = 64;
    V(0x0041F200 + 0x3F * 4) = 0x40348; V(0x0037B4AC) = 0x303;
    V(0x0037B1A8) = 0x40000000;
    D(INPUT) = OBJECTS + 0x301; D(INPUTS) = 1;
    D(INPUT_STREAMS) = OBJECTS + 0x500; D(INPUT_STREAMS + 4) = 24;
    V(D(INPUT) + 0x13 + 8) = 0x32; V(D(INPUT_STREAMS) + 4) = 0x234500;
    D(VERTEX) = OBJECTS + 0x600; V(D(VERTEX) + 4) = 0x10;
    V(D(VERTEX) + 12) = 5; V(D(VERTEX) + 0x114) = 0x100B00;
    V(D(VERTEX) + 0x124) = 1;                         /* one instruction, end of program */
    D(PIXEL) = OBJECTS + 0x800;
    V(0x0041F200) = 0x40260; V(0x0037B3B0) = 0x1234;
    V(0x0041F200 + 0x36 * 4) = 0x41D90; model.reg[0x1D90 / 4] = 0xFF00;
    g_fp_control_word = 0x37F;
    memcpy(&V(start), commands, sizeof commands);
    nv2a_pb_scan_to(start, start + sizeof commands);
    assert(s_pb_replay && !model.reg[0x348 / 4]);
    D(0) = start + sizeof commands;
    sands_pb_recover();
    nv2a_pb_scan_to(start + sizeof commands, D(0));
    assert(!s_pb_replay && model.reg[0x348 / 4] == 0x303);
    assert(model.attr[0][0] == 0x234500 && model.attr[0][1] == 2 && model.attr[0][2] == 3 && model.attr[0][3] == 24);
    assert(model.mode == 6 && !model.start && model.program[0][3] == 1);
    assert(model.colours[8] == 0x1234 && model.reg[0x1D90 / 4] == 0xFF00);
    model.reg[0x348 / 4] = 0;
    nv2a_pb_scan_to(start, start + sizeof commands);
    assert(!s_pb_replay && model.reg[0x348 / 4] == 0x303);

    /* A PUT behind a complete packet is a wrap. Only one inside it
     * truncates the payload. A failed subroutine also stops its caller. */
    V(start) = 0x00081B00; V(start + 4) = 7; V(start + 8) = 9;
    V(start + 12) = 0x00004001;
    V(0x80004000) = 0x00040348; V(0x80004004) = 0x301;
    nv2a_pb_scan_to(start, 0x80004008);
    assert(!s_pb_replay && model.reg[0x1B04 / 4] == 9 && model.reg[0x348 / 4] == 0x301);
    V(start + 8) = 10;
    nv2a_pb_scan_to(start, start + 8);
    assert(s_pb_replay && model.reg[0x1B04 / 4] == 9);
    s_pb_replay = 0;
    V(start) = 0x00200002; V(0x80200000) = 0x05000001;
    V(start + 4) = 0x00040348; V(start + 8) = 0x303;
    nv2a_pb_scan_to(start, start + 12);
    assert(s_pb_replay && model.reg[0x348 / 4] == 0x301);
    munmap((void *)ram, 1ull << 32);
}
#endif

int main(void)
{
    uint32_t pages[64] = {SLOT & ~4095u};
    const uint32_t old = 0x80000000u | (SLOT & 0xFFFFFFu);
    assert(old == ALIAS && !sands_pb_report(old, pages));
    assert(!sands_pb_report(SLOT + 4, pages) && !sands_pb_report(0, pages));
    play((Run){0}, 0, 0, old);
    assert(losses == 2594 && orders == 8855);
    printf("%u of %u orders exposed the CALL with the old address\n", losses, orders);
    orders = losses = 0;
    for (unsigned bank = 0; bank < 4; bank++) {
        pages[63] = 0x80200000u + (bank << 24);
        assert(sands_pb_report(pages[63] + 4080, pages) == pages[63] + 4080);
    }
    assert(sands_pb_report(SLOT, pages) == SLOT);
    play((Run){0}, 0, 0, sands_pb_report(SLOT, pages));
    assert(!losses && orders == 8855);
#ifdef SANDS_STAGED
    staged();
#endif
    return 0;
}
