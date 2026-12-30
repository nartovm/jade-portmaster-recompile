/* Direct3D 8, the copy linked into the title, for this port.
 *
 * The title's library turns every call into commands for the Xbox's graphics
 * chip, in a ring of guest memory. Here another thread carries them out, so
 * the routines that draw and set state are written by hand: each keeps what
 * the library keeps for itself (its device, the table of render states, the
 * counts of references) and tells the executor what the chip would have been
 * told, as a token of that ring (nv2a_direct.h) with a record beside it
 * (records.h). What is made once and used again travels as a number (kept.h).
 *
 * Which fields, words and tokens those are was worked out by the reSOT
 * contributors: the routines of rePOP's source/xbox-retail/target_hooks.c (MIT
 * licence) that this file takes the place of. Addresses in the comments are of
 * the library's own code. A routine named _gen is the lifted original: it runs
 * while the title records a list of commands of its own, because those words
 * have to land in the list. */
#include "records.h"
#include "kept.h"
#include "pb_lost.h"

extern SandsRecords g_sands_records;                    /* nv2a_direct.inc */
extern const void *g_sands_records_writer;
extern _Thread_local char g_sands_records_mine;
extern volatile LONG g_sands_flips_done;
extern uint32_t sands_dma_resolve(uint32_t offset);     /* nv2a_pb_exec.c */
extern uint32_t nv2a_direct_prepare(uint32_t prim, uint32_t count, uint32_t indices_va);
extern long xbox_Nv2aKickTotal(void);
extern int xbox_Nv2aCaughtUp(void);

enum { D3D = 0x0037B650 };                              /* the library's one device */
#define VAR(va) (*(uint32_t *)sands_hook_ptr((uint32_t)(va)))
#define DEV(at) VAR(D3D + (at))
#define ARG(n) VAR(g_esp + 4u * (n))
#define DONE(n) (g_esp += 4u + 4u * (n))                /* ret 4n */

enum {
    PUT = 0, LIMIT = 4, FLAGS = 8, STAGE_KIND = 0xC, BASE_INDEX = 0x20, FENCE = 0x2C,
    STAGE_CONTROL = 0x774, PIXEL = 0x784, PIXEL_FINAL = 0x788, PIXEL_ADAPTS = 0x78C, PIXEL_STAGES = 0x790,
    VERTEX = 0x794, VERTEX_HANDLE = 0x798, VERTEX_SLOT = 0x79C,
    DEPTH_SCALE = 0x948, DEPTH_PITCH = 0x94C, SURFACE_W = 0x954, SURFACE_H = 0x958, SCALE_X = 0x95C, SCALE_Y = 0x960,
    INPUT = 0xB00, INPUTS = 0xB04, INPUT_STREAMS = 0xB08,
    VIEW_X = 0xEE0, VIEW_Y = 0xEE4, VIEW_W = 0xEE8, VIEW_H = 0xEEC, VIEW_NEAR = 0xEF0, VIEW_FAR = 0xEF4,
    OFFSET_X = 0xEF8, OFFSET_Y = 0xEFC, TEXTURE = 0xF88,
    TARGET = 0x1A04, DEPTH = 0x1A08, FORMAT = 0x1A0C, SWAP = 0x1A10, BACK = 0x1A14, BACK_REAL = 0x1A18
};
#define DIRTY VAR(0x0037B1A8)                           /* what the next draw has to send first */
enum {                                                  /* render states the routines here ask about */
    FOG_ON = 0x0037B520, FOG_TABLE = 0x0037B524, FOG_START = 0x0037B528, FOG_END = 0x0037B52C, FOG_DENSITY = 0x0037B530,
    LIGHTING = 0x0037B548, SPECULAR = 0x0037B54C, POINT_SPRITE = 0x0037B588, DEPTH_TEST = 0x0037B5EC,
    FACTOR = 0x0037B600, MULTISAMPLE = 0x0037B610, FORMAT_BITS = 0x003791F0
};

static uint32_t d3d_byte(uint32_t va) { return *(uint8_t *)sands_hook_ptr(va); }
static float d3d_float(uint32_t va) { float f; memcpy(&f, &VAR(va), 4); return f; }
static uint32_t d3d_bits(float f) { uint32_t b; memcpy(&b, &f, 4); return b; }
/* cvttss2si (0x00371630) of what the FPU stores as a float. */
static uint32_t d3d_int(double v)
{
    float f = (float)v;
    return f < 2147483648.0f && f >= -2147483648.0f ? (uint32_t)(int32_t)f : 0x80000000u;
}
/* Calls a routine of the library: its arguments, last first, and a return address. */
#define PUSH(v) (g_esp -= 4, VAR(g_esp) = (uint32_t)(v))
#define CALL(fn, ret) (PUSH(ret), fn())

typedef uint32_t D3dWords __attribute__((vector_size(16), aligned(4), may_alias));
static inline void d3d_copy(uint32_t *to, const uint32_t *from, uint32_t n)
{
    for (; n >= 4; n -= 4, to += 4, from += 4) *(D3dWords *)to = *(const D3dWords *)from;
    for (; n; n--) *to++ = *from++;
}

/* -- The ring and the records -- */
extern void sub_003703F0(void);
extern void sub_00370400(void);
extern void sub_00370080(void);
extern void sub_0036FF60(void);

static int s_d3d_on = -1;
static __attribute__((noinline)) int d3d_first(void)
{
    if (VAR(0x0037B648) != D3D) return 0;               /* no device yet */
    return s_d3d_on = nv2a_direct_mode() > 0;
}
/* 1: the library's own routine has to do it. */
static inline __attribute__((always_inline)) int d3d_off(void)
{
    int on = s_d3d_on;
    if (__builtin_expect(on < 0, 0)) on = d3d_first();
    return __builtin_expect(!on || (DEV(FLAGS) & 4u), 0);
}
static __attribute__((noinline)) void d3d_make_room(void) { CALL(sub_003703F0, 0x0036CF04); }
/* Where the next words go. Past the limit there is still room for 0x200 bytes. */
static inline __attribute__((always_inline)) uint32_t *d3d_words(void)
{
    if (__builtin_expect(DEV(PUT) >= DEV(LIMIT), 0)) d3d_make_room();
    return &VAR(DEV(PUT));
}
static inline __attribute__((always_inline)) void d3d_say(uint32_t method, uint32_t value)
{
    uint32_t *w = d3d_words();
    w[0] = 0x00040000u | method;
    w[1] = value;
    DEV(PUT) += 8;
}
/* A record that the token of the next d3d_say names. Only the thread that
 * flips writes into the ring of records; any other takes a slot. */
static __attribute__((noinline)) uint32_t *d3d_record(uint32_t words, uint32_t *token)
{
    uint32_t *to;
    if (g_sands_records_writer == &g_sands_records_mine &&
        (to = sands_records_take(&g_sands_records, 0, words, &g_sands_flips_done, token))) return to;
    while (!(to = nv2a_direct_up_begin(0, words, token))) Sleep(1);
    return to;
}
static int d3d_mine(void) { return g_sands_records_writer == &g_sands_records_mine; }
/* What a draw does around its words (0x00375B70..0x00375D9C): a kick that the
 * library puts off until they are written leaves a fence behind them. */
static __attribute__((noinline)) void d3d_draw_slowly(uint32_t method, uint32_t token)
{
    uint32_t flags, *w;
    DEV(FLAGS) |= 0x800u;
    PUSH(2); CALL(sub_00370400, 0x00375B83);
    w = &VAR(g_eax);
    w[0] = 0x00040000u | method; w[1] = token;
    DEV(PUT) = g_eax + 8;
    flags = DEV(FLAGS);
    DEV(FLAGS) = flags & 0xFFFFE7FFu;
    if (flags & 0x1000u) { PUSH(1); CALL(sub_00370080, 0x00375DA1); }
}
static void d3d_draw(uint32_t method, uint32_t token)
{
    uint32_t put = DEV(PUT), *w;
    if (__builtin_expect(put + 8 >= DEV(LIMIT) + 0x200u || (DEV(FLAGS) & 0x1800u), 0)) { d3d_draw_slowly(method, token); return; }
    w = &VAR(put);
    w[0] = 0x00040000u | method; w[1] = token;
    DEV(PUT) = put + 8;
}

/* Executor, at GET_REPORT. D3D installs the page before it publishes PUT
 * and keeps it until device teardown. Recorded Xbox packets have no VA. */
uint32_t sands_d3d_report(uint32_t param)
{
    if (!(param & 0x80000000u)) param = sands_dma_resolve(param & 0xFFFFFFu);
    return sands_pb_report(param, &DEV(0x7D4));
}

/* -- Things the title holds: textures, buffers, surfaces --
 *
 * The first word counts those who hold a thing: the title in the low half, the
 * device in steps of 0x80000. A look at a render target makes a header of 24
 * bytes and drops it again, some forty times a frame, and the Xbox's heap took
 * half a millisecond for that. Dropped headers wait here for the next one. */
enum { HEADERS = 32 };
static uint32_t s_header[HEADERS], s_headers;
extern void sub_00015110(void);
extern void sub_0036BC50_gen(void);
static __attribute__((noinline)) void d3d_destroy(uint32_t thing)       /* 0x0036BC50 */
{
    if ((VAR(thing) & 0x80070000u) == 0x00050000u && !VAR(0x0037A584) && s_headers < HEADERS && d3d_mine()) {
        s_header[s_headers++] = thing;
        return;
    }
    PUSH(thing); CALL(sub_0036BC50_gen, 0x0036BC50);
}
void sub_0036BC50(void) { uint32_t thing = ARG(1); d3d_destroy(thing); DONE(1); }
static void d3d_know(uint32_t thing)                                    /* 0x0036BD70, for the title */
{
    uint32_t common = VAR(thing);
    if (!(common & 0xFFFFu) && (common & 0x70000u) == 0x50000u && VAR(thing + 0x14)) d3d_know(VAR(thing + 0x14));
    VAR(thing)++;
}
extern void sub_00376920_gen(void);
void sub_00376920(void)                                 /* a surface's header(format, size, whose, data), ret 0x10 */
{
    uint32_t s, whose = ARG(3);
    if (!s_headers || !d3d_mine()) { sub_00376920_gen(); return; }
    s = s_header[--s_headers];
    VAR(s) = 0x01050001u;
    VAR(s + 4) = ARG(4) & 0x0FFFFFFFu;
    VAR(s + 8) = 0;
    VAR(s + 0xC) = ARG(1);
    VAR(s + 0x10) = ARG(2);
    VAR(s + 0x14) = whose;
    d3d_know(whose);
    g_eax = s;
    DONE(4);
}
/* The device lets go of a texture or a buffer it was using until now. */
static inline void d3d_drop(uint32_t thing)
{
    uint32_t common = VAR(thing) + 0xFFF80000u;
    VAR(thing + 8) = DEV(FENCE);
    VAR(thing) = common;
    if (!(common & 0x0078FFFFu)) d3d_destroy(thing);
}
static void d3d_hold_surface(uint32_t s)                /* 0x0036BD30 */
{
    uint32_t common = VAR(s);
    if (!(common & 0x780000u) && (common & 0x70000u) == 0x50000u && VAR(s + 0x14)) VAR(VAR(s + 0x14)) += 0x80000u;
    VAR(s) += 0x80000u;
}
static void d3d_drop_surface(uint32_t s)                /* 0x0036BEC0, with the fence of 0x0036A3C5 */
{
    uint32_t common = VAR(s), whose = VAR(s + 0x14);
    VAR((whose ? whose : s) + 8) = DEV(FENCE);
    if ((common & 0x780000u) == 0x80000u) {
        if ((common & 0x70000u) == 0x50000u && whose) {
            uint32_t left = VAR(whose) + 0xFFF80000u;
            VAR(whose) = left;
            if (!(left & 0x0078FFFFu)) d3d_destroy(whose);
        }
        if (!(VAR(s) & 0xFFFFu)) { d3d_destroy(s); return; }
    }
    VAR(s) += 0xFFF80000u;
}

/* -- The view -- */
extern void sub_0036CC00_gen(void);
/* 0x0036CC00: where the vertex programs' unit cube lies on the surface. The
 * FPU keeps doubles unless the title asks for less. */
static void d3d_view(float offset[4], float scale[4])
{
    double x = (double)DEV(VIEW_X), y = (double)DEV(VIEW_Y), w = (double)DEV(VIEW_W), h = (double)DEV(VIEW_H);
    float sx = d3d_float(D3D + SCALE_X), sy = d3d_float(D3D + SCALE_Y), half = d3d_float(0x00429354), less = d3d_float(0x004293C4);
    float near = d3d_float(D3D + VIEW_NEAR), far = d3d_float(D3D + VIEW_FAR), deep = d3d_float(D3D + DEPTH_SCALE);
    double ox = x * sx + d3d_float(D3D + OFFSET_X), oy = y * sy + d3d_float(D3D + OFFSET_Y);
    float sw = (float)(w * sx * half), sh = (float)(h * sy * less);
    if ((DEV(FLAGS) & 0x8000u) && VAR(MULTISAMPLE)) { ox = ox - half; oy = oy - half; }
    scale[0] = sw; scale[1] = sh; scale[2] = (float)(((double)far - near) * deep); scale[3] = 0;
    offset[0] = (float)(sw + ox); offset[1] = (float)((-sh) + oy); offset[2] = near * deep; offset[3] = 0;
}
void sub_0036CC00(void)                                 /* GetViewportOffsetAndScale(offset, scale), ret 8 */
{
    float offset[4], scale[4];
    if (!(g_fp_control_word & 0x300u)) { sub_0036CC00_gen(); return; }
    d3d_view(offset, scale);
    memcpy(&VAR(ARG(1)), offset, 16);
    memcpy(&VAR(ARG(2)), scale, 16);
    g_eax = ARG(2);
    g_ecx = 0;
    g_edx = d3d_bits(scale[2]);
    DONE(2);
}
/* 0x0036D740. 0x0394 has no consumer; its depth values stay at device +0x1C08..0x1C14. */
static void d3d_viewport(void)
{
    uint32_t kept = DEV(0x1C18), token, *to, program = VAR(DEV(VERTEX) + 4) & 0x12u;
    float offset[4] = {0, 0, 0, 0}, scale[4] = {0, 0, 0, 0};

    if (!(kept & (program ? 2u : 1u))) {
        const uint32_t at = program ? 0x1C10 : 0x1C08;
        if (VAR(DEPTH_TEST) == 2) {
            DEV(at) = d3d_bits((float)((double)d3d_float(D3D + 0x944) * d3d_float(D3D + 0x93C) * d3d_float(D3D + DEPTH_SCALE)));
            DEV(at + 4) = DEV(DEPTH_SCALE);
        } else if (program) {
            DEV(at) = 0;
            DEV(at + 4) = DEV(DEPTH_SCALE);
        } else {
            DEV(at) = d3d_bits((float)((double)d3d_float(D3D + VIEW_NEAR) * d3d_float(D3D + DEPTH_SCALE)));
            DEV(at + 4) = d3d_bits((float)((double)d3d_float(D3D + VIEW_FAR) * d3d_float(D3D + DEPTH_SCALE)));
        }
    }
    if (program) {
        if (DEV(FLAGS) & 0x200u) return;
        if (g_fp_control_word & 0x300u) d3d_view(offset, scale);
        else {
            uint32_t at = g_esp -= 0x20;
            PUSH(at + 0x10); PUSH(at); CALL(sub_0036CC00_gen, 0x0036D768);
            memcpy(offset, &VAR(at), 16); memcpy(scale, &VAR(at + 0x10), 16);
            g_esp = at + 0x20;
        }
    } else {
        double x = (double)DEV(VIEW_X) * d3d_float(D3D + SCALE_X) + d3d_float(D3D + OFFSET_X);
        double y = (double)DEV(VIEW_Y) * d3d_float(D3D + SCALE_Y) + d3d_float(D3D + OFFSET_Y);
        if ((DEV(FLAGS) & 0x8000u) && VAR(MULTISAMPLE)) { x -= d3d_float(0x00429354); y -= d3d_float(0x00429354); }
        offset[0] = (float)x; offset[1] = (float)y;
    }
    to = d3d_record(9, &token);
    to[0] = program != 0;
    memcpy(to + 1, offset, 16);
    memcpy(to + 5, scale, 16);
    d3d_say(NV097_RESOT_DIRECT_VIEWPORT, token);
}
extern void sub_0036D740_gen(void);
void sub_0036D740(void)                                 /* ecx device, edx the ring held open; returns the ring */
{
    if (d3d_off()) { sub_0036D740_gen(); return; }
    DEV(PUT) = g_edx;
    d3d_viewport();
    g_eax = DEV(PUT);
    DONE(0);
}
/* 0x0036CD30: the fixed pipeline's matrix from the title's projection and the
 * viewport, device +0x980. Only the lighting step of that pipeline reads it
 * (0x00374E90), and that sends nothing here: worked out when a list of the
 * title's own asks for it. */
extern void sub_0036CD30(void);
static int s_matrix_late;
static void d3d_matrix(void) { s_matrix_late = 1; DIRTY |= 0x200u; }

static void d3d_clip(uint32_t horizontal, uint32_t vertical)
{
    uint32_t token, *to = d3d_record(2, &token);
    to[0] = horizontal; to[1] = vertical;
    d3d_say(NV097_RESOT_DIRECT_CLIP, token);
}
static void d3d_clip_view(void)                         /* 0x0036B0FC..0x0036B1A8: no rectangles */
{
    double sx = d3d_float(D3D + SCALE_X), sy = d3d_float(D3D + SCALE_Y), half = d3d_float(0x00429354);
    uint32_t x = d3d_int((double)DEV(VIEW_X) * sx + half), y = d3d_int((double)DEV(VIEW_Y) * sy + half);
    uint32_t w = d3d_int((double)DEV(VIEW_W) * sx + half), h = d3d_int((double)DEV(VIEW_H) * sy + half);
    d3d_clip(w << 16 | x, h << 16 | y);
}
/* SetScissors(count, exclusive, rectangles), ret 0xC: the chip's window clip has no
 * consumer, only the surface clip. */
extern void sub_0036B0C0_gen(void);
void sub_0036B0C0(void)
{
    uint32_t count = ARG(1), exclusive = ARG(2), rects = ARG(3);
    if (d3d_off()) { sub_0036B0C0_gen(); return; }
    if (!count) d3d_clip_view();
    else if (count == 1 && !exclusive) {
        double sx = d3d_float(D3D + SCALE_X), sy = d3d_float(D3D + SCALE_Y), half = d3d_float(0x00429354);
        uint32_t x = d3d_int((double)(int32_t)VAR(rects) * sx + half), y = d3d_int((double)(int32_t)VAR(rects + 4) * sy + half);
        uint32_t w = d3d_int((double)(int32_t)VAR(rects + 8) * sx + half) - x;
        uint32_t h = d3d_int((double)(int32_t)VAR(rects + 12) * sy + half) - y;
        d3d_clip(w << 16 | x, h << 16 | y);
    } else d3d_clip(DEV(SURFACE_W) << 16, DEV(SURFACE_H) << 16);
    d3d_copy(&DEV(0x1B80), &VAR(rects), count * 4);
    DEV(0x1C00) = count;
    DEV(0x1C04) = exclusive;
    DONE(3);
}
static uint32_t surface_width(uint32_t s)
{
    uint32_t size = VAR(s + 0x10);
    return size ? (size & 0xFFFu) + 1 : 1u << (VAR(s + 0xC) >> 20 & 0xF);
}
static uint32_t surface_height(uint32_t s)
{
    uint32_t size = VAR(s + 0x10);
    return size ? (size >> 12 & 0xFFFu) + 1 : 1u << (VAR(s + 0xC) >> 24 & 0xF);
}
/* 0x0036A9D0, SetViewport: 0 keeps the one there is. */
static void d3d_set_viewport(uint32_t view)
{
    if (view) {
        uint32_t target = DEV(TARGET) == DEV(BACK) ? DEV(BACK_REAL) : DEV(TARGET);
        uint32_t x = VAR(view), y = VAR(view + 4), right = x + VAR(view + 8), bottom = y + VAR(view + 0xC), limit;
        const uint32_t w = surface_width(target), h = surface_height(target);
        const double sx = d3d_float(D3D + SCALE_X), sy = d3d_float(D3D + SCALE_Y), half = d3d_float(0x00429354);
        if (right >= w) right = w;
        if (bottom >= h) bottom = h;
        limit = DEV(SURFACE_W);
        if (d3d_int((double)right * sx + half) > limit) right = d3d_int((double)limit / sx);
        limit = DEV(SURFACE_H);
        if (d3d_int((double)bottom * sy + half) > limit) bottom = d3d_int((double)limit / sy);
        DEV(VIEW_X) = x; DEV(VIEW_Y) = y; DEV(VIEW_W) = right - x; DEV(VIEW_H) = bottom - y;
        DEV(VIEW_NEAR) = VAR(view + 0x10); DEV(VIEW_FAR) = VAR(view + 0x14);
        DIRTY |= 0x100u;
    }
    d3d_clip_view();
    DEV(0x1C00) = 0; DEV(0x1C04) = 0;
    d3d_matrix();
    d3d_viewport();
}
extern void sub_0036A9D0_gen(void);
void sub_0036A9D0(void)
{
    uint32_t view = ARG(1);
    if (d3d_off()) { sub_0036A9D0_gen(); return; }
    d3d_set_viewport(view);
    DONE(1);
}

/* -- Render targets -- */
static void d3d_fixed_program(void);
/* 0x0036DA60: the surface's scale, after the target or its antialiasing changed.
 * 0x0380 and 0x1D7C have no consumer. */
static void d3d_scale(uint32_t view)
{
    const uint32_t target = DEV(TARGET);
    uint32_t antialias, width, height, format = DEV(FORMAT);
    const double half = d3d_float(0x00429354);
    double sx = 1.0, sy = d3d_float(0x00429344), smallest;

    if (target == DEV(BACK)) {
        const uint32_t from = DEV(BACK_REAL);
        uint32_t limit;
        antialias = VAR(0x0037B618);
        sx = d3d_float(D3D + 0x96C);
        sy = d3d_float(D3D + 0x970);
        width = d3d_int((double)surface_width(from) * sx + half);
        height = d3d_int((double)surface_height(from) * sy + half);
        limit = surface_width(target);
        if (width >= limit) width = limit;
        limit = surface_height(target);
        if (height >= limit) height = limit;
    } else {
        antialias = VAR(0x0037B61C);
        width = surface_width(target);
        height = surface_height(target);
    }
    DEV(FLAGS) &= 0xFFFF7FFFu;
    if (antialias && !(format & 0x200u)) {
        sx *= half;
        DEV(FLAGS) |= 0x8000u;
        width = (width + 1) >> 1;
        if (antialias == 2) {
            sy *= half;
            height = (height + 1) >> 1;
            format |= 0x2000u;
        } else format |= 0x1000u;
    }
    DEV(SCALE_Y) = d3d_bits((float)sy);
    DEV(SCALE_X) = d3d_bits((float)sx);
    DEV(SURFACE_W) = width;
    DEV(SURFACE_H) = height;
    smallest = sx < sy ? sx : sy;
    d3d_say(NV097_RESOT_DIRECT_FORMAT, format);
    if (d3d_bits((float)smallest) != DEV(0x964)) {
        DEV(0x964) = d3d_bits((float)smallest);
        DEV(0x968) = VAR(0x00379378 + d3d_int(smallest + smallest + half) * 4);
        DIRTY |= 0x10Fu;
    }
    if (VAR(DEV(VERTEX) + 4) & 2u) d3d_fixed_program();
    d3d_set_viewport(view);
}
extern void sub_0036DA60_gen(void);
void sub_0036DA60(void)                                 /* ecx device, edx the view */
{
    uint32_t view = g_edx;
    if (d3d_off()) { sub_0036DA60_gen(); return; }
    d3d_scale(view);
    DONE(0);
}
static uint32_t surface_pitch(uint32_t s)               /* 0x0036A1D0 */
{
    uint32_t size = VAR(s + 0x10), format = VAR(s + 0xC) >> 8 & 0xFF, width;
    if (size) return ((size >> 24) + 1) << 6;
    width = 1u << (VAR(s + 0xC) >> 20 & 0xF);
    if (format == 0xC) return width * 2;
    if (format == 0xE || format == 0xF) return width * 4;
    return (d3d_byte(FORMAT_BITS + format) & 0x3Cu) * width >> 3;
}
/* 0x00371810: what the chip is told about the two surfaces' formats. The tables
 * are the library's, of the places its code jumps to. */
static uint32_t surface_format(uint32_t colour, uint32_t depth)
{
    static const uint8_t code[10] = {1, 3, 8, 4, 3, 8, 9, 0xA, 1, 4};
    const uint32_t word = VAR(colour + 0xC), kind = d3d_byte(0x003718F5 + (word >> 8 & 0xFF));
    uint32_t format = kind < 10 ? code[kind] : 0;
    if (kind < 4) format |= ((word & 0xF00000u) | 0x2000u) >> 4 | (word & 0xF000000u);
    else format |= 0x100u;
    if (depth) {
        const uint32_t at = (VAR(depth + 0xC) >> 8 & 0xFF) - 0x2A;
        return at > 7 ? format : format | (d3d_byte(0x0037191C + at) ? 0x10u : 0x20u);
    }
    return format | ((d3d_byte(FORMAT_BITS + (word >> 8 & 0xFF)) & 0x3Cu) == 0x20u ? 0x20u : 0x10u);
}
static void d3d_dither(uint32_t on)                     /* 0x0036D100: 0x0110 and NOP have no consumer */
{
    const uint32_t bits = d3d_byte(FORMAT_BITS + (VAR(DEV(TARGET) + 0xC) >> 8 & 0xFF)) & 0x3Cu;
    if ((bits == 0x20u ? on : 0u) != (DEV(FLAGS) & 1u)) DEV(FLAGS) ^= 1u;
    VAR(0x0037B62C) = on;
}
/* The render target (colour, depth), ret 8; no colour keeps the one there is. The order of
 * the library (0x0036A3B4..0x0036A5F5); the words that nothing reads are left out. */
extern void sub_0036A390_gen(void);
void sub_0036A390(void)
{
    static const uint32_t deepest[4] = {0x4B7FFFFF, 0x7149F2CA, 0x477FFF00, 0x43FFF800};   /* 0x00371930 */
    uint32_t colour = ARG(1), depth = ARG(2), old, token, *to;

    if (d3d_off()) { sub_0036A390_gen(); return; }
    old = DEV(TARGET);
    if (!colour) colour = old;
    d3d_hold_surface(colour);
    if (old) d3d_drop_surface(old);
    old = DEV(DEPTH);
    DEV(TARGET) = colour;
    if (old) d3d_drop_surface(old);
    DEV(DEPTH) = depth;
    if (depth) {
        d3d_hold_surface(depth);
        DEV(DEPTH_SCALE) = deepest[((VAR(depth + 0xC) >> 8) - 0x2A) & 3];
        DEV(DEPTH_PITCH) = surface_pitch(depth);
    }
    to = d3d_record(4, &token);
    to[0] = DEV(DEPTH_PITCH) << 16 | (surface_pitch(colour) & 0xFFFFu);
    to[1] = VAR(colour + 4);
    to[2] = depth ? VAR(depth + 4) : 0;
    to[3] = VAR(DEPTH_TEST) && DEV(DEPTH);
    d3d_say(NV097_RESOT_DIRECT_SURFACE, token);
    if ((DEV(FLAGS) & 0x100u) && colour == DEV(BACK)) {
        DEV(FLAGS) &= 0xFFFFFEFFu;
        d3d_say(0x0130, 0);                             /* FLIP_STALL, put off by the last flip */
    }
    DEV(FORMAT) = surface_format(colour, depth);
    d3d_scale(0x00379158);                              /* the whole surface */
    d3d_dither(VAR(0x0037B62C));
    DONE(2);
}
/* sub_00371550(resource, how), ret 8, a lock's address: 0x1710 has no consumer. */
extern void sub_00371550_gen(void);
extern void sub_003704F0(void);
void sub_00371550(void)
{
    uint32_t resource = ARG(1), how = ARG(2);
    if (d3d_off()) { sub_00371550_gen(); return; }
    if (!(how & 0xA0u)) { PUSH(resource); CALL(sub_003704F0, 0x0037158E); }
    g_eax = VAR(resource + 4) | 0x80000000u;
    DONE(2);
}
/* Clear(count, rectangles, what, colour, z, stencil), ret 0x18. The two tables of
 * jumps (0x0036BBB0, 0x0036BBD8) tell the formats apart, as in the library. */
extern void sub_0036B810_gen(void);
void sub_0036B810(void)
{
    uint32_t count = ARG(1), rects = ARG(2), what = ARG(3), colour = ARG(4), zbits = ARG(5), stencil = ARG(6);
    uint32_t depth = DEV(DEPTH), format, restore = 0, z = 0;
    int32_t left, top, right, bottom;

    if (d3d_off()) { sub_0036B810_gen(); return; }
    format = VAR(DEV(TARGET) + 0xC) >> 8 & 0xFF;
    if (d3d_byte(FORMAT_BITS + format) & 1u) {
        restore = surface_format(DEV(TARGET), depth);
        d3d_say(NV097_RESOT_DIRECT_FORMAT, (restore & 0xFFFFFDFFu) | 0x100u);
    }
    if ((what & 0xF0u) && format - 3 <= 0x19) {
        const uint32_t to = VAR(0x0036BBB0 + d3d_byte(0x0036BBBC + format - 3) * 4);
        if (to == 0x0036B89E) colour = (((colour >> 3 & 0x1F0000u) | (colour & 0xFC00u)) >> 2 | (colour & 0xF8u)) >> 3;
        else if (to == 0x0036B8BB) colour = (((colour >> 3 & 0x1F0000u) | (colour & 0xF800u)) >> 3 | (colour & 0xF8u)) >> 3;
    }
    if (!depth && !(what &= 0xFFFFFFFCu)) { DONE(6); return; }
    if (what & 1u) {
        const uint32_t to = VAR(0x0036BBD8 + (d3d_byte(depth + 0xD) - 0x2A) * 4);
        float v;
        memcpy(&v, &zbits, 4);
        if (to == 0x0036B90D) {
            const int32_t n = (int32_t)d3d_int((double)v * d3d_float(0x00429508));
            z = n < 0 ? 0 : n > 0xFFFF ? 0xFFFFu : (uint32_t)n;
        } else if (to == 0x0036B93F) {
            const int32_t n = (int32_t)d3d_int((double)v * d3d_float(0x00418A78));
            z = (n < 0 ? 0 : n > 0xFFFFFF ? 0xFFFFFFu : (uint32_t)n) << 8;
        } else if ((to == 0x0036B971 || to == 0x0036B9A9) && zbits != VAR(0x00429350)) {
            uint32_t words[2];
            double wide;
            memcpy(&wide, &VAR(to == 0x0036B971 ? 0x00418A70 : 0x00418A68), 8);
            wide *= (double)v;
            memcpy(words, &wide, 8);
            z = to == 0x0036B971 ? ((words[1] >> 8) - 0x8000u) & 0xFFFFu : ((words[1] + 0xF8000000u) & 0xFFFFFFF0u) << 4;
        }
    }
    left = (int32_t)DEV(VIEW_X); top = (int32_t)DEV(VIEW_Y);
    right = left + (int32_t)DEV(VIEW_W); bottom = top + (int32_t)DEV(VIEW_H);
    for (uint32_t i = 0; i < (count ? count : 1u); i++) {
        const double sx = d3d_float(D3D + SCALE_X), sy = d3d_float(D3D + SCALE_Y), half = d3d_float(0x00429354);
        int32_t at[4] = {left, top, right, bottom};
        uint32_t token, *to;
        if (count) memcpy(at, &VAR(rects + i * 16), 16);
        if (at[0] < left) at[0] = left;
        if (at[1] < top) at[1] = top;
        if (at[2] > right) at[2] = right;
        if (at[3] > bottom) at[3] = bottom;
        if (at[0] >= at[2] || at[1] >= at[3]) continue;
        to = d3d_record(5, &token);
        to[0] = ((d3d_int(at[2] * sx + half) << 16) - 0x10000u) | d3d_int(at[0] * sx + half);
        to[1] = ((d3d_int(at[3] * sy + half) << 16) - 0x10000u) | d3d_int(at[1] * sy + half);
        to[2] = z | stencil;
        to[3] = colour;
        to[4] = what;
        d3d_say(NV097_RESOT_DIRECT_CLEAR, token);
    }
    if (restore) d3d_say(NV097_RESOT_DIRECT_FORMAT, restore);
    DONE(6);
}
/* sub_0036D990, ret: pokes the chip's microcode through the clear registers; nothing models it. */
extern void sub_0036D990_gen(void);
void sub_0036D990(void)
{
    if (d3d_off()) { sub_0036D990_gen(); return; }
    DEV(0x2428) = (DEV(0x2428) & 0xFFFFFFF7u) | (VAR(0x0037B644) ? 8u : 0u);
    DEV(0x242C) = (DEV(0x242C) & 0xE7EFFFFFu) | (VAR(0x0037B63C) ? 0x100000u : 0u) | (VAR(0x0037B640) ? 0x8000000u : 0u);
    DONE(0);
}

/* -- Render states -- the value goes into the library's table; what the chip was
 * told is sent only if the executor has a use for it. */
#define STATE(address, method, body) \
    extern void sub_##address##_gen(void); \
    void sub_##address(void) \
    { \
        const uint32_t v = ARG(1); \
        if (d3d_off()) { sub_##address##_gen(); return; } \
        body \
        DONE(1); \
    }
STATE(0036CE70, 0320, VAR(0x0037B60C) = v;)
STATE(0036CEB0, 1E6C, VAR(0x0037B620) = v;)
STATE(0036CEF0, 02A8, d3d_say(NV097_RESOT_DIRECT_FOG_COLOR, (v >> 16 & 0xFFu) | (v & 0xFFu) << 16 | (v & 0xFF00FF00u)); VAR(0x0037B5D8) = v;)
static void d3d_cull(uint32_t v)
{
    d3d_say(NV097_RESOT_DIRECT_CULL, v ? (0x404u + (v != VAR(0x0037B5F8))) << 16 | 1u : 0u);
    VAR(0x0037B5FC) = v;
}
STATE(0036CF40, 0308, d3d_cull(v);)
STATE(0036CFB0, 03A0, d3d_say(NV097_RESOT_DIRECT_FRONT, v); VAR(0x0037B5F8) = v; d3d_cull(VAR(0x0037B5FC));)
STATE(0036CFF0, 03A4, DIRTY |= 0x200u; VAR(0x0037B5E8) = v;)
STATE(0036D090, 0380, VAR(0x0037B624) = v;)
STATE(0036D100, 0110, d3d_dither(v);)
STATE(0036D200, 17BC, VAR(0x0037B608) = v;)
STATE(0036D260, 038C, VAR(0x0037B5DC) = v;)
STATE(0036D2B0, 038C, VAR(0x0037B5E0) = v;)
STATE(0036D310, 17C4, if (v) DIRTY |= 0x9000u; VAR(0x0037B5E4) = v;)
STATE(0036D390, 0328, DIRTY |= 0x200u; VAR(0x0037B5D4) = v;)
STATE(0036DE50, 1D84, VAR(0x0037B5F0) = v;)
STATE(0036DEE0, 1D84, VAR(0x0037B5F4) = v;)
STATE(0036DF80, 1D84, VAR(0x0037B634) = v;)
STATE(0036DFF0, 1D84, VAR(0x0037B638) = v;)
STATE(0036E1A0, 1D7C, VAR(0x0037B614) = v;)
STATE(0036E1F0, 1D7C, VAR(0x0037B628) = v;)
STATE(0036E120, 1D7C, VAR(MULTISAMPLE) = v; d3d_fixed_program(); d3d_viewport();)
STATE(0036DDC0, 030C,
    uint32_t old = VAR(DEPTH_TEST);
    d3d_say(NV097_RESOT_DIRECT_DEPTH_TEST, v && DEV(DEPTH));
    VAR(DEPTH_TEST) = v;
    if (old == 2 || v == 2) { d3d_matrix(); d3d_fixed_program(); d3d_viewport(); })
STATE(0036D030, 0A60, if (!DEV(PIXEL)) d3d_say(NV097_RESOT_DIRECT_FACTOR, v); VAR(FACTOR) = v;)

/* -- Textures and colours -- */
static inline uint32_t d3d_texture_words(uint32_t *w, uint32_t stage, uint32_t texture, uint32_t format)
{
    uint32_t n = 0;
    w[n++] = 0x00081B00u + stage * 0x40;                /* its memory and format */
    w[n++] = VAR(texture + 4);
    w[n++] = format;
    if (VAR(texture + 0x10)) {                          /* an image in rows: their length, its size */
        const uint32_t size = VAR(texture + 0x10);
        w[n++] = 0x00041B10u + stage * 0x40;
        w[n++] = ((size >> 24) + 1) << 22;
        w[n++] = 0x00041B1Cu + stage * 0x40;
        w[n++] = ((size & 0xFFFu) + 1) << 16 | ((size >> 12 & 0xFFFu) + 1);
    }
    return n;
}
extern void sub_0036AC30_gen(void);
void sub_0036AC30(void)                                 /* SetTexture(stage, texture), ret 8 */
{
    uint32_t stage = ARG(1), texture = ARG(2), old, format, kind, *w, n;

    if (d3d_off()) { sub_0036AC30_gen(); return; }
    old = DEV(TEXTURE + stage * 4);
    if (old) d3d_drop(old);
    DEV(TEXTURE + stage * 4) = texture;
    if (!texture) {
        d3d_say(0x1B0C + stage * 0x40, 0);              /* the stage off */
        DEV(STAGE_KIND + stage * 4) = 0x80000000u;
        DIRTY |= 0x4800u;
        DONE(2);
        return;
    }
    VAR(texture) += 0x80000u;
    format = VAR(texture + 0xC);
    w = d3d_words();
    n = d3d_texture_words(w, stage, texture, format);
    kind = format & 0x20F4u;
    if (DEV(STAGE_KIND + stage * 4) != kind) {
        if (kind & 0x2000u) {
            kind &= 0xFFFFDFFFu;
            if ((format & 0xFF00u) >= 0x2A00u && (format & 0xFF00u) <= 0x3100u) kind |= 0x40000000u;
        }
        DEV(STAGE_KIND + stage * 4) = kind;
        DIRTY |= 0x4000u;
        if (!old) {
            w[n++] = 0x00041B0Cu + stage * 0x40;
            w[n++] = DEV(STAGE_CONTROL + stage * 4);
            DIRTY |= 0x800u;
        }
    }
    DEV(PUT) += n * 4;
    DONE(2);
}
/* 0x00373FC0: address, control and filter of the stages marked in `dirty`, from their
 * blocks of the state table. */
static void d3d_textures(uint32_t dirty)
{
    for (uint32_t i = 0; i < 4; i++) {
        const uint32_t *s = &VAR(0x0037B1B0 + i * 0x80);
        uint32_t control, filter, mag, min, extra = 0x2000, bias, token, *to;
        if (!(dirty >> i & 1)) continue;
        control = s[7] << 26 | s[11] | s[9] | 0x3FFC0u;
        if (DEV(TEXTURE + i * 4)) control |= 0x40000000u;
        mag = s[4]; min = s[3];
        if (mag >= 3 || min >= 3) {
            if (mag <= 3 && min <= 3) {
                if (!s[8]) mag = min = 1;
                else { control |= (s[8] - 1) << 4; mag = min = 2; }
            } else {
                if (mag == 5 || min == 5) extra = 0x4000;
                extra |= 0x70000u;
                mag = 2; min = 4;
            }
        }
        DEV(STAGE_CONTROL + i * 4) = control | 0x40000000u;
        bias = d3d_int(((double)d3d_float(0x0037B1B0 + i * 0x80 + 0x18) + d3d_float(D3D + 0x968)) * d3d_float(0x00429368) + d3d_float(0x00429354));
        if ((int32_t)bias < -4096) bias = 0xFFFFF000u;
        else if ((int32_t)bias > 0xFFF) bias = 0xFFFu;
        filter = (bias & 0x1FFFu) | VAR(0x00379408 + (s[5] + mag * 3) * 4) | min << 24 | (s[12] >= 0x19 ? 0xC0000000u : s[10]) | extra;
        to = d3d_record(4, &token);
        to[0] = i;
        to[1] = (s[2] << 8 | s[1]) << 8 | VAR(0x0037B538 + (s[28] & 0xFFFFu) * 4) | s[0];
        to[2] = control;
        to[3] = filter;
        d3d_say(NV097_RESOT_DIRECT_TEXTURE, token);
    }
}
/* 0x00373C40, the kind of each stage. Without a pixel program its texture tells. */
static uint32_t stage_kind(uint32_t mode, uint32_t op)
{
    if ((int32_t)mode < 0) return 0;
    if (op == 0x19) return 6;
    if (op == 0x1A) return 7;
    if (mode & 4u) return 3;
    return (mode & 0x40000000u) || (mode & 0xF0u) == 0x30u ? 2 : 1;
}
static uint32_t program_kind(uint32_t kind, uint32_t mode)      /* 0x00373DBA..0x00373E2E */
{
    if ((int32_t)mode < 0 && kind != 4 && kind != 5 && kind != 0xA && kind != 0x11) return 0;
    if (kind >= 1 && kind <= 3) return mode & 4u ? 3 : (mode & 0x40000000u) || (mode & 0xF0u) == 0x30u ? 2 : 1;
    if (kind == 0xD || kind == 0xE) return mode & 4u ? 0xEu : 0xDu;
    return kind;
}
static void d3d_stages(void)
{
    uint32_t stages = DEV(PIXEL_STAGES);
    if (!DEV(PIXEL)) {
        stages = stage_kind(DEV(STAGE_KIND), 0);
        for (uint32_t i = 1; i < 4; i++) stages |= stage_kind(DEV(STAGE_KIND + i * 4), VAR(0x0037B160 + i * 0x80)) << i * 5;
    } else if (DEV(PIXEL_ADAPTS)) {
        uint32_t adapted = 0;
        for (uint32_t i = 0; i < 4; i++) adapted |= program_kind(stages >> i * 5 & 0x1Fu, DEV(STAGE_KIND + i * 4)) << i * 5;
        stages = adapted;
    }
    d3d_say(NV097_RESOT_DIRECT_STAGES, stages);
}
/* 0x00378720: the fixed colour stages as combiners. The library compiles them anew
 * for every draw that changed anything, 1.3 KB of tables of jumps. What comes out
 * depends on nine small words of each stage in use, on which stages have a texture
 * and on whether points are sprites; every answer is remembered with those, and
 * travels as a number. */
extern void sub_00378720_gen(void);
typedef struct { uint64_t stage[4]; uint32_t others, flags, id, unused; } D3dColours;
static __attribute__((noinline)) uint32_t d3d_new_colours(uint32_t dirty, D3dColours *memo, const uint64_t stage[4], uint32_t others)
{
    uint32_t words[SANDS_COLOUR_WORDS], at, id = SANDS_KEPT_NONE;
    const uint32_t *w;
    long kicks;
    PUSH(0x400); CALL(sub_00370400, 0x00378720);        /* room, so that no kick comes between */
    at = (uint32_t)((uint8_t *)d3d_words() - (uint8_t *)sands_hook_ptr(0));
    kicks = xbox_Nv2aKickTotal();
    PUSH(dirty); PUSH(D3D); CALL(sub_00378720_gen, 0x00378720);
    dirty = g_eax;
    w = &VAR(at);
    if (w[0] == 0x00041E60 && w[2] == 0x00200AC0 && w[0xB] == 0x00201E40 && w[0x14] == 0x00200260 && w[0x1D] == 0x00200AA0 &&
        xbox_Nv2aKickTotal() == kicks) {
        d3d_copy(words, w + 3, 8);                      /* colour in, alpha in, colour out, alpha out, control */
        d3d_copy(words + 8, w + 0x15, 8);
        d3d_copy(words + 16, w + 0xC, 8);
        d3d_copy(words + 24, w + 0x1E, 8);
        words[32] = w[1];
        id = sands_keep_colour(&g_sands_kept, words);
    }
    if (id == SANDS_KEPT_NONE) return dirty;            /* the words stay in the ring, as the chip had them */
    DEV(PUT) = at;
    d3d_say(NV097_RESOT_DIRECT_FIXED_COMBINER, SANDS_KEPT_TOKEN | id);
    if (memo) {
        memcpy(memo->stage, stage, sizeof memo->stage);
        memo->others = others; memo->flags = DEV(FLAGS) & 0x10040u; memo->id = id;
    }
    return dirty;
}
static uint32_t d3d_colours(uint32_t dirty)             /* returns what is dirty now */
{
    static D3dColours memos[128];
    const uint32_t first = VAR(POINT_SPRITE) ? 3 : 0, was = DEV(FLAGS);
    uint32_t others = 0x100u | first, wide = 0;
    uint64_t stage[4] = {0, 0, 0, 0}, h;
    D3dColours *m;
    for (uint32_t i = 0; i < 4; i++) others |= (DEV(TEXTURE + i * 4) != 0) << (i + 4);
    for (uint32_t i = first; i < 4; i++) {
        const uint32_t *t = &VAR(0x0037B1E0 + i * 0x80);        /* op, three arguments; op, three; result */
        if (i > first && t[0] == 1) break;                      /* off, and all after it */
        wide |= ((t[0] | t[4]) & ~0x1Fu) | ((t[1] | t[2] | t[3] | t[5] | t[6] | t[7]) & ~0x7Fu) | (t[8] & ~7u);
        stage[i] = 1ull << 63 | (uint64_t)t[8] << 52 | (uint64_t)(t[4] | t[5] << 5 | t[6] << 12 | t[7] << 19) << 26 |
                   (t[0] | t[1] << 5 | t[2] << 12 | t[3] << 19);
    }
    h = (stage[0] ^ stage[1] * 3 ^ stage[2] * 5 ^ stage[3] * 7 ^ (uint64_t)others << 40) * 0x9E3779B97F4A7C15ull;
    m = &memos[h >> 57];
    if (wide || m->others != others || ((m->stage[0] ^ stage[0]) | (m->stage[1] ^ stage[1]) | (m->stage[2] ^ stage[2]) | (m->stage[3] ^ stage[3])))
        return d3d_new_colours(dirty, wide ? NULL : m, stage, others);
    DEV(FLAGS) = (was & 0xFFFEFFBFu) | m->flags;
    d3d_say(NV097_RESOT_DIRECT_FIXED_COMBINER, SANDS_KEPT_TOKEN | m->id);
    return (was | m->flags) & 0x10000u ? dirty | 0x400Fu : dirty;
}
/* 0x0036D6D0, bump mapping's words: from the stages' blocks, or from the pixel program's own. */
static void d3d_bump(void)
{
    uint32_t token, *to = d3d_record(18, &token), from = 0x0037B208 + (DEV(PIXEL) ? 0x80 : 0);
    for (uint32_t i = 0; i < 3; i++) d3d_copy(to + i * 6, &VAR(from + i * 0x80), 6);
    d3d_say(NV097_RESOT_DIRECT_BUMP, token);
}
/* SetPixelShader(program), ret 4: 0x1E74 and 0x1E78 have no consumer. */
extern void sub_00375480_gen(void);
void sub_00375480(void)
{
    uint32_t program = ARG(1), old, object, final, token, *to;

    if (d3d_off()) { sub_00375480_gen(); return; }
    old = DEV(PIXEL);
    DEV(PIXEL) = program;
    if (!program) {
        DIRTY |= DEV(PIXEL_FINAL) ? 0x6800u : 0x4800u;
        d3d_say(NV097_RESOT_DIRECT_FACTOR, VAR(FACTOR));
        d3d_bump();
        DONE(1);
        return;
    }
    object = VAR(program + 8);
    final = VAR(object + 0x24) | VAR(object + 0x20);
    DIRTY |= !final && DEV(PIXEL_FINAL) ? 0x6000u : 0x4000u;
    DEV(PIXEL_FINAL) = final;
    DEV(PIXEL_ADAPTS) = VAR(object + 0xEC) & 0x100u;
    DEV(PIXEL_STAGES) = VAR(object + 0xD8);
    if (!(DEV(FLAGS) & 0x10u)) {
        d3d_copy(&VAR(0x0037B3B0), &VAR(object), 0x39);
        VAR(0x0037B5D0) = VAR(object + 0xD8);
    }
    if (!old) d3d_bump();
    to = d3d_record(0x3A, &token);
    to[0] = final != 0;
    d3d_copy(to + 1, &VAR(object), 0x39);
    d3d_say(NV097_RESOT_DIRECT_COMBINER, token);
    DONE(1);
}
/* 0x003741B0, fog. 0x02A0 and 0x09C8 have no consumer. */
static void d3d_fog(void)
{
    const uint32_t on = VAR(FOG_ON);
    uint32_t token, *to, mode = 0x2601;
    float f0 = 1.0f, f1 = 1.0f;

    d3d_fixed_program();
    if (on) {
        const uint32_t table = VAR(FOG_TABLE);
        const double start = d3d_float(FOG_START), end = d3d_float(FOG_END), density = d3d_float(FOG_DENSITY);
        if (table == 3) {
            const double one = d3d_float(0x00429344), k = start == end ? d3d_float(0x0037A338) : one / (end - start);
            f0 = (float)(end * k + one);
            f1 = (float)-k;
        } else if (table) {
            f0 = 1.5f;                                  /* 0x00374268 */
            f1 = (float)(density * d3d_float(table == 1 ? 0x00418A88 : 0x00418A84));
            mode = table == 1 ? 0x800u : 0x801u;
        }
    }
    to = d3d_record(4, &token);
    to[0] = on != 0; to[1] = mode; to[2] = d3d_bits(f0); to[3] = d3d_bits(f1);
    d3d_say(NV097_RESOT_DIRECT_FOG, token);
    if (!DEV(PIXEL) || !DEV(PIXEL_FINAL))               /* the last combiner mixes the fog in */
        d3d_say(NV097_RESOT_DIRECT_FINAL, (on ? 0x130C0300u : 0xCu) + (VAR(SPECULAR) ? on ? 0x20000u : 2u : 0u));
}

/* -- Vertex programs -- */
extern void sub_0036E460(void);
extern void sub_0036E320(void);
static SandsObjects s_objects;
SandsKept g_sands_kept;
/* The number of the program inside an object of the title. The object holds words of
 * the ring: packets of up to 32 words for the chip's program memory. */
static __attribute__((noinline)) uint32_t d3d_new_program(uint32_t object)
{
    uint32_t words[SANDS_PROGRAM_WORDS], n = 0, id = SANDS_KEPT_NONE, count = VAR(object + 0xC), at = 0;
    const uint32_t *body = &VAR(object + 0x114);
    while (at < count) {
        const uint32_t part = body[at] >> 18 & 0x7FFu;
        if ((body[at] & 0xE0001FFFu) != 0x0B00u || !part || at + 1 + part > count || n + part > SANDS_PROGRAM_WORDS) break;
        d3d_copy(words + n, body + at + 1, part);
        n += part; at += 1 + part;
    }
    if (at == count) id = sands_keep_program(&g_sands_kept, words, n);
    sands_object_add(&s_objects, object, id);
    return id;
}
static uint32_t d3d_program(uint32_t object)
{
    const uint32_t *id = sands_object_find(&s_objects, object);
    return id ? *id : d3d_new_program(object);
}
extern void sub_0036EEF0_gen(void);
void sub_0036EEF0(void)                                 /* DeleteVertexShader(handle), ret 4 */
{
    uint32_t object = ARG(1) - 1;
    if (VAR(object) == 1) sands_object_forget(&s_objects, object);      /* its last holder: the memory goes back */
    sub_0036EEF0_gen();
}
static void d3d_load(uint32_t slot, uint32_t from, uint32_t count)      /* a program by its words */
{
    uint32_t token, *to = d3d_record(count + 1, &token);
    to[0] = slot;
    d3d_copy(to + 1, &VAR(from), count);
    d3d_say(NV097_RESOT_DIRECT_PROGRAM, token);
}
extern void sub_0036EC90_gen(void);
void sub_0036EC90(void)                                 /* LoadVertexShader(handle, slot), ret 8 */
{
    uint32_t object = ARG(1) - 1, slot = ARG(2), id;
    if (d3d_off() || (id = d3d_program(object)) == SANDS_KEPT_NONE) { sub_0036EC90_gen(); return; }
    if (!(DEV(FLAGS) & 0x10u)) { PUSH(slot); PUSH(object); CALL(sub_0036E460, 0x0036ECB1); }
    {
        const SandsProgram *p = g_sands_kept.program[id];
        uint32_t token, *to = d3d_record(p->words + 1, &token);
        to[0] = slot;
        d3d_copy(to + 1, p->program, p->words);
        d3d_say(NV097_RESOT_DIRECT_PROGRAM, token);
    }
    DONE(2);
}
extern void sub_0036EEB0_gen(void);
void sub_0036EEB0(void)                                 /* sub_0036EEB0(words, count), ret 8 */
{
    if (d3d_off() || !ARG(2)) { sub_0036EEB0_gen(); return; }
    d3d_load(0, ARG(1), ARG(2));
    DONE(2);
}
/* The device takes up the program of an object. */
static void d3d_select(uint32_t object)
{
    const uint32_t change = VAR(DEV(VERTEX) + 4) ^ VAR(object + 4);
    DEV(VERTEX) = object;
    DEV(VERTEX_HANDLE) = object + 1;
    DIRTY |= 0x70u;
    if (change & 0x13u) {
        DIRTY |= 0x1000u;
        d3d_viewport();
        d3d_say(NV097_RESOT_DIRECT_MODE, 0x80000000u | 6u << 8 | (VAR(object + 4) & 1u));
    }
}
extern void sub_0036ECF0_gen(void);
void sub_0036ECF0(void)                                 /* SelectVertexShader(handle, slot), ret 8 */
{
    uint32_t handle = ARG(1), slot = ARG(2);
    if (d3d_off()) { sub_0036ECF0_gen(); return; }
    if (handle) d3d_select(handle - 1);
    d3d_say(NV097_RESOT_DIRECT_START, slot);
    DEV(VERTEX_SLOT) = slot;
    DONE(2);
}
/* SetVertexShader(handle), ret 4. 0x194C..0x1960 have no consumer. */
extern void sub_0036F000_gen(void);
void sub_0036F000(void)
{
    uint32_t handle = ARG(1), was, program, object, flags, id;

    if (d3d_off()) { sub_0036F000_gen(); return; }
    was = VAR(DEV(VERTEX) + 4);
    program = VAR(DEV(VERTEX) + 0x10);
    if (handle & 1u) {
        object = handle - 1;
        if (VAR(object + 4) & 0x10u) {                  /* it has a program */
            if ((id = d3d_program(object)) == SANDS_KEPT_NONE) {
                PUSH(0); PUSH(handle); CALL(sub_0036EC90, 0x0036F037);
                PUSH(0); PUSH(handle); CALL(sub_0036ECF0, 0x0036F03E);
            } else {
                if (!(DEV(FLAGS) & 0x10u)) { PUSH(0); PUSH(object); CALL(sub_0036E460, 0x0036ECB1); }
                d3d_say(NV097_RESOT_DIRECT_START, SANDS_KEPT_START | id);
                d3d_select(object);
                DEV(VERTEX_SLOT) = 0;
            }
            DONE(1);
            return;
        }
    } else {                                            /* a code of vertex fields: the library's own object */
        object = 0x0037DCC8;
        PUSH(handle); PUSH(object); CALL(sub_0036E320, 0x0036F052);
    }
    DIRTY |= 0x70u;
    if (program != VAR(object + 0x10)) DIRTY |= 0x400u;
    if (was != VAR(object + 4)) DIRTY |= 0x1600u;
    DEV(VERTEX) = object;
    DEV(VERTEX_HANDLE) = handle;
    DEV(VERTEX_SLOT) = 0;
    flags = VAR(object + 4);
    if (flags & 2u) {
        d3d_viewport();
        d3d_say(NV097_RESOT_DIRECT_START, 0);
        d3d_say(NV097_RESOT_DIRECT_MODE, 0x80000000u | 6u << 8);
        d3d_fixed_program();
    } else if ((flags ^ was) & 0x12u) {
        d3d_say(NV097_RESOT_DIRECT_MODE, 4u << 8);
        d3d_viewport();
    }
    DONE(1);
}
/* 0x0036EF10: vertices already in screen space go through a small program of the
 * library's, chosen by the kind of fog. */
static __attribute__((noinline)) void d3d_fixed_load(void)
{
    uint32_t table, words, token, *to;
    double z, k;
    if (!VAR(FOG_TABLE)) { table = 0x00379620; words = 0x30; }
    else if (DEV(FLAGS) & 2u) { table = 0x00379570; words = 0x2C; }
    else { table = 0x003794B0; words = 0x30; }
    z = VAR(DEPTH_TEST) == 2 ? (double)d3d_float(D3D + DEPTH_SCALE) * d3d_float(D3D + 0x944) : d3d_float(0x00429344);
    k = (DEV(FLAGS) & 0x8000u) && VAR(MULTISAMPLE) ? d3d_float(0x00429354) : d3d_float(0x00429350);
    to = d3d_record(9, &token);
    to[0] = 0;
    to[1] = DEV(SCALE_X);
    to[2] = DEV(SCALE_Y);
    to[3] = DEV(DEPTH_SCALE);
    to[4] = d3d_bits((float)z);
    to[5] = d3d_bits((float)(d3d_float(D3D + OFFSET_X) - k));
    to[6] = d3d_bits((float)(d3d_float(D3D + OFFSET_Y) - k));
    to[7] = 0;
    to[8] = 0;
    d3d_say(NV097_RESOT_DIRECT_CONSTANTS, token);
    d3d_load(0, table, words);
}
static void d3d_fixed_program(void) { if (VAR(DEV(VERTEX) + 4) & 2u) d3d_fixed_load(); }
extern void sub_0036EF10_gen(void);
void sub_0036EF10(void)                                 /* ecx device */
{
    if (d3d_off()) { sub_0036EF10_gen(); return; }
    d3d_fixed_program();
    DONE(0);
}
/* SetVertexShaderConstant(ecx first register, edx words, count), ret 4. */
extern void sub_0036EB00_gen(void);
void sub_0036EB00(void)
{
    uint32_t first = g_ecx, from = g_edx, count = ARG(1), token, *to;
    if (d3d_off() || !count) { sub_0036EB00_gen(); return; }
    to = d3d_record(count + 1, &token);
    to[0] = first;
    d3d_copy(to + 1, &VAR(from), count);
    d3d_say(NV097_RESOT_DIRECT_CONSTANTS, token);
    DONE(1);
}
/* SetShaderConstantMode(mode), ret 4: only the constants from register 0x3C on have a
 * consumer, not the matrices nor 0x09D0 and 0x0A50. */
extern void sub_0036ED90_gen(void);
void sub_0036ED90(void)
{
    uint32_t mode = ARG(1), token, *to;
    if (d3d_off()) { sub_0036ED90_gen(); return; }
    DEV(FLAGS) = mode & 0x10u ? DEV(FLAGS) | 0x200u : DEV(FLAGS) & 0xFFFFFDFFu;
    mode &= 0xFFFFFFEFu;
    DEV(0x1928) = mode;
    if (!mode) {
        DIRTY |= 0x1600u;
        to = d3d_record(13, &token);
        to[0] = 0x3C;
        d3d_copy(to + 1, &VAR(0x00379480), 12);
        d3d_say(NV097_RESOT_DIRECT_CONSTANTS, token);
    }
    DONE(1);
}

/* -- Where the vertices are --
 *
 * The vertex input: a table of sixteen fields (stream, offset, format) and up to
 * sixteen streams (buffer, stride, offset). The executor gets its own description
 * of the fields, ready: address, type, size and stride of each. */
static inline void d3d_input_words(const uint32_t *fields, uint32_t count, uint32_t table)
{
    uint32_t token, *to;
    to = d3d_record(64, &token);
    if (count == 1) {
        const uint32_t base = VAR(VAR(table) + 4) + VAR(table + 8), at = sands_dma_resolve(base);
        const D3dWords add = {at, 0, 0, VAR(table + 4) & 0xFFu};
        for (uint32_t i = 0; i < 16; i++) {
            const uint32_t *f = fields + i * 4;
            const uint32_t format = f[2];
            /* Every field names stream 0 here, also those that are not there. */
            *(D3dWords *)(to + i * 4) = (D3dWords){f[1], format & 0xF, format >> 4 & 0xF, 0} + add;
        }
    } else for (uint32_t i = 0; i < 16; i++) {
        const uint32_t *f = fields + i * 4, stream = table + f[0] * 12, format = (VAR(stream + 4) << 8) + f[2];
        to[i * 4] = sands_dma_resolve(f[1] + VAR(VAR(stream) + 4) + VAR(stream + 8));
        to[i * 4 + 1] = format & 0xF;
        to[i * 4 + 2] = format >> 4 & 0xF;
        to[i * 4 + 3] = format >> 8 & 0xFF;
    }
    d3d_say(NV097_RESOT_DIRECT_VERTEX_STATE, SANDS_KEPT_TOKEN | token);
}
static void d3d_input(const uint32_t *fields, uint32_t handle, uint32_t count, uint32_t table)
{
    for (uint32_t i = 0; i < count; i++) VAR(VAR(table + i * 12)) += 0x80000u;
    for (uint32_t i = 0; i < DEV(INPUTS); i++) d3d_drop(DEV(INPUT_STREAMS + i * 12));
    DIRTY = (DIRTY & 0xFFFFFF8Fu) | 0x40000000u;
    DEV(INPUT) = handle;
    DEV(INPUTS) = count;
    d3d_copy(&DEV(INPUT_STREAMS), &VAR(table), count * 3);
    d3d_input_words(fields, count, table);
}
static void d3d_no_input(void)                          /* 0x0036F184: back to the program's own table */
{
    DIRTY = (DIRTY & 0xBFFFFFFFu) | 0x70u;
    for (uint32_t i = 0; i < DEV(INPUTS); i++) d3d_drop(DEV(INPUT_STREAMS + i * 12));
    DEV(INPUTS) = 0;
}
extern void sub_0036F170_gen(void);
void sub_0036F170(void)                                 /* vertex input (handle, count, streams), ret 0xC */
{
    uint32_t handle = ARG(1);
    if (d3d_off()) { sub_0036F170_gen(); return; }
    if (handle) d3d_input(&VAR(handle + 0x13), handle, ARG(2), ARG(3));
    else d3d_no_input();
    DONE(3);
}
extern void sub_0036EC50_gen(void);
void sub_0036EC50(void)                                 /* the same with the table of fields itself, ret 0xC */
{
    uint32_t from = ARG(1);
    if (d3d_off()) { sub_0036EC50_gen(); return; }
    if (from) {
        const uint32_t *fields = &VAR(from);
        d3d_copy(&VAR(0x0037DBC4), fields, 0x40);       /* an object of the library's holds it */
        d3d_input(fields, 0x0037DBB1, ARG(2), ARG(3));
    } else d3d_no_input();
    DONE(3);
}

/* -- Before a draw --
 *
 * 0x00375090: what changed since the last one. 0x00373AD0, 0x00374390 and 0x00374E90
 * tell the chip's fixed pipeline things that nothing reads here. */
extern void sub_00373A30(void);
static void d3d_light(uint32_t dirty)                   /* 0x00374B40: one value of its own is kept */
{
    if ((dirty & 0x1000u) && !(VAR(DEV(VERTEX) + 4) & 0x12u) && VAR(LIGHTING) && (DEV(0x1928) & 0xFFFFFFEFu) != 1u) {
        CALL(sub_00373A30, 0x00374BED);
        DEV(0x7D0) = g_eax;
    }
}
static void d3d_state(void)
{
    uint32_t dirty = DIRTY;
    if ((dirty & 0x800u) && !DEV(PIXEL)) dirty = d3d_colours(dirty);
    if (dirty & 0x4000u) d3d_stages();
    if (dirty & 0xFu) d3d_textures(dirty);
    if (dirty & 0x2000u) d3d_fog();
    if (dirty & 0xFF1000u) d3d_light(dirty);
    DIRTY = dirty & 0xC0000070u;
}
/* 0x00375110. Without an input of the title's own (0x40000000) the fields are those of
 * the vertex program's object, the buffers those of SetStreamSource. */
static void d3d_flush(uint32_t base)
{
    uint32_t dirty = DIRTY, shader, map, *to, token;
    DIRTY = dirty & 0xFFFFFFAFu;
    if (dirty & 0x3FFFFF8Fu) d3d_state();
    if ((dirty & 0x40000000u) || (!(dirty & 0x40u) && DEV(BASE_INDEX) == base)) return;
    DEV(BASE_INDEX) = base;
    shader = DEV(VERTEX);
    map = 0x0042C8A0 + (VAR(shader + 4) & 0x10u);
    to = d3d_record(34, &token);
    to[0] = (dirty & 0x10u) != 0;
    to[17] = 0;
    for (uint32_t i = 0; i < 16; i++) {
        const uint32_t *f = &VAR(shader + 0x14 + d3d_byte(map + i) * 16), stream = 0x0037DAF0 + f[0] * 12;
        to[1 + i] = (VAR(stream) << 8) + f[2];
        if (f[2] != 2 && VAR(stream + 8)) {
            to[17] |= 1u << i;
            to[18 + i] = VAR(stream) * base + VAR(VAR(stream + 8) + 4) + f[1] + VAR(stream + 4);
        }
    }
    d3d_say(NV097_RESOT_DIRECT_VERTEX_STATE, token);
}
extern void sub_00375110_gen(void);
void sub_00375110(void)                                 /* ecx device; (base index), ret 4 */
{
    uint32_t base = ARG(1);
    if (d3d_off()) { sub_00375110_gen(); return; }
    d3d_flush(base);
    DONE(1);
}
/* 0x003752B0: the fields of vertices given by a pointer, and the walk through them that
 * DrawVerticesUP copies by: at device +0xBC8 the words of a vertex, +0xBCC its first,
 * +0xBD0 the way back, +0xBD4 pairs of words to take and bytes to skip, +0xC54 how many. */
static void d3d_flush_inline(void)
{
    uint32_t dirty = DIRTY, shader, map, *to, token, pairs = 0, words = 0, end = 0, first = 0;
    if (dirty & 0x3FFFFF8Fu) { d3d_state(); dirty = DIRTY; }
    if (!(dirty & 0x20u)) return;
    DIRTY = (dirty & 0xFFFFFFDFu) | 0x50u;
    shader = DEV(VERTEX);
    map = 0x0042C8A0 + (VAR(shader + 4) & 0x10u);
    to = d3d_record(34, &token);
    to[0] = 1;
    to[17] = 0;
    for (uint32_t i = 0; i < 16; i++) {
        const uint32_t *f = &VAR(shader + 0x14 + d3d_byte(map + i) * 16), format = f[2];
        to[1 + i] = format;
        if (format != 2) {
            const uint32_t at = f[1];
            const uint32_t n = (d3d_byte(0x00379434 + (format >> 4 & 0xF)) * d3d_byte(0x0037942C + (format & 0xF)) + 3) >> 2;
            if (!pairs) {
                first = at;
                DEV(0xBD4) = n;
                pairs = 1;
            } else if (at == end) DEV(0xBCC + pairs * 8) += n;
            else {
                DEV(0xBD0 + pairs * 8) = at - end;
                DEV(0xBD4 + pairs * 8) = n;
                pairs++;
            }
            words += n;
            end = at + n * 4;
        }
    }
    DEV(0xBC8) = words;
    DEV(0xC54) = pairs;
    DEV(0xBCC) = first;
    DEV(0xBD0) = first - end;
    d3d_say(NV097_RESOT_DIRECT_VERTEX_STATE, token);
}
extern void sub_003752B0_gen(void);
void sub_003752B0(void)                                 /* ecx device */
{
    if (d3d_off()) { sub_003752B0_gen(); return; }
    d3d_flush_inline();
    DONE(0);
}
/* The steps of 0x00375090, for the lifted routine that calls them while the title records. */
extern void sub_00373AD0_gen(void), sub_00373C40_gen(void), sub_00373FC0_gen(void), sub_003741B0_gen(void);
extern void sub_00374390_gen(void), sub_00374B40_gen(void), sub_00374E90_gen(void);
void sub_00373AD0(void) { if (d3d_off()) { sub_00373AD0_gen(); return; } DONE(1); }
void sub_00373C40(void) { if (d3d_off()) { sub_00373C40_gen(); return; } d3d_stages(); DONE(1); }
void sub_00373FC0(void) { if (d3d_off()) { sub_00373FC0_gen(); return; } d3d_textures(ARG(2)); DONE(2); }
void sub_003741B0(void) { if (d3d_off()) { sub_003741B0_gen(); return; } d3d_fog(); DONE(1); }
void sub_00374390(void) { if (d3d_off()) { sub_00374390_gen(); return; } DONE(1); }
void sub_00374B40(void) { if (d3d_off()) { sub_00374B40_gen(); return; } d3d_light(ARG(2)); DONE(2); }
void sub_00374E90(void)
{
    if (!d3d_off()) { DONE(2); return; }
    if (s_matrix_late) {                                /* its matrix was put off (d3d_matrix) */
        uint32_t dirty = DIRTY;
        s_matrix_late = 0;
        CALL(sub_0036CD30, 0x00374E90);
        DIRTY = dirty;
    }
    sub_00374E90_gen();
}
void sub_00378720(void)
{
    uint32_t dirty = ARG(2);
    if (d3d_off()) { sub_00378720_gen(); return; }
    g_eax = DEV(PIXEL) ? dirty : d3d_colours(dirty);
    DONE(2);
}

/* -- Draws -- */
extern void sub_00375B50_gen(void);
void sub_00375B50(void)                                 /* DrawIndexedVertices(kind, count, indices), ret 0xC */
{
    uint32_t token;
    if (d3d_off() || !(token = nv2a_direct_prepare(ARG(1), ARG(2), ARG(3)))) { sub_00375B50_gen(); return; }
    d3d_flush(DEV(0x1C));
    d3d_draw(NV097_RESOT_DIRECT_RUN, token);
    DONE(3);
}
extern void sub_003759E0_gen(void);
void sub_003759E0(void)                                 /* DrawVerticesUP(kind, count, data, stride), ret 0x10 */
{
    uint32_t kind = ARG(1), count = ARG(2), data = ARG(3), stride = ARG(4), pairs, from, token, *to;

    if (d3d_off()) { sub_003759E0_gen(); return; }
    d3d_flush_inline();
    /* A refusal here lets the library flush again: it works out the same. */
    if (!(to = nv2a_direct_up_begin(kind, count * DEV(0xBC8), &token))) { sub_003759E0_gen(); return; }
    pairs = DEV(0xC54);
    from = DEV(0xBCC) + data;
    DEV(0xBD4 + pairs * 8 - 4) = DEV(0xBD0) + stride;
    for (uint32_t v = 0; v < count; v++)
        for (uint32_t p = 0; p < pairs; p++) {
            const uint32_t words = DEV(0xBD4 + p * 8);
            d3d_copy(to, &VAR(from), words);
            to += words;
            from += words * 4 + DEV(0xBD8 + p * 8);
        }
    d3d_draw(NV097_RESOT_DIRECT_UP, token);
    DONE(4);
}
/* BeginPush(words), ret 4: the state first, then room for words of the title's own. */
extern void sub_0036FF30_gen(void);
void sub_0036FF30(void)
{
    uint32_t words = ARG(1) + 1;
    if (d3d_off()) { sub_0036FF30_gen(); return; }
    d3d_flush(0);
    if (DEV(PUT) + words * 4 < DEV(LIMIT) + 0x200u) g_eax = DEV(PUT);
    else { PUSH(words); CALL(sub_00370400, 0x0036FF46); }
    DONE(1);
}
/* RunPushBuffer(buffer, fixups), ret 8: a list of commands the title recorded.
 *
 * One flagged in its first word the library copies into the ring whole
 * (0x00376D40): about two thirds of all draws of a heavy room. The executor
 * keeps the list, taken apart, for as long as its words stay the same
 * (nv2a_direct_pushbuffer), and a token names it.
 *
 * Another is run where it lies: a jump into it and one back, with a fence in
 * case the title changes it. Here its fixups are applied as 0x00376A30 does and
 * its words copied behind a token, so that it may be changed again at once; the
 * library's notes are those of its idle branch (0x00376BA8..0x00376D36). */
extern void sub_00376AD0_gen(void);
static int d3d_only_methods(const uint32_t *w, uint32_t n)
{
    for (uint32_t at = 0; at < n; ) {
        const uint32_t head = w[at], count = head >> 18 & 0x7FFu;
        if ((head & 0x00030003u) || ((head & 0xE0000000u) && (head & 0xE0000000u) != 0x40000000u) || at + 1 + count > n) return 0;
        at += 1 + count;
    }
    return 1;
}
static void d3d_wait_for_all(void)
{
    g_ecx = D3D;
    CALL(sub_0036FF60, 0x00376AD0);
    while (!xbox_Nv2aCaughtUp()) Sleep(0);
}
void sub_00376AD0(void)
{
    static int in_place;                                /* a list run where it lies may still be read */
    uint32_t buffer = ARG(1), fixup = ARG(2), data, bytes, token, *to;

    if (d3d_off()) { sub_00376AD0_gen(); return; }
    if ((int32_t)VAR(buffer) < 0) {
        if (!(token = nv2a_direct_pushbuffer(VAR(buffer + 4), (VAR(buffer + 0xC) - 4) >> 2))) { sub_00376AD0_gen(); return; }
        d3d_flush(0);
        d3d_say(NV097_RESOT_DIRECT_PUSHBUFFER, token);
        DONE(2);
        return;
    }
    d3d_flush(0);
    if (in_place) { d3d_wait_for_all(); in_place = 0; }
    data = VAR(buffer + 4);
    bytes = VAR(buffer + 0xC) - 4;
    if (fixup)
        for (uint32_t part = VAR(fixup + 4) + VAR(fixup + 0xC), size; (size = VAR(part)) != 0xFFFFFFFFu; part += 8 + size)
            memcpy(&VAR(data + VAR(part + 4)), &VAR(part + 8), size);
    if (bytes < 4 || !d3d_only_methods(&VAR(data), bytes / 4) || !(to = nv2a_direct_up_begin(0, bytes / 4, &token))) {
        d3d_wait_for_all();
        sub_00376AD0_gen();
        in_place = 1;
        return;
    }
    memcpy(to, &VAR(data), bytes & ~3u);
    d3d_say(NV097_RESOT_DIRECT_PACKETS, token);
    VAR(buffer + 0x14) = DEV(0x54);
    DEV(0x3C) += bytes;
    if (DEV(0x3C) > VAR(0x0037DDE0)) { PUSH(0); CALL(sub_00370080, 0x00376CCE); }
    VAR(buffer + 8) = DEV(FENCE);
    if (fixup) VAR(fixup + 8) = DEV(FENCE);
    DONE(2);
}
/* Vertices one by one: Begin, SetVertexData.., End. */
static void d3d_vertex(uint32_t method, const uint32_t *v, uint32_t n)
{
    uint32_t token, *to = d3d_record(n + 1, &token);
    to[0] = method;
    for (uint32_t i = 0; i < n; i++) to[1 + i] = v[i];
    d3d_say(NV097_RESOT_DIRECT_IMMEDIATE, token);
}
extern void sub_00375EA0_gen(void), sub_00375DB0_gen(void), sub_00375DF0_gen(void), sub_00375E50_gen(void), sub_00375EE0_gen(void);
void sub_00375EA0(void)                                 /* Begin(kind), ret 4 */
{
    if (d3d_off()) { sub_00375EA0_gen(); return; }
    d3d_state();
    d3d_say(NV097_RESOT_DIRECT_BEGIN, ARG(1));
    DEV(FLAGS) |= 0x800u;
    DONE(1);
}
void sub_00375DB0(void)                                 /* SetVertexData2f(register, x, y), ret 0xC */
{
    if (d3d_off()) { sub_00375DB0_gen(); return; }
    d3d_vertex(0x1880 + ARG(1) * 8, &ARG(2), 2);
    DONE(3);
}
void sub_00375DF0(void)                                 /* SetVertexData4f(register, x, y, z, w), ret 0x14; -1: the position */
{
    if (d3d_off()) { sub_00375DF0_gen(); return; }
    d3d_vertex(ARG(1) == 0xFFFFFFFFu ? 0x1518u : (ARG(1) + 0x1A0u) << 4, &ARG(2), 4);
    DONE(5);
}
void sub_00375E50(void)                                 /* SetVertexDataColor(register, colour), ret 8 */
{
    uint32_t c = ARG(2);
    if (d3d_off()) { sub_00375E50_gen(); return; }
    c = (c >> 16 & 0xFFu) | (c & 0xFFu) << 16 | (c & 0xFF00FF00u);
    d3d_vertex(0x1940 + ARG(1) * 4, &c, 1);
    DONE(2);
}
void sub_00375EE0(void)                                 /* End() */
{
    uint32_t flags;
    if (d3d_off()) { sub_00375EE0_gen(); return; }
    d3d_say(NV097_RESOT_DIRECT_END, 0);
    flags = DEV(FLAGS);
    DEV(FLAGS) = flags & 0xFFFFE7FFu;
    if (flags & 0x1000u) { PUSH(1); CALL(sub_00370080, 0x00375F20); }
    DONE(0);
}

int sands_d3d_drain(void)
{
    extern int xbox_Nv2aExecutorIdle(void);
    if (DEV(FLAGS) & 0x2004u) return 0;                /* recording a list or using the dummy DMA registers */
    g_ecx = D3D;
    CALL(sub_0036FF60, 0x0036C893);
    while (!xbox_Nv2aExecutorIdle()) Sleep(0);          /* only the reader, never a fence in the lost tail */
    return 1;
}

/* The executor missed part of a submission. SetRenderState (0036CBA0)
 * keeps the simple registers in a table, including depth, blend, alpha,
 * colour mask and polygon offset. The title need never set them again.
 * Use its own method table and restore bindings without dropping references. */
__attribute__((cold)) void sands_d3d_replay(void)
{
    const uint32_t colour = DEV(TARGET), depth = DEV(DEPTH), vertex = DEV(VERTEX);
    const uint32_t pixel = DEV(PIXEL), fog = VAR(0x0037B5D8);
    for (uint32_t i = pixel ? 0 : 0x39; i < 0x52; i++) {
        if (i >= 0x36 && i < 0x39) continue;            /* unused entries, one names the clear colour */
        d3d_say(VAR(0x0041F200 + i * 4) & 0x1FFCu, VAR(0x0037B3B0 + i * 4));
    }
    d3d_say(0x17CC, 0);                                /* end any unfinished visibility test */
    d3d_say(NV097_RESOT_DIRECT_DEPTH_TEST, VAR(DEPTH_TEST) && depth);
    d3d_say(NV097_RESOT_DIRECT_FRONT, VAR(0x0037B5F8));
    d3d_cull(VAR(0x0037B5FC));
    d3d_say(NV097_RESOT_DIRECT_FOG_COLOR, (fog >> 16 & 0xFFu) | (fog & 0xFFu) << 16 | (fog & 0xFF00FF00u));
    if (colour) {
        uint32_t format = DEV(FORMAT);
        if (DEV(FLAGS) & 0x8000u) format |= VAR(colour == DEV(BACK) ? 0x0037B618 : 0x0037B61C) == 2 ? 0x2000u : 0x1000u;
        d3d_say(NV097_RESOT_DIRECT_FORMAT, format);
        d3d_say(0x020C, surface_pitch(colour));
        d3d_say(0x0214, depth ? VAR(depth + 4) : 0);
        PUSH(D3D + 0x1B80); PUSH(DEV(0x1C04)); PUSH(DEV(0x1C00)); CALL(sub_0036B0C0, 0x0036C893);
    }
    for (uint32_t i = 0; i < 4; i++) {
        const uint32_t texture = DEV(TEXTURE + i * 4);
        if (texture) {
            uint32_t n = d3d_texture_words(d3d_words(), i, texture, VAR(texture + 0xC));
            DEV(PUT) += n * 4;
        }
    }
    if (!pixel) d3d_say(NV097_RESOT_DIRECT_FACTOR, VAR(FACTOR));
    d3d_bump();
    if (vertex) {
        const uint32_t flags = VAR(vertex + 4);
        d3d_say(NV097_RESOT_DIRECT_MODE, flags & 0x12u ? 0x80000600u | (flags & 1u) : 0x400u);
        uint32_t start = DEV(VERTEX_SLOT);
        if (!start && (flags & 0x10u)) {
            uint32_t id = d3d_program(vertex);
            if (id != SANDS_KEPT_NONE) start = SANDS_KEPT_START | id;
        }
        d3d_say(NV097_RESOT_DIRECT_START, start);
        d3d_viewport();
    }
    if (DIRTY & 0x40000000u) d3d_input_words(&VAR(DEV(INPUT) + 0x13), DEV(INPUTS), D3D + INPUT_STREAMS);
    else DIRTY |= 0x70u;                               /* both vertex layouts and stream offsets */
    DIRTY |= 0x680Fu;                                  /* combiners, fog and all texture stages */
}

/* sub_0036C840, esi device: the swap chain's surfaces change places and the frame goes
 * out. The title may be a few frames ahead of the executor, not more; before it waits
 * it hands over what it has, and it does the same at the end, so that the executor
 * begins with the frame at once and not at the title's next kick. */
extern void sub_0036C840_gen(void);
void sub_0036C840(void)
{
    uint32_t last, at, address, fence;
    if (d3d_off()) { sub_0036C840_gen(); return; }
    last = DEV(SWAP);
    at = DEV(SWAP + last * 4);
    address = VAR(at + 4); fence = VAR(at + 8);
    for (uint32_t i = last - 1; i; i--) {
        const uint32_t next = DEV(SWAP + i * 4);
        VAR(at + 4) = VAR(next + 4);
        VAR(at + 8) = VAR(next + 8);
        at = next;
    }
    VAR(at + 4) = address; VAR(at + 8) = fence;
    if (nv2a_direct_flip_behind()) { g_ecx = D3D; CALL(sub_0036FF60, 0x0036C893); }
    nv2a_direct_flip_wait();
    if (DEV(TARGET) == DEV(BACK) || VAR(0x0037B5AC) == 0x80000000u) d3d_say(NV097_RESOT_DIRECT_FLIP, 1);
    else { DEV(FLAGS) |= 0x100u; d3d_say(NV097_RESOT_DIRECT_FLIP, 0); }
    d3d_say(NV097_RESOT_DIRECT_COLOR, VAR(DEV(BACK) + 4));
    g_ecx = D3D;
    CALL(sub_0036FF60, 0x0036C893);
    DONE(0);
}
#undef PUT
#undef VAR
#undef DEV
#undef ARG
#undef DONE
#undef DIRTY
#undef PUSH
#undef CALL
#undef STATE
