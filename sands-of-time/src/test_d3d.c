/* The title's Direct3D by hand (d3d.inc) beside the routines it took the place
 * of: test_d3d.py builds this file with each, both play the same random calls
 * and print what the executor would know at every draw and what the title's
 * memory holds after every call. The two texts have to be the same.
 *
 * argv: seed, steps, [step to explain] */
#define _GNU_SOURCE
#include <assert.h>
#include <dlfcn.h>
#include <math.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "sands_regs.h"
extern const ptrdiff_t sands_mem_offset __asm__("g_xbox_mem_offset");
#define g_xbox_mem_offset sands_mem_offset
static inline __attribute__((always_inline)) void *sands_hook_ptr(uint32_t va) { return (void *)((uintptr_t)sands_mem_offset + va); }
#define GMEM32(va) (*(volatile uint32_t *)sands_hook_ptr((uint32_t)(va)))
#define GMEMF(va)  (*(volatile float *)sands_hook_ptr((uint32_t)(va)))
#define D3D_DEVICE_GLOBAL 0x0037B648u
#define RESOT_TLS __thread
typedef int LONG;
typedef int32_t BOOL;
static void Sleep(unsigned ms) { (void)ms; }
static uint64_t GetTickCount64(void) { return 0; }
#include "nv2a_direct.h"

/* -- The runtime, as far as these routines see it -- */
enum { SLOTS = 60000 };
static struct { uint32_t prim, words, *data; } slot[SLOTS];
static uint32_t slots = 1;
int nv2a_direct_mode(void) { return 1; }
uint32_t *nv2a_direct_up_begin(uint32_t prim, uint32_t words, uint32_t *token)
{
    assert(slots < SLOTS);
    slot[slots].prim = prim; slot[slots].words = words;
    free(slot[slots].data);
    slot[slots].data = malloc(words * 4 + 4);
    memset(slot[slots].data, 0xEE, words * 4 + 4);
    *token = slots;
    return slot[slots++].data;
}
void nv2a_direct_up_trim(uint32_t token, uint32_t words) { slot[token].words = words; }
static uint32_t drawn[SLOTS][3], draws = 1;
uint32_t nv2a_direct_prepare(uint32_t prim, uint32_t count, uint32_t va)
{
    if (count == 13) return 0;
    drawn[draws][0] = prim; drawn[draws][1] = count; drawn[draws][2] = va;
    return draws++;
}
uint32_t nv2a_direct_pushbuffer(uint32_t va, uint32_t words) { return nv2a_direct_prepare(~0u, words, va); }
int nv2a_direct_flip_behind(void) { return 0; }
void nv2a_direct_flip_wait(void) {}
long xbox_Nv2aKickTotal(void) { return 0; }
int xbox_Nv2aCaughtUp(void) { return 1; }
uint32_t sands_dma_resolve(uint32_t offset) { return offset < 0x100000u ? 0x80000000u + offset : offset; }
void sands_pb_reserve(uint32_t a, uint32_t b, uint32_t c) { (void)a; (void)b; (void)c; abort(); }
uint32_t sands_pb_cursor(uint32_t a) { return a; }
unsigned sands_fence_waiters;
/* The title's heap: surfaces' headers of 24 bytes and vertex programs, all others 4 KB
 * each. What was freed last is given out first. */
static uint32_t heap = 0x00A00000, freed[2][4096], frees[2];
void sub_00015110(void)
{
    uint32_t size = GMEM32(g_esp + 4), flags = GMEM32(g_esp + 8), kind = size != 24;
    assert(size <= 4096);
    if (frees[kind]) g_eax = freed[kind][--frees[kind]];
    else { g_eax = heap; heap += kind ? 4096 : 48; }
    if (flags & 0x40000000u) memset(sands_hook_ptr(g_eax), 0, size);
    g_esp += 12;
}
void sub_00015180(void)
{
    uint32_t at = GMEM32(g_esp + 4), kind = (GMEM32(at) & 0xFF070000u) != 0x01050000u;
    freed[kind][frees[kind]++] = at;
    g_esp += 12;
}
int g_force_return;
void sub_0036FF60(void) { g_esp += 4; }                 /* KickOff */

#ifdef OLD
#include "old_hooks.inc"
extern void sub_0036A9D0(void), sub_0036AC30(void), sub_0036BC50(void), sub_0036CC00(void), sub_0036EC50(void), sub_0036EEF0(void), sub_0036FF30(void);
#else
#include "d3d.inc"
SandsRecords g_sands_records;
const void *g_sands_records_writer;
_Thread_local char g_sands_records_mine;
volatile LONG g_sands_flips_done;
#endif
extern void sub_0036E840(void), sub_00378DB0(void), sub_0036BDB0(void), sub_0036EA00(void), sub_0036EA50(void), sub_0036E9A0(void);
extern void sub_0036FF50(void);
/* Calls and jumps that the lift does by address. */
void (*sands_icall(uint32_t va))(void)
{
    char name[24];
    void (*fn)(void);
    snprintf(name, sizeof name, "sub_%08X", va);
    fn = (void (*)(void))dlsym(NULL, name);
    if (!fn) { printf("a call of %08X\n", va); exit(4); }
    return fn;
}
void (*sands_itail(uint32_t va))(void) { return sands_icall(va); }

/* -- The executor's side: what it would know -- */
static struct {
    uint32_t reg[2048];                 /* registers by their own methods, and tokens that hold a value */
    uint32_t attr[16][4], constant[192][4], program[136][4], load, start, constant_at, mode, writes;
    uint32_t colours[33], fog[4], clip[2], surface[4], bump[18], pixel[58], stage[4][3];
} model;
static uint64_t mix(uint64_t h, const void *p, size_t n)
{
    const uint8_t *b = p;
    while (n--) h = (h ^ *b++) * 1099511628211ull;
    return h;
}
static uint64_t events = 14695981039346656037ull;
static unsigned event_count;
static int explain;
static void show(void)
{
    const struct { const char *name; const uint32_t *at; size_t words, wide; } part[] = {
        {"attr", model.attr[0], 64, 4}, {"const", model.constant[0], 768, 4}, {"program", model.program[0], 544, 4}, {"load..writes", &model.load, 5, 5},
        {"colours", model.colours, 33, 8}, {"fog", model.fog, 4, 4}, {"clip", model.clip, 2, 2}, {"surface", model.surface, 4, 4},
        {"bump", model.bump, 18, 6}, {"pixel", model.pixel, 58, 8}, {"stage", model.stage[0], 12, 3}};
    for (int i = 0; i < 2048; i++) if (model.reg[i]) printf("    %04X %08X\n", i * 4, model.reg[i]);
    for (size_t p = 0; p < sizeof part / sizeof *part; p++)
        for (size_t i = 0; i < part[p].words; i += part[p].wide) {
            printf("    %s %zu:", part[p].name, i / part[p].wide);
            for (size_t k = i; k < i + part[p].wide && k < part[p].words; k++) printf(" %08X", part[p].at[k]);
            printf("\n");
        }
}
static void event(const char *name, const void *p, size_t n)
{
    event_count++;
    events = mix(events, name, strlen(name));
    events = mix(events, p, n);
    events = mix(events, &model, sizeof model);
    if (!explain) return;
    printf("  event %s:", name);
    for (size_t i = 0; i < n / 4 && i < 12; i++) printf(" %08X", ((const uint32_t *)p)[i]);
    printf("\n");
    show();
}
static const uint32_t *record(uint32_t token, uint32_t *words, uint32_t *prim)
{
#ifndef OLD
    if (token & SANDS_RECORDS_TOKEN) {
        const SandsRecord *r = sands_records_at(&g_sands_records, token);
        *words = r->words; *prim = r->prim;
        return r->data;
    }
#endif
    assert(token && token < slots);
    *words = slot[token].words; *prim = slot[token].prim;
    return slot[token].data;
}
static void constants(uint32_t at, const uint32_t *w, uint32_t n)
{
    for (uint32_t i = 0; i < n; i++) if (at * 4 + i < 768) model.constant[0][at * 4 + i] = w[i];
}
static void method(uint32_t m, uint32_t v);
static void packets(const uint32_t *w, uint32_t n)
{
    for (uint32_t at = 0; at < n; ) {
        uint32_t head = w[at++], count = head >> 18 & 0x7FF, m = head & 0x1FFC;
        assert(at + count <= n);
        for (uint32_t i = 0; i < count; i++) method((head & 0xE0000000u) == 0x40000000u ? m : m + i * 4, w[at++]);
    }
}
static void method(uint32_t m, uint32_t v)
{
    uint32_t n = 0, prim = 0;
    const uint32_t *w;
    if (m >= 0x0B00 && m < 0x0B80) { if (model.load < 544) model.program[0][model.load] = v; model.load++; return; }
    if (m >= 0x0B80 && m < 0x0C00) { if (model.constant_at < 768) model.constant[0][model.constant_at] = v; model.constant_at++; return; }
    if (m >= 0x0AC0 && m < 0x0AE0) { model.colours[(m - 0x0AC0) / 4] = v; return; }
    if (m >= 0x0260 && m < 0x0280) { model.colours[8 + (m - 0x0260) / 4] = v; return; }
    if (m >= 0x1E40 && m < 0x1E60) { model.colours[16 + (m - 0x1E40) / 4] = v; return; }
    if (m >= 0x0AA0 && m < 0x0AC0) { model.colours[24 + (m - 0x0AA0) / 4] = v; return; }
    switch (m) {
    case 0x1E60: model.colours[32] = v; return;
    case 0x03B8: return;                                /* nothing reads it */
    case 0x1EA4: model.constant_at = v * 4; return;
    case 0x1E9C: model.load = v * 4; return;
    case 0x1EA0: model.start = v; return;
    case 0x1E94: model.mode = v; return;
    case 0x1E98: model.writes = v; return;
    case NV097_RESOT_DIRECT_RUN: event("indexed", drawn[v], 12); return;
    case NV097_RESOT_DIRECT_PUSHBUFFER: event("list", drawn[v], 12); return;
    case NV097_RESOT_DIRECT_UP: w = record(v, &n, &prim); model.reg[1] = prim; event("vertices", w, n * 4); return;
    case NV097_RESOT_DIRECT_BEGIN: event("begin", &v, 4); return;
    case NV097_RESOT_DIRECT_IMMEDIATE: w = record(v, &n, &prim); event("vertex", w, n * 4); return;
    case NV097_RESOT_DIRECT_END: event("end", NULL, 0); return;
    case NV097_RESOT_DIRECT_CLEAR: w = record(v, &n, &prim); assert(n == 5); event("clear", w, 20); return;
    case NV097_RESOT_DIRECT_FLIP: event("flip", &v, 4); return;
    case NV097_RESOT_DIRECT_PACKETS: w = record(v, &n, &prim); packets(w, n); return;
    case NV097_RESOT_DIRECT_CONSTANTS: w = record(v, &n, &prim); constants(w[0], w + 1, n - 1); model.constant_at = w[0] * 4 + n - 1; return;
    case NV097_RESOT_DIRECT_VIEWPORT:
        w = record(v, &n, &prim); assert(n == 9);
        memcpy(model.constant[59], w + 1, 16);
        if (w[0]) memcpy(model.constant[58], w + 5, 16);
        return;
    case NV097_RESOT_DIRECT_PROGRAM:
        w = record(v, &n, &prim);
        model.load = w[0] * 4;
        for (uint32_t i = 1; i < n; i++, model.load++) if (model.load < 544) model.program[0][model.load] = w[i];
        return;
    case NV097_RESOT_DIRECT_START:
#ifndef OLD
        if (v & SANDS_KEPT_START) {
            const SandsProgram *p = g_sands_kept.program[v & ~SANDS_KEPT_START];
            assert(p->id == (v & ~SANDS_KEPT_START));
            memcpy(model.program, p->program, p->words * 4);
            model.load = p->words;
            v = 0;
        }
#endif
        model.start = v;
        return;
    case NV097_RESOT_DIRECT_MODE: model.mode = v >> 8 & 0xFFFF; if (v >> 31) model.writes = v & 1; return;
    case NV097_RESOT_DIRECT_FIXED_COMBINER:
#ifndef OLD
        if (v & SANDS_KEPT_TOKEN) { memcpy(model.colours, g_sands_kept.colour[v & ~SANDS_KEPT_TOKEN], 33 * 4); return; }
#endif
        w = record(v, &n, &prim); assert(n == 33);
        model.colours[32] = w[0];
        memcpy(model.colours, w + 1, 32); memcpy(model.colours + 16, w + 9, 32);
        memcpy(model.colours + 8, w + 17, 32); memcpy(model.colours + 24, w + 25, 32);
        return;
    case NV097_RESOT_DIRECT_VERTEX_STATE:
#ifndef OLD
        if (v & SANDS_KEPT_TOKEN) { w = record(v & ~SANDS_KEPT_TOKEN, &n, &prim); assert(n == 64); memcpy(model.attr, w, 256); return; }
#endif
        w = record(v, &n, &prim); assert(n == 34);
        for (uint32_t i = 0; i < 16; i++) {
            if (w[0]) { model.attr[i][1] = w[1 + i] & 15; model.attr[i][2] = w[1 + i] >> 4 & 15; model.attr[i][3] = w[1 + i] >> 8 & 255; }
            if (w[17] >> i & 1) model.attr[i][0] = sands_dma_resolve(w[18 + i]);
        }
        return;
    case NV097_RESOT_DIRECT_TEXTURE: w = record(v, &n, &prim); assert(n == 4); memcpy(model.stage[w[0]], w + 1, 12); return;
    case NV097_RESOT_DIRECT_FOG: w = record(v, &n, &prim); assert(n == 4); memcpy(model.fog, w, 16); return;
    case NV097_RESOT_DIRECT_CLIP: w = record(v, &n, &prim); assert(n == 2); memcpy(model.clip, w, 8); return;
    case NV097_RESOT_DIRECT_SURFACE: w = record(v, &n, &prim); assert(n == 4); memcpy(model.surface, w, 16); return;
    case NV097_RESOT_DIRECT_BUMP: w = record(v, &n, &prim); assert(n == 18); memcpy(model.bump, w, 72); return;
    case NV097_RESOT_DIRECT_COMBINER: w = record(v, &n, &prim); assert(n == 58); memcpy(model.pixel, w, 232); return;
    default: model.reg[m / 4] = v;
    }
}

/* -- The title -- */
enum { DEVICE = 0x0037B650, STACK = 0x00900000, RING = 0x80400000, OBJECTS = 0x00A00000, LIST = 0x80800000 };
#define V(va) (*(uint32_t *)sands_hook_ptr(va))
#define D(at) V(DEVICE + (at))
static uint64_t state;
static uint32_t rnd(void) { state = state * 6364136223846793005ull + 1442695040888963407ull; return (uint32_t)(state >> 33); }
static uint32_t below(uint32_t n) { return rnd() % n; }
static uint32_t bits(float f) { uint32_t b; memcpy(&b, &f, 4); return b; }
static uint32_t some(const uint32_t *list, uint32_t n) { return list[below(n)]; }
#define SOME(...) some((const uint32_t[]){__VA_ARGS__}, sizeof(uint32_t[]){__VA_ARGS__} / 4)
static uint32_t call(void (*fn)(void), uint32_t n, const uint32_t *args)
{
    const uint32_t esp = g_esp;
    while (n--) { g_esp -= 4; V(g_esp) = args[n]; }
    g_esp -= 4; V(g_esp) = 0x12345678;
    fn();
    if (g_esp != esp) { printf("the stack is off by %d\n", (int)(g_esp - esp)); exit(3); }
    return g_eax;
}
#define CALL_(fn, ...) call(fn, sizeof(uint32_t[]){__VA_ARGS__} / 4, (const uint32_t[]){__VA_ARGS__})
#define CALL0(fn) call(fn, 0, NULL)
static uint32_t arena(uint32_t bytes) { uint32_t at = heap; heap += (bytes + 31) & ~15u; return at; }

enum { TEXTURES = 28, BUFFERS = 12, SHADERS = 24, PIXELS = 4, TABLES = 10, LISTS = 6 };
static uint32_t texture[TEXTURES], buffer[BUFFERS], shader[SHADERS], pixel[PIXELS], table[TABLES], list[LISTS], targets[16], ntargets, depths[8], ndepths;

static uint32_t make_texture(uint32_t format, int rows)
{
    uint32_t t = arena(20), u = 4 + below(6), v = 4 + below(6);
    V(t) = 0x01040001; V(t + 4) = 0x01000000 + below(0x1000) * 0x1000; V(t + 8) = 0;
    V(t + 0xC) = 0x29 | format << 8 | 1 << 16 | (rows ? 0 : u << 20 | v << 24);
    V(t + 0x10) = rows ? (below(64)) << 24 | (below(512) + 15) << 12 | (below(640) + 15) : 0;
    return t;
}
static uint32_t make_shader(void)
{
    uint32_t n = 1 + below(60), kind = below(12), f = arena(8 + n * 16 + 64), d = arena(256), out = arena(8), at = d;
    for (uint32_t i = 0; i < n * 4; i++) V(f + 4 + i * 4) = rnd() * 2u + (rnd() & 1);
    for (uint32_t i = 0; i < n; i++) V(f + 4 + i * 16 + 12) = (V(f + 4 + i * 16 + 12) & ~1u) | (i == n - 1);
    if (kind == 0) V(f + 4 + n * 16 - 4) &= ~1u;                    /* no end */
    if (kind == 1 && n > 2) V(f + 4 + 12) |= 1;                      /* an end in the middle */
    V(f) = SOME(0x2078, 0x2078, 0x2078, 0x7378, 0x7778) | n << 16;
    V(at) = 0x20000000; at += 4;
    for (uint32_t r = 0; r < 16; r++) if (r == 0 || below(3) == 0) { V(at) = 0x40000000 | SOME(0x32, 0x40, 0x22, 0x16, 0x12, 0x24) << 16 | r; at += 4; }
    if (below(8) == 0) { V(at) = 0x80000000 | 1 << 25 | below(90); at += 4; for (int i = 0; i < 4; i++, at += 4) V(at) = rnd(); }      /* constants: a packet that is no program */
    V(at) = 0xFFFFFFFF;
    CALL_(sub_0036E840, d, f, out, 0);
    return V(out);
}
static void make_list(uint32_t l)
{
    uint32_t n = 0, w = V(l + 4);
    for (int k = below(6) + 1; k--; ) {
        uint32_t count = 1 + below(3);
        V(w + n++ * 4) = count << 18 | SOME(0x0300, 0x1B00, 0x1B40, 0x0A60, 0x17FC);
        for (uint32_t i = 0; i < count; i++) V(w + n++ * 4) = rnd();
    }
    V(l + 0xC) = n * 4 + 4;
}
static void setup(void)
{
    static const struct { uint32_t format; int rows; } colour[] = {{6,0},{7,0},{5,0},{0x12,1},{0x1E,1},{0x11,1},{0x1C,1}}, deep[] = {{0x2A,0},{0x2C,0},{0x2E,1},{0x30,1},{0x2F,1}}, any[] = {{0xC,0},{0xE,0},{0xF,0},{0xB,0},{0x19,0},{4,0},{0x28,0}};
    uint32_t back = arena(24), real = arena(24);
    g_esp = STACK;
    g_fp_control_word = 0x27F;
    V(0x0037B648) = DEVICE;
    D(0) = RING; D(4) = RING + (32 << 20); D(0x24) = RING; D(0x28) = D(4) + 0x204;
    D(0x2C) = 100; D(0x30) = arena(16); V(D(0x30)) = 0x7FFFFFFF;
    D(0x38) = 7; D(0x48) = arena(64); D(0x1C20) = arena(128);
    V(0x0037DDE0) = 0x10000; V(0x0037DDE4) = 0x20000;
    D(0x95C) = D(0x960) = D(0x964) = D(0x96C) = D(0x970) = D(0x944) = D(0x93C) = bits(1.0f);
    D(0x948) = 0x4B7FFFFF; D(0xEE8) = 640; D(0xEEC) = 480; D(0xEF4) = bits(1.0f);
    D(0xEF8) = D(0xEFC) = bits(0.53125f);
    for (int i = 0; i < 16; i++) D(0xCA0 + i * 4) = bits((float)(int)(below(200)) / 50.0f - 2);
    V(back) = 0x81050001; V(back + 4) = 0x02000000; V(back + 0xC) = 0x1E29 | 1 << 16; V(back + 0x10) = 39u << 24 | 479 << 12 | 639;
    memcpy(&V(real), &V(back), 24); V(real + 4) = 0x02200000;
    D(0x1A10) = 2; D(0x1A14) = back; D(0x1A18) = real;
    for (int i = 0; i < 4; i++) D(0xC + i * 4) = 0x80000000u;
    for (int i = 0; i < TEXTURES; i++) {
        if (i < 7) targets[ntargets++] = texture[i] = make_texture(colour[i].format, colour[i].rows);
        else if (i < 12) depths[ndepths++] = texture[i] = make_texture(deep[i - 7].format, deep[i - 7].rows);
        else texture[i] = make_texture(any[i % 7].format, 0);
    }
    for (int i = 0; i < BUFFERS; i++) { buffer[i] = arena(16); V(buffer[i]) = 0x01000001; V(buffer[i] + 4) = i & 1 ? 0x1000 * i : 0x01800000 + 0x10000 * i; }
    for (int i = 0; i < PIXELS; i++) {
        uint32_t o = arena(0x110);
        pixel[i] = arena(16);
        for (int k = 0; k < 0x40; k++) V(o + k * 4) = below(4) ? rnd() : 0;
        V(o + 0xD8) = below(1 << 20);
        if (i & 1) V(o + 0x20) = V(o + 0x24) = 0;
        V(pixel[i] + 8) = o;
    }
    for (int i = 0; i < TABLES; i++) {
        uint32_t offset = 0;
        table[i] = arena(256);
        for (int k = 0; k < 16; k++) {
            const int there = k == 0 || below(3) == 0;
            V(table[i] + k * 16) = i > 7 && there ? below(2) : 0;
            V(table[i] + k * 16 + 4) = there ? offset : 0;
            V(table[i] + k * 16 + 8) = there ? SOME(0x32, 0x40, 0x22, 0x16, 0x12) : 2;
            V(table[i] + k * 16 + 12) = 0;
            if (there) offset += 12;
        }
    }
    for (int i = 0; i < LISTS; i++) {
        list[i] = arena(0x20);
        V(list[i]) = i & 1 ? 0x81000001 : 0x00000001;
        V(list[i] + 4) = arena(256);
        make_list(list[i]);
    }
    for (int s = 0; s < 4; s++) {
        const uint32_t t = 0x0037B1B0 + s * 0x80;
        V(t + 4) = V(t + 8) = 1; V(t + 0xC) = V(t + 0x10) = 2; V(t + 0x30) = s ? 1 : 4; V(t + 0x34) = 2; V(t + 0x3C) = 0; V(t + 0x40) = s ? 1 : 4; V(t + 0x44) = 2;
        V(t + 0x50) = 1; V(t + 0x70) = s;
    }
    V(0x0037B5EC) = 1; V(0x0037B5F8) = 0x900; V(0x0037B530) = bits(1.0f); V(0x0037B52C) = bits(100.0f);
    V(0x0037B1A8) = 0x3FFFFFFF;
#ifndef OLD
    g_sands_records.base = aligned_alloc(4096, SANDS_RECORDS_BYTES);
    g_sands_records_writer = &g_sands_records_mine;
#endif
    /* As the library starts: a target, a depth surface, vertices by their fields. */
    CALL_(sub_0036F000, 0x142);
    {
        uint32_t depth = call(sub_00378DB0, 2, (const uint32_t[]){depths[2], 0});
        D(0x1A04) = 0;
        CALL_(sub_0036A390, back, depth);
    }
    for (int i = 0; i < SHADERS; i++) shader[i] = make_shader();
}
static float small(void) { return (float)(int)below(2000) / 1000.0f - 0.5f; }
static const char *step(void)
{
    const uint32_t kind = below(100), t = texture[below(TEXTURES)], s = below(4);
    uint32_t a = arena(0);
    if (kind < 16) {
        CALL_(sub_00375B50, 5, below(40) + 1, 0x00B80000 + below(64) * 2);
        return "DrawIndexedVertices";
    }
    if (kind < 26) { CALL_(sub_0036AC30, s, below(5) ? t : 0); return "SetTexture"; }
    if (kind < 34) {
        const uint32_t from = 0x00901000, n = 4 * (1 + below(16)) + (below(6) ? 0 : below(3));
        for (uint32_t i = 0; i < n; i++) V(from + i * 4) = rnd();
        g_ecx = below(180); g_edx = from;
        CALL_(sub_0036EB00, n);
        return "SetVertexShaderConstant";
    }
    if (kind < 43) {
        const uint32_t f = below(TABLES), at = 0x00902000;
        for (int i = 0; i < 2; i++) { V(at + i * 12) = buffer[below(BUFFERS)]; V(at + i * 12 + 4) = 12 + below(30) * 4; V(at + i * 12 + 8) = below(4) * 64; }
        if (below(6) == 0) CALL_(sub_0036EC50, 0, 0, 0);
        else CALL_(sub_0036EC50, table[f], f > 7 ? 2 : 1, at);
        return "vertex input";
    }
    if (kind < 51) { CALL_(sub_0036F000, below(7) ? shader[below(SHADERS)] : SOME(0x142, 0x144, 0x112, 0x044)); return "SetVertexShader"; }
    if (kind < 59) {
        /* a stage's states, as the title sets them: into the table, marked dirty */
        const uint32_t at = 0x0037B1B0 + s * 0x80, colour = below(3);
        if (colour) {
            V(at + 0x30) = SOME(1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 22, 23, 24, 25);
            V(at + 0x34) = SOME(0, 1, 2, 3, 4, 5, 0x10, 0x12, 0x20, 0x22); V(at + 0x38) = SOME(0, 1, 2, 3, 0x22); V(at + 0x3C) = SOME(0, 1, 2, 3);
            V(at + 0x40) = SOME(1, 2, 3, 4, 5, 7, 13); V(at + 0x44) = below(4); V(at + 0x48) = below(4); V(at + 0x4C) = below(4);
            V(at + 0x50) = SOME(1, 1, 1, 5);
            V(0x0037B1A8) |= 0x800;
        } else {
            V(at) = SOME(0, 1) << 24; V(at + 4) = 1 + below(5); V(at + 8) = 1 + below(5); V(at + 0xC) = below(6); V(at + 0x10) = below(6); V(at + 0x14) = below(3);
            V(at + 0x18) = bits(small() * 8); V(at + 0x1C) = below(3); V(at + 0x20) = below(5); V(at + 0x24) = below(2) * 0x100; V(at + 0x28) = rnd() & 0xF0000000u; V(at + 0x2C) = below(30); V(at + 0x70) = below(4);
            V(0x0037B1A8) |= 1u << s;
        }
        return "stage states";
    }
    if (kind < 64) {
        static void (*const set[])(void) = {sub_0036CE70, sub_0036CEB0, sub_0036CEF0, sub_0036CF40, sub_0036CFB0, sub_0036CFF0, sub_0036D090, sub_0036D100,
            sub_0036D200, sub_0036D260, sub_0036D2B0, sub_0036D310, sub_0036D390, sub_0036DE50, sub_0036DEE0, sub_0036DF80, sub_0036DFF0, sub_0036E1A0, sub_0036E1F0, sub_0036D030};
        const uint32_t i = below(sizeof set / sizeof *set);
        CALL_(set[i], i == 3 ? SOME(0, 0x900, 0x901) : i == 4 ? SOME(0x900, 0x901) : below(3) ? below(3) : rnd());
        return "SetRenderState";
    }
    if (kind < 67) { CALL_(below(2) ? sub_0036DDC0 : sub_0036E120, SOME(0, 1, 1, 2)); return "depth test, antialiasing"; }
    if (kind < 70) {
        V(0x0037B520) = below(2); V(0x0037B524) = below(4); V(0x0037B528) = bits(small() * 10); V(0x0037B52C) = bits(below(5) ? small() * 90 : small() * 10);
        V(0x0037B530) = bits(small()); V(0x0037B54C) = below(3) == 0;
        V(0x0037B1A8) |= 0x2000;
        return "fog";
    }
    if (kind < 77) {
        /* as the title does it: a look at the texture's surface, the target, and the surface let go */
        uint32_t colour = below(4) ? call(sub_00378DB0, 2, (const uint32_t[]){targets[below(ntargets)], 0}) : 0;
        uint32_t depth = below(4) ? call(sub_00378DB0, 2, (const uint32_t[]){depths[below(ndepths)], 0}) : 0;
        CALL_(sub_0036A390, colour ? colour : below(2) ? D(0x1A14) : 0, depth);
        if (colour) CALL_(sub_0036BDB0, colour);
        if (depth) CALL_(sub_0036BDB0, depth);
        return "render target";
    }
    if (kind < 80) {
        const uint32_t v = 0x00903000;
        V(v) = below(64); V(v + 4) = below(64); V(v + 8) = below(5) ? 32 + below(640) : 0xFFFFFFFF - 700; V(v + 0xC) = 32 + below(480); V(v + 0x10) = bits(0); V(v + 0x14) = bits(1.0f - small() * 0.1f);
        CALL_(sub_0036A9D0, v);
        return "SetViewport";
    }
    if (kind < 82) {
        const uint32_t r = 0x00903100, n = below(3);
        for (int i = 0; i < 8; i++) V(r + i * 4) = below(100) + (i & 2 ? 200 : 0);
        CALL_(sub_0036B0C0, n, below(2), r);
        return "SetScissors";
    }
    if (kind < 85) {
        const uint32_t r = 0x00903200, n = below(3);
        for (int i = 0; i < 8; i++) V(r + i * 4) = below(300) + (i & 2 ? 200 : 0);
        CALL_(sub_0036B810, n, r, SOME(0xF0, 0xF1, 0xF3, 1, 3), rnd(), bits(below(3) ? 1.0f : small()), below(256));
        return "Clear";
    }
    if (kind < 87) { CALL_(sub_00375480, below(3) ? pixel[below(PIXELS)] : 0); return "SetPixelShader"; }
    if (kind < 90) {
        const uint32_t l = below(LISTS), n = V(list[l] + 0xC), fix = below(3) == 0 && !(l & 1) ? 0x00904000 : 0;
        if (fix) { V(fix + 4) = fix + 0x20; V(fix + 0xC) = 0; V(fix + 0x20) = 4; V(fix + 0x24) = 4; V(fix + 0x28) = rnd(); V(fix + 0x2C) = 0xFFFFFFFF; }
        CALL_(sub_00376AD0, list[l], fix);
        (void)n;
        return "RunPushBuffer";
    }
    if (kind < 92) {
        const uint32_t from = 0x00905000;
        for (int i = 0; i < 256; i++) V(from + i * 4) = rnd();
        CALL_(sub_003759E0, 5, 1 + below(6), from, 64 + below(4) * 16);
        return "DrawVerticesUP";
    }
    if (kind < 94) {
        uint32_t w = CALL_(sub_0036FF30, 20);
        V(w) = 0x41B20; V(w + 4) = rnd();
        CALL_(sub_0036FF50, w + 8);
        return "BeginPush, EndPush";
    }
    if (kind < 96) {
        CALL_(sub_00375EA0, 7);
        for (int i = 0; i < 3; i++) { CALL_(sub_00375DB0, 9, rnd(), rnd()); CALL_(sub_00375E50, 3, rnd()); CALL_(sub_00375DF0, 0xFFFFFFFF, rnd(), rnd(), rnd(), rnd()); }
        CALL0(sub_00375EE0);
        return "Begin, vertices, End";
    }
    if (kind == 96) {
        const uint32_t i = below(SHADERS);
        if (D(0x798) == shader[i]) return "nothing";
        CALL_(sub_0036EEF0, shader[i]);
        shader[i] = make_shader();
        return "another vertex shader in its place";
    }
    if (kind == 97) { CALL_(sub_0036ED90, SOME(0, 1, 0x10, 0x11)); V(0x0037B588) = below(6) == 0; V(0x0037B1A8) |= 0x800; return "constant mode, points"; }
    if (kind == 98) {
        const uint32_t from = 0x00906000;
        for (int i = 0; i < 16; i++) V(from + i * 4) = rnd();
        g_ecx = below(180); g_edx = from; CALL0(sub_0036EA00);
        g_ecx = below(180); g_edx = from; CALL0(sub_0036EA50);
        g_ecx = 0x00906100; CALL_(sub_0036CC00, 0x00906100, 0x00906110);
        return "constants by the library's own code, the view";
    }
    if (below(3)) {                                     /* the title records a list of its own */
        const uint32_t put = D(0), limit = D(4), flags = D(8);
        D(0) = LIST; D(4) = LIST + (1 << 20); D(8) |= 4;
        CALL_(sub_0036A9D0, 0x00379158);
        CALL_(sub_0036AC30, 1, texture[14]);
        V(0x0037B1A8) |= 0xFF3F0F & ~0xC0000000u;
        CALL_(sub_00375B50, 5, 13, 0x00B80000);
        CALL_(sub_0036F000, 0x142);
        printf("recorded %u words %016llx\n", (D(0) - LIST) / 4, (unsigned long long)mix(0, &V(LIST), D(0) - LIST));
        D(0) = put; D(4) = limit; D(8) = (D(8) & ~4u) | (flags & 4u);
        return "a list recorded";
    }
    g_esi = DEVICE;
    CALL0(sub_0036C840);
    if (below(4) == 0) D(8) |= 0x1000;                  /* a kick that was put off */
    (void)a;
    return "flip";
}
/* The library's globals and the title's things, without the ring's place, the matrix that d3d.inc puts off. */
static uint64_t memory(void)
{
    uint64_t h = 0;
    const uint32_t from = 0x0037A000, to = 0x0037E100;
    h = mix(h, &V(from), DEVICE - from);
    h = mix(h, &D(8), 0x980 - 8);
    h = mix(h, &D(0x9C0), to - DEVICE - 0x9C0);
    return mix(h, &V(OBJECTS), heap - OBJECTS);
}
int main(int argc, char **argv)
{
    const uint32_t steps = argc > 2 ? (uint32_t)atoi(argv[2]) : 1000, wanted = argc > 3 ? (uint32_t)atoi(argv[3]) : ~0u;
    FILE *image = fopen(getenv("TITLE_IMAGE"), "rb");
    uint32_t part[2];
    state = argc > 1 ? strtoull(argv[1], NULL, 0) * 7919 + 1 : 1;
    assert(sands_mem_offset && image);
    while (fread(part, 4, 2, image) == 2) if (part[1]) assert(fread(&V(part[0]), 1, part[1], image) == part[1]);
    setup();
    for (uint32_t i = 0; i <= steps; i++) {
        const uint32_t start = RING;
        const char *name = i ? step() : "setup";
        explain = i == wanted;
        if (explain) printf("explained: %s\n", name);
        packets(&V(start), (D(0) - start) / 4);
        printf("%u %s: %u events %016llx, now %016llx, memory %016llx\n", i, name, event_count, (unsigned long long)events,
               (unsigned long long)mix(0, &model, sizeof model), (unsigned long long)memory());
        if (explain) show();
        if (explain) for (uint32_t at = 0x0037A000; at < 0x0037E100; at += 4) if (V(at)) printf("   [%08X] %08X\n", at, V(at));
        D(0) = RING;
        slots = draws = 1;
#ifndef OLD
        g_sands_flips_done++;
        sands_records_mark(&g_sands_records, (uint32_t)g_sands_flips_done + 1, (uint32_t)g_sands_flips_done);
#endif
    }
    return 0;
}
