"""Exercise the staged code, including ownership across delayed uploads."""
import os
from pathlib import Path
import subprocess
import tempfile

here = Path(__file__).resolve().parent
local = here.parent / 'local'
stage = local / os.getenv('SANDS_STAGE', 'linux-src')
kernel = stage / 'port/third_party/xboxrecomp/src/kernel'
pb = (kernel / 'nv2a_pb_exec.c').read_text()
enc = (kernel / 'encoder.inc').read_text()
header = (kernel / 'encoder.h').read_text()
d3d = (stage / 'd3d8_0000.c').read_text()


def section(text, start, stop):
    pos = text.index(start)
    return text[pos:text.index(stop, pos)]


def function(text, signature):
    return section(text, signature, '\n}') + '\n}\n'


# Mock only the GPU recording call. Verify both the encoder-owned and
# synchronous paths, including borrowed counter/overlay pixel storage.
end = header.index('} SandsUpload;') + len('} SandsUpload;')
source = r'''
#include <assert.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "d3d8_swizzle.h"
typedef int SDL_GPUTexture;
''' + header[header.rindex('typedef struct {', 0, end):end] + r'''
static struct {
    unsigned cur, queued_uploads, upload_bytes;
    SDL_GPUTexture *pending_front, *op_copy_from, *op_copy_to;
    unsigned direct_presents;
    int mode_ok;
    struct { SandsUpload *uploads; unsigned nuploads, upload_cap; } set[1];
} s_enc;
static int s_enc_self, ready = 1;
static unsigned calls;
static int sands_encoder_ready(void) { return ready; }
static void ng_fail(const char *arg) { (void)arg; abort(); }
static void ng_upload_now(SDL_GPUTexture *image, const uint32_t *p, uint32_t w,
                          uint32_t h, uint32_t layers, int mips, int cycle, uint32_t bpp)
{
    assert(!image && w == 2 && h == 1 && layers == 1 && !cycle && !mips);
    assert(*p == calls && bpp == (calls == 32 ? 4 : 2));
    ++calls;
}
''' + section(enc, 'static void sands_run_uploads(', '/* A batch: its uploads,') + r'''
static void test_queue(void) {
    for (unsigned i = 0; i < 32; ++i) {
        uint32_t *p = malloc(4);
        *p = i;
        sands_upload_owned(NULL, p, 2, 1, 1, 0, 0, 2);
        assert(s_enc.set[0].uploads[i].pixels == p);
    }
    uint32_t loan[2] = {32, 0};
    ng_upload_cycle(NULL, loan, 2, 1, 1, 0, 0);
    loan[0] = 50;
    assert(!calls && s_enc.upload_bytes == 136);
    sands_uploads_now();
    sands_uploads_now();
    assert(calls == 33);
    ready = 0;
    uint32_t *p = malloc(4);
    *p = 33;
    sands_upload_owned(NULL, p, 2, 1, 1, 0, 0, 2);
    assert(calls == 34);
    free(s_enc.set[0].uploads);
}
'''

# Execute the staged queue operations, with mock handles for GPU attachments.
warm = (kernel / 'prewarm.inc').read_text()
source += r'''
typedef struct NgPipeline {
    struct NgPipeline *job_next;
    struct { int translated_vs, specialized_ps; } key;
    int prewarmed;
} NgPipeline;
typedef uint64_t Uint64;
static struct { NgPipeline *head, *tail, *map_head, *map_tail; unsigned cond, queued; int maps; Uint64 map_next; } s_ngc, sands_warm;
#define SDL_BroadcastCondition(x) (++(x))
''' + ''.join(function(warm, f'static {name}(') for name in (
    'void sands_warm_queue', 'NgPipeline *sands_warm_map_pop', 'void sands_warm_map_done', 'int sands_job_remove',
    'int sands_warm_remove', 'void sands_warm_wanted', 'void sands_warm_promote')) + r'''
/* The built-in list rests after each job, and a draw takes its pipeline out. */
static void test_maps(void) {
    NgPipeline own = {0}, a = {0}, b = {.key.translated_vs=1}, c = {.key.translated_vs=1}, live = {.key.translated_vs=1};
    Uint64 rest = 9;
    memset(&s_ngc, 0, sizeof s_ngc);
    memset(&sands_warm, 0, sizeof sands_warm);
    assert(!sands_warm_map_pop(5, &rest) && !rest);
    sands_warm_queue(&own);
    sands_warm.maps = 1;
    sands_warm_queue(&a);
    sands_warm_queue(&b);
    sands_warm_queue(&c);
    assert(sands_warm.head == &own && sands_warm.tail == &own && !own.job_next && sands_warm.queued == 4);
    assert(sands_warm_map_pop(100, &rest) == &a && !rest);
    sands_warm_map_done(100, 150);
    assert(!sands_warm_map_pop(150, &rest) && rest == 250);
    assert(!sands_warm_map_pop(399, &rest) && rest == 1);
    s_ngc.head = s_ngc.tail = &live;
    sands_warm_wanted(&b);
    assert(s_ngc.head == &live && live.job_next == &b && s_ngc.tail == &b && !b.job_next && b.prewarmed == 2);
    sands_warm_wanted(&a); /* already being built */
    assert(s_ngc.tail == &b && s_ngc.cond == 1 && a.prewarmed == 2);
    assert(sands_warm_map_pop(400, &rest) == &c && !sands_warm.map_head && !sands_warm.map_tail);
    sands_warm_wanted(&own); /* a reference goes first */
    assert(s_ngc.head == &own && own.job_next == &live && !sands_warm.head && !sands_warm.tail);
    memset(&s_ngc, 0, sizeof s_ngc);
    memset(&sands_warm, 0, sizeof sands_warm);
}
static void test_promote(void) {
    NgPipeline ref = {0}, vs = {.key.translated_vs=1}, ps = {.key.specialized_ps=1};
    NgPipeline another = {0}, busy = {0};
    s_ngc.head = &ref;
    s_ngc.tail = &ps;
    ref.job_next = &vs;
    vs.job_next = &ps;
    sands_warm.head = sands_warm.tail = &another;
    sands_warm_promote(&ps);
    assert(s_ngc.head == &ref && ref.job_next == &ps && ps.job_next == &vs);
    assert(s_ngc.tail == &vs && !vs.job_next);
    sands_warm_promote(&another);
    assert(!sands_warm.head && !sands_warm.tail && s_ngc.head == &another && another.job_next == &ref);
    sands_warm_promote(&another);
    sands_warm_promote(&busy);
    assert(s_ngc.cond == 2 && !busy.job_next);
    s_ngc.head = s_ngc.tail = NULL;
    sands_warm.head = sands_warm.tail = &busy;
    sands_warm_promote(&busy);
    assert(s_ngc.head == &busy && s_ngc.tail == &busy && !busy.job_next);
}

enum { HW_MAX_DEPTHS=1, HW_MAX_SURFACES=2, SDL_GPU_LOADOP_CLEAR=2 };
typedef uint8_t Uint8;
typedef unsigned SDL_FColor;
typedef struct { SDL_GPUTexture *color; unsigned clear_pending; SDL_FColor clear_color;
                 SDL_GPUTexture *depth; unsigned w; } NgSurface;
typedef struct { SDL_GPUTexture *image; unsigned clear_mask; float clear_depth; Uint8 clear_stencil; } NgDepth;
static struct {
    NgSurface surfaces[2]; NgDepth depths[1]; SDL_GPUTexture *composed;
    unsigned queued_count;
    int vis_queue_enabled;
    struct { SDL_GPUTexture *color, *depth; } queued[1];
} s_ng;
typedef struct { SDL_GPUTexture *texture; unsigned load_op; SDL_FColor clear_color; } SDL_GPUColorTargetInfo;
typedef struct { SDL_GPUTexture *texture; unsigned load_op, stencil_load_op;
                 float clear_depth; Uint8 clear_stencil; } SDL_GPUDepthStencilTargetInfo;
''' + section(header, 'typedef struct {', 'enum { SANDS_BATCH_CLEARS') + r'''
enum { SANDS_BATCH_CLEARS=3 };
typedef struct {
    unsigned nclears, queued_count;
    struct { SDL_GPUTexture *color, *depth; } queued[2];
    SandsClear clears[3];
} NgBatch;
''' + function(enc, 'static void sands_batch_clears(') + function(enc, 'static void ng_take_clears_batch(') + r'''
static void test_clears(void) {
    SDL_GPUTexture color, depth, other;
    for (unsigned mask=0; mask<=3; ++mask) {
        s_ng.surfaces[0] = (NgSurface){&color,1,123,NULL,640};
        s_ng.surfaces[1] = (NgSurface){&other,1,234,NULL,640};
        s_ng.depths[0] = (NgDepth){&depth,mask,1,37};
        NgBatch b = {.queued_count=2, .queued={{&color,&depth},{&color,&depth}}};
        sands_batch_clears(&b);
        assert(b.nclears == 1u+!!mask && !s_ng.surfaces[0].clear_pending &&
               s_ng.surfaces[1].clear_pending && !s_ng.depths[0].clear_mask);
        SDL_GPUColorTargetInfo ct = {.texture=&color};
        SDL_GPUDepthStencilTargetInfo ds = {.texture=&depth};
        ng_take_clears_batch(&b,&ct,&ds);
        assert(ct.load_op == SDL_GPU_LOADOP_CLEAR && ct.clear_color == 123);
        assert(ds.load_op == (mask&1 ? SDL_GPU_LOADOP_CLEAR : 0));
        assert(ds.stencil_load_op == (mask&2 ? SDL_GPU_LOADOP_CLEAR : 0));
        if (mask) assert(ds.clear_stencil == 37 && ds.clear_depth == 1);
        ct.load_op = ds.load_op = ds.stencil_load_op = 0;
        ng_take_clears_batch(&b,&ct,&ds);
        assert(!ct.load_op && !ds.load_op && !ds.stencil_load_op);
    }
}
'''

native = (kernel / 'nv2a_hw_native.inc').read_text()
surface = function(native, 'static NgSurface *ng_surface(void)')
assert surface.index('sands_snapshot_before_write();') < surface.index('return ')
assert native.count('depth = sands_draw_depth(s);') == 2
end = pb.index('} Texture;') + len('} Texture;')
source += pb[pb.rindex('typedef struct {', 0, end):end] + r'''
static struct { Texture texs[4]; int depth_test, depth_mask; } s_gpu;
static int tile_opt=1;
static SDL_GPUTexture depth;
static int sands_tile_opt_enabled(void) { return tile_opt; }
static SDL_GPUTexture *ng_depth(NgSurface *s) { return s->depth=&depth; }
''' + function(native, 'static SDL_GPUTexture *sands_draw_depth(') + r'''
static void test_depth(void) {
    SDL_GPUTexture color;
    NgSurface s={.w=320,.color=&color};
    s_gpu.depth_mask=1;
    assert(!sands_draw_depth(&s));
    s_gpu.depth_test=1;
    assert(sands_draw_depth(&s)==&depth);
    s_gpu.depth_test=s_gpu.depth_mask=0;
    s_ng.queued_count=1;
    s_ng.queued[0].color=&color;
    s_ng.queued[0].depth=&depth;
    assert(sands_draw_depth(&s)==&depth);
    s_ng.queued_count=0;
    assert(!sands_draw_depth(&s));
    tile_opt=0;
    assert(sands_draw_depth(&s)==&depth);
}
'''
source += r'''
static unsigned copies;
static void sands_flush(int async) {
    assert(async && !s_enc.pending_front);
    ++copies;
}
''' + function(enc, 'static void sands_snapshot_before_write(') + function(enc, 'static SDL_GPUTexture *sands_present_source(') + r'''
static void test_snapshot(void) {
    SDL_GPUTexture front=3, composed=1;
    s_ng.composed=&composed;
    s_enc.pending_front=&front;
    assert(sands_present_source()==&front && !s_enc.pending_front && s_enc.direct_presents==1);
    sands_snapshot_before_write();
    assert(!copies);
    s_enc.pending_front=&front;
    sands_snapshot_before_write();
    sands_snapshot_before_write();
    assert(copies==1 && s_enc.op_copy_from==&front && s_enc.op_copy_to==&composed);
    assert(sands_present_source()==&composed && s_enc.direct_presents==1);
}
'''

# A normal repaint must not alternate between mailbox and FIFO on every
# slow frame. ng_present still applies the current VSync preference.
hw = (kernel / 'nv2a_hw_d3d11.inc').read_text()
assert 'ng_compose(); ng_present(sands_idle_sync(interval));' in hw
source += function(hw, 'static int sands_idle_sync(').replace('DWORD interval', 'uint32_t interval') + r'''
static void test_idle_sync(void) {
    unsetenv("SANDS_IDLE_SYNC");
    for (int vsync = 0; vsync < 2; ++vsync) {
        int mode = vsync, changes = 0;
        for (int i = 0; i < 10; ++i) {
            int requested = (i & 1 ? 1 : sands_idle_sync(100)) && vsync;
            changes += requested != mode;
            mode = requested;
        }
        assert(!changes);
    }
    assert(!sands_idle_sync(0)); /* live movie */
    setenv("SANDS_IDLE_SYNC", "0", 1);
    assert(!sands_idle_sync(100));
    unsetenv("SANDS_IDLE_SYNC");
}
'''

# The finished frame is queued at its flip, unless that would have to wait:
# for the FPS limit, for an image (nothing presented yet), or for the snapshot
# path. The limit itself: asked without sleeping it changes nothing while a
# pause is due, and otherwise starts the next interval.
fb = (stage / 'port/third_party/xboxrecomp/src/video/fb_present.c').read_text()
source += r'''
static struct { int pending_present; } s_hw;
static int limit_due, asked, presented;
static int xbox_FramebufferLimitDue(void) { ++asked; return limit_due; }
static void ng_present(int sync) { assert(sync); ++presented; s_hw.pending_present = 0; s_enc.pending_front = 0; }
''' + function(enc, 'static void sands_present_at_flip(').replace('    extern int xbox_FramebufferLimitDue(void);\n', '') + r'''
static void test_flip(void) {
    SDL_GPUTexture front=3;
    s_enc.mode_ok=0;
    limit_due=1; s_enc.pending_front=&front; sands_present_at_flip();
    assert(!presented && !asked);                   /* nothing composed */
    s_hw.pending_present=1; s_enc.pending_front=0; sands_present_at_flip();
    s_enc.pending_front=&front; s_enc.mode_ok=-1; sands_present_at_flip();
    assert(!presented && !asked);                   /* a copy, or a first present */
    s_enc.mode_ok=0; limit_due=0; sands_present_at_flip();
    assert(!presented && asked==1 && s_enc.pending_front==&front);
    limit_due=1; sands_present_at_flip();
    assert(presented==1 && !s_hw.pending_present);
}
''' + r'''
/* A glow producer drawn while the encoder is still inside a query the guest
 * has already ended is counted like any other: the encoder's state decided it
 * before, and a missed write looked like a read of the skipped version. */
enum { NV_PRIM_QUADS = 8 };
static struct { int enabled; } s_ng_visibility = {1};
static struct { unsigned tracked; } s_dead;
#define s_gpu s_glow_gpu
static struct { struct { uint32_t stage_program; } rc; uint32_t prim, clip_w, clip_x, clip_y, color_mask, blend_sfactor, blend_dfactor, blend_equation; int depth_test, blend_enable, alpha_test; } s_gpu
    = { .prim = NV_PRIM_QUADS, .clip_w = 160, .color_mask = 0x10101 };
#define s_hw s_glow_hw
static struct { int cull_enable; } s_hw;
static int ng_active(void) { return 1; }
static int sands_dead_enabled(void) { return 1; }
static int hw_post_quality(void) { return 2; }
static int sands_gfx_postfx_enabled(int q) { return q; }
static int sands_gfx_glow_enabled(int q) { return q > 2; }
static void sands_dead_reset(void) {}
''' + function(native, 'static int sands_blend_replaces(') + function(native, 'static int sands_glow_state(') + r'''
static void test_glow_state(void) {
    (void)s_ng_visibility;
    s_ng.vis_queue_enabled=0; assert(sands_glow_state(4));
    s_ng.vis_queue_enabled=1; assert(!sands_glow_state(4));
    s_ng.vis_queue_enabled=0; s_gpu.blend_enable=1; assert(!sands_glow_state(4));
    /* Blending that keeps nothing of the target is an overwrite: src*alpha + 0. */
    s_gpu.blend_equation=0x8006; s_gpu.blend_sfactor=0x302; assert(sands_glow_state(4));
    s_gpu.blend_dfactor=1; assert(!sands_glow_state(4));
    s_gpu.blend_dfactor=0x303; assert(!sands_glow_state(4));
    s_gpu.blend_dfactor=0; s_gpu.blend_sfactor=0x304; assert(!sands_glow_state(4)); /* by the target's alpha */
    s_gpu.blend_sfactor=0x306; assert(!sands_glow_state(4));                        /* by its colour */
    s_gpu.blend_sfactor=1; s_gpu.blend_equation=0x800B; assert(!sands_glow_state(4)); /* reverse subtract */
}
#undef s_gpu
#undef s_hw
typedef int32_t LONG; typedef int64_t LONGLONG;
typedef struct { LONGLONG QuadPart; } LARGE_INTEGER;
static LONG s_frame_limit, s_frame_limit_generation;
static LONGLONG clock_ns, slept_ns;
#define InterlockedCompareExchange(p,a,b) (*(p))
#define QueryPerformanceFrequency(q) ((q)->QuadPart = 1000000000)
#define QueryPerformanceCounter(q) ((q)->QuadPart = clock_ns)
#define RESOT_LINUX 1
int resot_android_effective_frame_limit(int fps) { return fps; }
#define nanosleep fake_sleep
static int fake_sleep(const struct timespec *t, void *rest) {
    (void)rest; slept_ns += t->tv_nsec; clock_ns += t->tv_nsec; return 0;
}
''' + function(fb, 'static int sands_limit_frame(') + r'''
static void test_limit(void) {
    const LONGLONG frame=1000000000/60;
    s_frame_limit=60; clock_ns=5000000000;
    assert(sands_limit_frame(1) && sands_limit_frame(1) && slept_ns==frame);     /* 60 fps */
    slept_ns=0; clock_ns+=frame/2;
    assert(!sands_limit_frame(0) && !sands_limit_frame(0) && !slept_ns);
    assert(sands_limit_frame(1) && slept_ns==frame-frame/2);                      /* asking moved nothing */
    slept_ns=0; clock_ns+=2*frame;
    assert(sands_limit_frame(0) && !slept_ns && !sands_limit_frame(0));           /* the next interval began */
    s_frame_limit=0; assert(sands_limit_frame(0) && sands_limit_frame(1) && !slept_ns);
}
'''

# Run the actual retail fence retry tail with deterministic publications.
tail = section(d3d[d3d.index('void sub_00370140(void)'):], 'loc_00370270: ;', 'loc_0037027A: ;')
assert d3d.count(tail) == 2
source += r'''
#define CMP_B(a,b) ((a)<(b))
#define MEM32(x) (*(x))
static unsigned waits;
static void sands_wait_word(uint32_t *p, uint32_t seen) {
    assert(*p == seen);
    ++*p;
    ++waits;
}
static void test_retry(uint32_t issued, uint32_t target, uint32_t start, uint32_t expected) {
    uint32_t eax = issued - target, edi, esi = issued, ecx, *edx = &start;
    uint32_t _fa, _fb;
    int32_t _fas, _fbs;
    waits = 0;
''' + tail + r'''
    (void)_fas; (void)_fbs;
    assert(waits == expected && ecx == start && edi == issued - start && eax == issued - target);
}
'''

# Randomized texture method stream. Compare all four validity bits after
# every write to the previous unconditional recomputation.
source += r'''
static uint32_t dma_resolve(uint32_t p) { return p; }
'''
source += '\n'.join(line for line in pb.splitlines() if line.startswith('#define NV097_SET_TEXTURE_')) + '\n'
source += section(pb, '#define NV_TEX_FIRST', '/* Every distinct texture')
source += function(pb, 'static inline void tex_stage_set(') + function(pb, 'static void tex_stage_method(')
source += r'''
int main(void) {
    test_queue();
    test_maps();
    test_promote();
    test_clears();
    test_depth();
    test_snapshot();
    test_idle_sync();
    test_flip();
    test_limit();
    test_glow_state();
    test_retry(10, 7, 7, 0);
    test_retry(10, 7, 8, 0);
    test_retry(10, 7, 4, 3);
    test_retry(4, 2, UINT32_MAX-1, 4);
    uint32_t seed = 41;
    for (unsigned i = 0; i < 100000; ++i) {
        seed = seed * 1664525u + 1013904223u;
        uint32_t m = NV_TEX_FIRST + ((seed >> 17) & 252);
        uint32_t p = i % 7 ? seed : 0;
        tex_stage_method(m, p);
        if (m < NV_TEX_FIRST + 64)
            assert(s_tex_set[(m-NV_TEX_FIRST)/4] && s_tex_reg[(m-NV_TEX_FIRST)/4] == p);
        for (unsigned k = 0; k < 4; ++k) {
            Texture t = s_gpu.texs[k];
            tex_update_valid(&t);
            assert(t.valid == s_gpu.texs[k].valid);
        }
    }
}
'''
with tempfile.TemporaryDirectory() as work:
    exe = Path(work) / 'test'
    subprocess.run(['clang-21', '-std=gnu11', '-O2', '-Wall', '-Wextra', '-Werror',
                    '-I' + str(kernel.parent / 'd3d'), '-x', 'c', '-', '-o', exe],
                   input=source, text=True, check=True)
    subprocess.run([exe], check=True, timeout=10)
print('Staged BlockOnTime, upload ownership and 100000 texture methods passed')

# Run the executor's actual lookups with and without the two direct-record
# shortcuts. Count triangle walks so the test also catches a perpetual miss.
end = pb.index('} VertexAttr;') + len('} VertexAttr;')
cull = (kernel / 'cull.inc').read_text()
source = r'''
#include <assert.h>
#include "nv2a_direct.h"
''' + pb[pb.rindex('typedef struct {', 0, end):end] + r'''
static struct { int geometry_enabled; ResotGeometryCache geometry; } s_ng = {.geometry_enabled = 1};
static struct { int cull_enable, nocull; uint32_t cull_face, front_face; } s_hw = {1, 0, 0x405, 0x901};
static struct {
    VertexAttr attr[16];
    float imm_attr[16][4];
    uint32_t prim, idx_count, inline_active;
    uint16_t *idx;
} s_gpu;
static _Alignas(SANDS_TRACK_PAGE) uint8_t mem[3 * SANDS_TRACK_PAGE];
static uintptr_t xbox_GetMemoryOffset(void) { return (uintptr_t)mem; }
static int hw_mem_ok(uint32_t at, uint32_t n) { return at <= sizeof mem && n <= sizeof mem - at; }
SandsTrack g_sands_track;
static unsigned walks;
#define sands_cull_turned(...) (++walks, sands_cull_turned(__VA_ARGS__))
''' + function(cull, 'static int sands_cull_backs(') + function(native, 'static ResotGeometryEntry *ng_geometry_find(') + r'''
static void indices(int on)
{
    uint16_t ix[513];
    const uint8_t input = 0;
    s_gpu.idx = ix; s_gpu.prim = 5;
    s_gpu.attr[0] = (VertexAttr){64, 2, 3, 12};
    for (uint32_t n = 3; n <= 513; n++) {
        NvDirectDraw d = {.prim = 5, .count = n, .hi = 255};
        s_gpu.idx_count = n;
        for (uint32_t i = 0; i < n; i++) ix[i] = rand() % 256;
        ix[0] = 0; ix[n - 1] = 255;
        for (int pass = 0; pass < 6; pass++) {
            ResotGeometryKey key;
            SandsDrawDigest check = {0};
            const uint32_t form = pass < 2 ? 16 : 32;
            NvDirectDraw *record = pass == 5 ? NULL : &d;
            if (pass == 4) d.count++;             /* only a complete record owns this list */
            ResotGeometryEntry *e = ng_geometry_find(&input, 1, form, record, &key, &check);
            assert(e && e == resot_geometry_slot(&s_ng.geometry, &key, ix));
            assert(check.indexed == (on && pass < 4));
            if (pass == 1 || pass == 3) {
                assert(resot_geometry_match(e, &key, ix, mem, 1, &check));
                assert(!resot_geometry_match(e, &key, ix, mem, 2, &check));
            }
            assert(resot_geometry_store(&s_ng.geometry, e, &key, ix, mem, &check));
            e->generation = 1;
            assert(resot_geometry_match(e, &key, ix, mem, 1, &(SandsDrawDigest){0}));
            mem[64] ^= 1;
            assert(!resot_geometry_match(e, &key, ix, mem, 1, &(SandsDrawDigest){0}));
            mem[64] ^= 1;
            if (pass == 3 && n >= 128) {
                /* A new record differs only at an index the slot hash skips. */
                NvDirectDraw other = {.prim = 5, .count = n, .hi = 255};
                SandsDrawDigest fresh = {0};
                uint16_t changed[513];
                memcpy(changed, ix, n * 2);
                changed[1] ^= 1;
                s_gpu.idx = changed;
                assert(ng_geometry_find(&input, 1, form, &other, &key, &fresh) == e);
                assert(!resot_geometry_match(e, &key, changed, mem, 1, &fresh));
                s_gpu.idx = ix;
            }
        }
    }
}
static void backs(int on)
{
    uint16_t ix[] = {0, 1, 2};
    NvDirectDraw d = {.prim = 5, .count = 3, .hi = 2};
    SandsCullRows r = {{1,0,0,0}, {0,1,0,0}, {0,0,1,0}};
    const uint32_t range[1][2] = {{SANDS_TRACK_PAGE - 12, 36}};
    float p[3][3] = {{0,0,1}, {1,0,1}, {0,1,1}};
    uint8_t *at = mem + range[0][0];
    memcpy(at, p, sizeof p);
    s_gpu.idx = ix; s_gpu.idx_count = 3;
    s_gpu.attr[0].offset = range[0][0];
    assert(sands_track_init(&g_sands_track, mem, NULL, 0));
    assert(sands_cull_backs(&r, &d) && !d.back.front);  /* open */
    assert(sands_track_arm(&g_sands_track, range, 1));
    assert(sands_cull_backs(&r, &d) && sands_cull_backs(&r, &d));
    assert(walks == (on ? 2u : 3u));
    sands_track_open(&g_sands_track, 2, 1);          /* unrelated page */
    assert(sands_cull_backs(&r, &d) && walks == (on ? 2u : 4u));
    s_hw.front_face = 0x900;
    assert(!sands_cull_backs(&r, &d));
    s_hw.front_face = 0x901;
    r.w[3] = -2;
    assert(!sands_cull_backs(&r, &d));
    r.w[3] = 0;
    s_gpu.attr[0].offset += 12;
    assert(!sands_cull_backs(&r, &d));
    s_gpu.attr[0].offset -= 12;
    /* A write on the second page followed by another owner's re-arm. */
    sands_track_io_begin(&g_sands_track, at + 12, 12);
    p[1][0] = -1;
    memcpy(at + 12, p[1], 12);
    sands_track_io_end(&g_sands_track);
    assert(sands_track_arm(&g_sands_track, range, 1));
    assert(!sands_cull_backs(&r, &d));
    sands_track_open(&g_sands_track, 0, 2);
}
int main(void)
{
    indices(atoi(getenv("SANDS_INDEX_HASH")));
    backs(atoi(getenv("SANDS_CULL_BACKS")));
}
'''
with tempfile.TemporaryDirectory() as work:
    exe = Path(work) / 'test'
    subprocess.run(['clang-21', '-std=gnu11', '-O2', '-Wall', '-Wextra', '-Werror',
                    '-I' + str(kernel), '-x', 'c', '-', '-pthread', '-lm', '-o', exe],
                   input=source, text=True, check=True)
    for index in ('0', '1'):
        for backs in ('0', '1'):
            subprocess.run([exe], check=True, timeout=10,
                           env=dict(os.environ, SANDS_INDEX_HASH=index, SANDS_CULL_BACKS=backs))
print('Staged direct index hashes and back-face results passed')
