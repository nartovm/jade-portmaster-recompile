/* Exercise both halves of level.inc without a GPU. A partial blur must
 * keep all its original draws, including across queue and query boundaries. */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <stdint.h>

typedef struct { float pos[4], tex[4][4]; } Nv2aVshOutput;
typedef struct {
    uint32_t cw[8][4], ctl[4], atest[4], misc[4];
    float fac0[8][4], fac1[8][4], tscale[4][4], border_info[4][4];
} HwPsConst;
#include "level.h"
enum { HW_MAX_SURFACES = 2, SANDS_COMPOSITE_PLAIN = 1 };
typedef struct { unsigned width, height, border_color, addr_u, addr_v; } Texture;
typedef struct { int color, w, sc; } NgSurface;
typedef struct {
    int shader, translated_vs, blend, src, dst, op, mask, composite, sands_fast;
    void *specialized_ps;
} NgPipelineKey;
typedef struct {
    NgPipelineKey key;
    int sands_level, color, depth, sands_full_overwrite, sands_full_zs;
    struct { float w, h; } vp;
    struct { int texture, sampler; } textures[8];
    HwPsConst *pc;
} NgDraw;
typedef struct {
    NgDraw *queued;
    unsigned queued_count, vis_event_count;
    struct { unsigned draw; } vis_events[1];
} NgBatch;
static struct { NgSurface surfaces[2]; NgDraw queued[5]; unsigned queued_count, level_ps, bright_ps; } s_ng;
static struct { Texture texs[4]; unsigned clip_h; } s_gpu;
static struct { int enabled; } s_ng_visibility;
static int ready;
static int ng_px(int w, int sc) { return w * sc; }
static int sands_border_on(void) { return 1; }
static unsigned sands_border_kind(unsigned color, int cube) { return !color && !cube; }
static int ng_sampler_border(Texture *t, unsigned kind) { assert(t && kind == 1); return 42; }
static int ng_pipeline(const NgPipelineKey *k, int async) { assert(k->composite && async); return ready; }
static HwPsConst *sands_pc_own(const HwPsConst *p) { static HwPsConst own; own = *p; return &own; }
#include "level.inc"

static HwPsConst copy = { .ctl = {1, 1, 12}, .cw = {{0x08040000, 0x18140000, 0x10c00}},
                          .tscale = {{0, 1.f / 120, 1}} };
static HwPsConst blur = {
    .ctl = {0x11105, 0x421, 12, 0x1c80}, .misc = {1},
    .cw = {{0xc1c8c2c9, 0xd1d8d2d9, 0x10c00, 0x10c00}, {0xc1ca00cb, 0xd1da10db, 0x10d00, 0x10d00},
           {0xcc20c140, 0xdc30d150, 0xc00, 0xc00}, {0xcd20c140, 0xdd30d150, 0xd00, 0xd00},
           {0x0c200d20, 0x1c301d30, 0x30c00, 0x30c00}}
};

static void check(const char *chain, unsigned split, unsigned event, int pipeline, int expect)
{
    NgDraw *q = s_ng.queued;
    unsigned n = (unsigned)strlen(chain);
    ready = pipeline;
    memset(q, 0, sizeof s_ng.queued);
    for (unsigned i = 0; i < n; i++) {
        char c = chain[i];
        q[i].sands_level = c == 'D' ? SANDS_LEVEL_HALF : c == 'H' ? SANDS_LEVEL_ACROSS : c == 'V' ? SANDS_LEVEL_DOWN : 0;
        q[i].color = c == 'H' ? 2 : 1;
        q[i].key.mask = 7;
        q[i].key.shader = c == 'D' ? 6 : 0;
        q[i].pc = c == 'D' ? &copy : &blur;
        for (int j = 0; j < 3; j++) q[i].textures[j].texture = c == 'H' ? 1 : c == 'V' ? 2 : 3;
    }
    for (unsigned start = 0; start < n;) {
        unsigned end = start == 0 && split ? split : n;
        memmove(q, q + start, (end - start) * sizeof *q);
        for (unsigned i = 0; i < end - start; i++) {
            s_ng.queued_count = i + 1;
            sands_level_queued();
        }
        NgBatch b = {q, end - start, event != 0, {{event}}};
        for (unsigned i = 0; i < b.queued_count; i++) sands_level_apply(&b, i);
        for (unsigned i = 0; i < b.queued_count; i++) {
            assert((q[i].sands_level == SANDS_LEVEL_GONE) == (expect && i > 0 && i < 3));
            assert(q[i].key.composite == (expect && !i ? SANDS_COMPOSITE_LEVEL : 0));
        }
        if (expect) assert(q[0].textures[0].sampler == 42);
        assert(copy.fac0[1][0] == 0);
        start = end;
    }
}

int main(void)
{
    s_gpu.clip_h = 60;
    s_ng.level_ps = s_ng.bright_ps = 1;
    for (int i = 0; i < 4; i++) {
        blur.fac0[0][i] = blur.fac0[1][i] = blur.fac1[0][i] = 0.35f;
        blur.tscale[i][2] = blur.border_info[i][2] = blur.border_info[i][3] = 1;
    }
    check("DHV", 0, 0, 1, 1);
    check("DHVX", 0, 0, 1, 1);
    check("DH", 0, 0, 1, 0);
    check("DV", 0, 0, 1, 0);
    check("DXHV", 0, 0, 1, 0);
    check("DHXV", 0, 0, 1, 0);
    check("DHV", 0, 0, 0, 0);
    for (unsigned i = 1; i < 3; i++) {
        check("DHV", i, 0, 1, 0);
        check("DHV", 0, i, 1, 0);
    }
    s_ng_visibility.enabled = 1;
    check("DHV", 0, 0, 1, 0);
    sands_level_stats(0);
    puts("Bloom queue variations OK");
}
