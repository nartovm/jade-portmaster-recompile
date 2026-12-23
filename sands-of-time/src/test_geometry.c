/* Built by test_geometry.py. All mutable inputs and outputs are in arena.
 * The guest stack below the return ESP and popped x87 slots are dead. */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#if defined(__aarch64__)
#include <arm_neon.h>
#endif
#define RECOMP_GENERATED_CODE
#include "recomp_types.h"
__thread SandsRegs g_regs;
ptrdiff_t g_xbox_mem_offset;
typedef RecompXmm GuestXmm;
#define GMEM32 MEM32
#define GMEMF MEMF
#include "hooks.inc"

/* Use the staged layout and reserve functions. The consumer sees the
 * temporary INLINE_ARRAY state, and a flush rotates to an empty buffer. */
#include "sands_vfetch_neon.h"
#include "compact.h"
enum { NV_VERTEX_ATTRS = 6, NV_MAX_INDICES = 3, NG_RES_UPLOADS = 2,
       NG_RES_VB_BYTES = 4096, NG_RES_IB_BYTES = 4096 };
typedef struct { uint32_t offset, type, size, stride; } VertexAttr;
static struct {
    VertexAttr attr[NV_VERTEX_ATTRS];
    uint32_t inline_buf[64];
    float imm_attr[NV_VERTEX_ATTRS][4];
    uint32_t inline_count, idx_count, inline_active;
    uint16_t idx[NV_MAX_INDICES];
} s_gpu;
static struct {
    unsigned res_vertex_used, res_index_used, res_generation;
    unsigned res_upload_count, res_upload_bytes, res_upload_cap;
    uint8_t *res_upload;
} s_ng;
static unsigned draws, flushes, s_direct_res_resets;
#define sands_spike_inc(x) ((void)0)
static void ng_fail(const char *msg) { fprintf(stderr, "%s\n", msg); abort(); }
static void ng_flush_draws(void)
{
    ++flushes;
    free(s_ng.res_upload);
    s_ng.res_upload = NULL;
    s_ng.res_upload_count = s_ng.res_upload_bytes = s_ng.res_upload_cap = 0;
}
static void draw_primitive(void)
{
    const unsigned offsets[] = {0, 12, 16, 24, 28, 32};
    assert(s_gpu.inline_active && s_gpu.idx_count == 3 && s_gpu.idx[2] == 2);
    for (unsigned i = 0; i < NV_VERTEX_ATTRS; ++i) {
        assert(s_gpu.attr[i].offset == offsets[i]);
        assert(s_gpu.attr[i].stride == 36);
    }
    ++draws;
}
#define xbox_GetMemoryOffset() ((void *)g_xbox_mem_offset)
#include "renderer.inc"

static void test_fetch(uint8_t *guest)
{
    for (unsigned j = 0; j < sizeof s_gpu.inline_buf; ++j)
        guest[1+j] = ((uint8_t *)s_gpu.inline_buf)[j] = (uint8_t)(j * 179);
    for (unsigned inl = 0; inl <= 1; ++inl)
    for (unsigned t = 0; t <= 6; ++t)
    for (unsigned n = 1; n <= 4; ++n)
    for (unsigned off = 0; off <= 3; ++off) {
        s_gpu.inline_active = inl;
        s_gpu.inline_count = 37; /* last vertices straddle or exceed the payload */
        VertexAttr *a = &s_gpu.attr[0];
        *a = (VertexAttr){off + !inl, t, n, 17};
        FetchPlan plan = {0};
        fetch_plan(a, &plan);
        float bulk[12][4];
        sands_vfetch_inline_bulk((uint8_t *)bulk, 12, 1, 1, &plan, sands_u8_unit);
        for (unsigned i = 0; i < 12; ++i) {
            float scalar[4], planned[4];
            fetch_attr(a, i, scalar);
            fetch_planned(&plan, i, planned);
            assert(!memcmp(scalar, planned, sizeof scalar));
            assert(!memcmp(scalar, bulk[i], sizeof scalar));
        }
    }
    puts("2688 staged scalar/planned/bulk vertex fetches OK");
}

static void test_renderer(void)
{
    VertexAttr mixed[] = {{0,2,3,0}, {0,5,2,0}, {0,1,4,0}, {0,6,3,0}, {0,0,4,0}, {0,4,3,0}};
    memcpy(s_gpu.attr, mixed, sizeof mixed);
    s_gpu.inline_count = 27;
    draw_inline_array();
    assert(draws == 1 && !s_gpu.inline_active && !memcmp(s_gpu.attr, mixed, sizeof mixed));
    --s_gpu.inline_count;
    draw_inline_array();
    assert(draws == 1);
    s_ng.res_upload_count = NG_RES_UPLOADS;
    assert(ng_resident_reserve(256, 16, 64));
    assert(flushes == 1 && s_ng.res_upload && s_ng.res_upload_cap >= 272);
    s_ng.res_vertex_used = NG_RES_VB_BYTES;
    assert(ng_resident_reserve(256, 16, 64));
    assert(flushes == 2 && s_ng.res_upload && s_ng.res_generation == 1);
    /* A narrow vertex starts at a multiple of its own size. */
    s_ng.res_vertex_used = 50;
    assert(ng_resident_reserve(240, 16, 20) && s_ng.res_vertex_used == 60);
    s_ng.res_vertex_used = 3836;
    assert(ng_resident_reserve(240, 16, 20) && s_ng.res_vertex_used == 3840 && s_ng.res_generation == 1);
    s_ng.res_vertex_used = NG_RES_VB_BYTES - 241; /* fits only without the padding */
    assert(ng_resident_reserve(240, 16, 20) && !s_ng.res_vertex_used && s_ng.res_generation == 2);
    free(s_ng.res_upload);
}

enum { arena = 0x10000, bytes = 0x1400, stack = 0x20000, a = arena, b = a + 128, dest = b + 128 };
static uint8_t mem[0x650000], original[bytes], expected[bytes];
static unsigned seed = 1234;
static unsigned rnd(void)
{
    seed ^= seed << 13;
    seed ^= seed >> 17;
    seed ^= seed << 5;
    return seed;
}
static float value(void) { return ((int)(rnd() % 8001) - 4000) / 37.0f; }

static void inputs(int id, int trial)
{
    memset(&g_regs, 0x55, sizeof g_regs);
    /* Do not correlate precision with flags, aliasing or loop counts. */
    g_fp_control_word = (trial / 127) % 3 == 0 ? 0x7f : (trial / 127) % 3 == 1 ? 0x27f : 0x37f;
    g_df = 0;
    g_fp_top = trial % 8;
    g_esp = stack;
    for (unsigned i = a; i < dest + 80; i += 4) MEMF(i) = value();
    if (trial % 13 == 0) {
        for (unsigned i = a; i < b + 64; i += 4)
            MEMF(i) = (rnd() & 1) ? -0.0f : ldexpf(value(), (int)(rnd() % 35) - 17);
    }
    unsigned out = trial % 3 == 0 ? dest : trial % 3 == 1 ? a : b;
    MEM32(stack + 4) = out;
    MEM32(stack + 8) = a;
    MEM32(stack + 12) = b;
    switch (id) {
    case 0: break;
    case 1:
        g_eax = out;
        MEM32(stack + 4) = a;
        MEM32(stack + 8) = b;
        MEM32(a + 64) = (trial / 3) & 15;
        MEM32(b + 64) = (trial / 48) & 15;
        if (!(trial % 7)) memset(mem + a + 48, 0, 12);
        /* The same matrix twice, and two that overlap in part. (Not 4 bytes
         * apart: there one's last element is the other's flags, and the hook
         * has never kept the lift's order of those two; the title's matrices
         * are separate objects of 68 bytes.) */
        if (trial % 11 < 5) MEM32(stack + 8) = a + (uint32_t[]){0, 68, 16, 60, 64}[trial % 11];
        if (trial % 11 == 5) { MEM32(stack + 4) = a + 48; MEM32(stack + 8) = a; }
        break;
    case 2:
        g_ebx = a;
        MEM32(a + 12) = trial % 4;
        MEM32(a + 20) = trial % 5;
        MEM32(a + 28) = b;
        MEM32(a + 32) = dest + 512;
        for (int i = 0; i < 5; i++) {
            MEM32(b + i * 68) = rnd() & 1;
            MEM32(b + i * 68 + 8) = dest + 256 + i * 12;
            for (int j = 0; j < 3; j++) MEMF(dest + 256 + i * 12 + j * 4) = value();
            MEM32(dest + 512 + i * 12) = rnd() % 5;
            MEM32(dest + 516 + i * 12) = rnd() % 5;
            MEMF(dest + 520 + i * 12) = fabsf(value());
        }
        break;
    case 3:
        g_eax = a; g_edx = dest; g_edi = b; g_esi = trial % 3;
        MEM32(a) = a + 32;
        MEM32(a + 4) = (trial & 1) ? a + 68 : 0;
        MEM32(a + 8) = b + 16;
        MEM32(a + 12) = (trial & 2) ? b + 48 : 0;
        MEM16(b + g_esi * 2) = rnd() % 3;
        MEM16(b + g_esi * 2 + 6) = rnd() % 3;
        break;
    case 4:
        MEM32(stack + 8) = trial & 2 ? dest + 80 : 0;
        MEM32(stack + 12) = a;
        if (trial % 7 == 0) memcpy(mem + a + 16, mem + a, 16);
        if (trial % 11 == 0) memset(mem + a, 0, 64);
        break;
    case 5:
        MEM32(0x37B648) = a;
        MEM32(0x37B610) = (trial & 2) != 0;
        MEM32(a + 8) = (trial & 4) ? 0x8000 : 0;
        MEMF(a + 0x948) = 16777215;
        MEMF(a + 0x95c) = value(); MEMF(a + 0x960) = value();
        for (int i = 0; i < 4; i++) {
            MEM32(a + 0xee0 + i * 4) = (trial & 8) ? rnd() : rnd() % 641;
            MEMF(a + 0xef0 + i * 4) = value();
        }
        MEM32(stack + 4) = dest; MEM32(stack + 8) = dest + 16;
        break;
    case 6: {
        int count = trial % 65;
        g_edx = a;
        if (trial % 11 == 0) MEM32(a + (trial % 3)*4) = 0x7fc01234u;
        if (trial % 17 == 0) MEM32(a + (trial % 3)*4) = 0x7f800000u;
        MEM32(0x451dac) = count;
        MEM32(0x451da8) = dest;
        MEM32(0x451da4) = dest + 1024;
        for (int j = 0; j < count*3; ++j) {
            MEMF(dest + j*4) = trial % 7 ? value() : j/3;
            MEMF(dest + 1024 + j*4) = trial % 5 ? value()/150.0f : 0;
        }
        break;
    }
    case 7:
        g_eax = a;
        g_ecx = b;
        MEM32(a + 64) = trial & 63;
        if (trial % 11 == 0) MEM32(b + (trial % 3)*4) = 0x7fc01234u;
        if (trial % 17 == 0) MEM32(b + (trial % 3)*4) = 0x7f800000u;
        MEM32(stack + 4) = trial & 64 ? b : trial % 5 ? dest : b + 4;
        break;
    }
}

typedef void (*Fn)(void);
#define CASE(x) { #x, ref_##x, sub_##x }
int main(void)
{
    static const struct { const char *name; Fn ref, native; } tests[] = {
        CASE(00352302), CASE(000E0EF0), CASE(00058400), CASE(000CF790), CASE(0035244B), CASE(0036CC00),
        CASE(00047820), CASE(000E0B30)
    };
    test_renderer();
    g_xbox_mem_offset = (ptrdiff_t)mem;
    test_fetch(mem);
    MEMF(0x429344) = 1; MEMF(0x429354) = .5f; MEMF(0x4293c4) = -.5f;
    MEMF(0x429350) = 1e-5f; MEMF(0x42935c) = 4294967296.0f;
    MEM32(0x441864) = 0xff000000;
    int bad = 0;
    for (int i = 0; i < (int)(sizeof tests / sizeof *tests); ++i) {
        int errors = 0, regs = 0;
        for (int trial = 0; trial < 10000; ++trial) {
            inputs(i, trial);
            uint8_t call[1024];
            memcpy(call, mem + stack - 960, sizeof call);
            SandsRegs start = g_regs;
            memcpy(original, mem + arena, bytes);
            tests[i].ref();
            SandsRegs want = g_regs;
            memcpy(expected, mem + arena, bytes);
            g_regs = start;
            memcpy(mem + stack - 960, call, sizeof call);
            memcpy(mem + arena, original, bytes);
            tests[i].native();
            if (memcmp(expected, mem + arena, bytes)) {
                if (!errors++) {
                    int j = 0;
                    while (expected[j] == mem[arena + j]) ++j;
                    printf("%s trial %d changed byte %x\n", tests[i].name, trial, j);
                }
            }
            int all_registers = i >= 6 || i == 3;
            if (memcmp(&want, &g_regs, all_registers ? sizeof want : 64) ||
                memcmp(want.g_xmm, g_regs.g_xmm, sizeof want.g_xmm)) {
                if (!regs++) {
                    printf("%s trial %d register offsets", tests[i].name, trial);
                    for (int j = 0; j < 256; j += 4)
                        if ((all_registers || j < 64 || j >= 128) && memcmp((char *)&want+j, (char *)&g_regs+j, 4))
                            printf(" %d", j);
                    puts("");
                }
            }
        }
        printf("%s 10000 trials, %d memory and %d register differences\n", tests[i].name, errors, regs);
        bad |= errors || regs;
    }
    return bad;
}
