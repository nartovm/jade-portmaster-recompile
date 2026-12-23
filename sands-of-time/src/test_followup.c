/* followup.inc's SANDS_DRAW_LOG: a slow frame prints its passes and draws,
 * read_by names the passes sampling a pass's colour, dumps are throttled.
 * SANDS_PROBE_DRAWS: each draw is left out in turn.
 * No GPU calls: only the recorder and the dump run. */
#define _POSIX_C_SOURCE 200809L
#include <SDL3/SDL.h>
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "spike_diag.h"

typedef struct { int unused; } NgTranslatedVertex, NgTranslatedFragment;
typedef struct {
    uint32_t composite, shader, mask, blend, src, dst, op, depth, write, cmp, cull, ccw;
    uint32_t sands_fast;
    NgTranslatedFragment *specialized_ps;
    NgTranslatedVertex *translated_vs;
} NgPipelineKey;
typedef struct {
    NgPipelineKey key;
    SDL_GPUTexture *color, *depth;
    SDL_GPUTextureSamplerBinding textures[8];
    SDL_GPUViewport vp;
    uint32_t count, index_count, sands_host;
    uint8_t sands_full_overwrite, sands_full_zs, sands_post_chain;
} NgDraw;
#include "followup.inc"

static SDL_GPUTexture *img(uintptr_t i) { return (SDL_GPUTexture *)(i * 0x1000); }

static void pass(SDL_GPUTexture *c, int load)
{
    SDL_GPUColorTargetInfo ct = {.texture = c, .load_op = load, .store_op = SDL_GPU_STOREOP_STORE};
    sands_drawlog_pass(&ct, 1, NULL);
}

static unsigned left_out; /* a bit for each draw of the frame */

static void draw(float w, float h, SDL_GPUTexture *sampled, int full)
{
    left_out |= (unsigned)sands_probe_skips() << s_dl.ndraw;
    NgDraw d = {0};
    d.vp.w = w; d.vp.h = h;
    d.key.shader = 5; d.index_count = 6;
    d.textures[0].texture = sampled;
    d.sands_full_overwrite = (uint8_t)full;
    d.sands_post_chain = 1;
    sands_drawlog_draw(&d, 0, sampled ? 1 : 0);
}

static void frame(void)
{
    /* bloom: 160x120 <- frame, glow-like chain whose outputs nobody reads */
    pass(img(1), SDL_GPU_LOADOP_CLEAR); draw(640, 480, NULL, 0);
    pass(img(2), SDL_GPU_LOADOP_DONT_CARE); draw(160, 120, img(1), 1);
    pass(img(1), SDL_GPU_LOADOP_LOAD); draw(640, 480, img(2), 0);
    pass(img(3), SDL_GPU_LOADOP_DONT_CARE); draw(80, 60, img(1), 1);
    pass(img(4), SDL_GPU_LOADOP_DONT_CARE); draw(40, 30, img(3), 1);
}

int main(void)
{
    char *buf = NULL;
    size_t len = 0;
    FILE *log = open_memstream(&buf, &len);
    assert(log);
    setenv("SANDS_DRAW_LOG", "1", 1);
    setenv("SANDS_DRAW_LOG_MS", "50", 1);
    setenv("SANDS_DRAW_LOG_GAP_MS", "1000", 1);
    FILE *saved = stderr;
    stderr = log;
    sands_drawlog_frame(1000000000ull);           /* first frame start */
    frame();
    sands_drawlog_frame(1020000000ull);           /* 20 ms: fast, no dump */
    frame();
    sands_drawlog_frame(1220000000ull);           /* 200 ms: dump */
    frame();
    sands_drawlog_frame(1420000000ull);           /* slow again but within the gap */
    frame();
    sands_drawlog_frame(2500000000ull);           /* 1080 ms later: dump again */
    stderr = saved;
    fclose(log);
    unsigned dumps = 0;
    for (char *s = buf; (s = strstr(s, "[DRAWLOG] frame=")); s++) dumps++;
    assert(dumps == 2);
    assert(strstr(buf, "wall=200.0 ms batches=0 passes=5 draws=5 verts=30"));
    /* pass 1 (img 1) is read by pass 2, then rewritten by pass 3 */
    assert(strstr(buf, "[DRAWLOG] p=1 b=0 640x480 c=1000 ops=1/0") && strstr(buf, "read_by=2\n"));
    /* pass 3 rewrites img 1 and is read by pass 4; pass 5's 40x30 has no reader */
    assert(strstr(buf, "p=3 b=0 640x480 c=1000 ops=0/0 z=0 ops=-1/-1 s=-1/-1 draws=1 verts=6 blended=0 full=0 post=1 read_by=4\n"));
    assert(strstr(buf, "p=5 b=0 40x30 c=4000 ops=2/0 z=0 ops=-1/-1 s=-1/-1 draws=1 verts=6 blended=0 full=1 post=1 read_by=-\n"));
    assert(strstr(buf, "d=1 sh=5 comp=0 vs=0 ps=0 blend=0:0/0/0 mask=0 z=0/0/0 cull=0 n=0 idx=6 tex=1:1000 full post"));
    fputs(buf, stdout);
    free(buf);
    assert(!left_out);
    setenv("SANDS_PROBE_DRAWS", "2", 1);
    s_probe.frames = -1;
    stderr = fopen("/dev/null", "w");
    static const unsigned expected[] = {0, 1, 1, 2, 2, 4, 4, 8, 8, 16, 16, 0, 0, 1, 1};
    for (unsigned i = 0; i < SDL_arraysize(expected); i++) {
        sands_drawlog_frame((3000 + i) * 1000000ull);
        left_out = 0;
        frame();
        assert(left_out == expected[i]);
    }
    fclose(stderr);
    stderr = saved;
    puts("followup: draw log dumps, readers and throttling OK");
    return 0;
}
