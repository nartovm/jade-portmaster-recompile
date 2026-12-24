// RE-SoT: draw at display resolution, in the same pass as the final upscale.
// No extra full-screen copy, GPU readback, query or queue submission.
#include "counter.h"
#include "page.h"
extern SandsPage g_sands_page;
extern int sands_page_lines(void);
extern void sands_page_label(int row, char *out, size_t size);
static SDL_GPUTexture *sands_page_image;
static uint32_t sands_page_painted;
static _Atomic int sands_on_screen;        /* 1 the counter, 2 the page */

/* The page of settings, painted again after a change. */
static int sands_update_page(void)
{
    uint32_t changes = atomic_load_explicit(&g_sands_page.changes, memory_order_relaxed);
    if (!atomic_load_explicit(&g_sands_page.open, memory_order_relaxed)) return 0;
    if (!sands_page_image)
        sands_page_image = ng_image(PAGE_W, sands_page_height(sands_page_lines()), 0, 1, SDL_GPU_TEXTUREUSAGE_SAMPLER, SDL_GPU_TEXTUREFORMAT_B8G8R8A8_UNORM);
    if (changes != sands_page_painted) {
        uint32_t *pixels = SDL_malloc(PAGE_W * PAGE_H * 4);
        if (!pixels) return 0;
        sands_page_paint(pixels, atomic_load_explicit(&g_sands_page.row, memory_order_relaxed), sands_page_lines(), sands_page_label);
        ng_upload_cycle(sands_page_image, pixels, PAGE_W, sands_page_height(sands_page_lines()), 1, 0, 1);
        SDL_free(pixels);
        sands_page_painted = changes;
    }
    return 2;
}
extern int sands_counter_visible(void);
static SDL_GPUTexture *sands_meter;
static SandsCounter sands_stats;
static SDL_GPUTexture *sands_update_meter(void)
{
    int page = sands_update_page();
    atomic_store_explicit(&sands_on_screen, page | (sands_counter_visible() ? 1 : 0), memory_order_relaxed);
    if (!sands_counter_visible()) {
        sands_stats = (SandsCounter){0};
        return page ? sands_page_image : NULL;
    }
    if (!sands_meter)
        sands_meter = ng_image(COUNTER_W, COUNTER_H, 0, 1, SDL_GPU_TEXTUREUSAGE_SAMPLER,
                               SDL_GPU_TEXTUREFORMAT_B8G8R8A8_UNORM);
    if (sands_tick(&sands_stats, SDL_GetTicksNS())) {
        uint32_t pixels[COUNTER_W * COUNTER_H];
        sands_paint(&sands_stats, pixels);
        ng_upload_cycle(sands_meter, pixels, COUNTER_W, COUNTER_H, 1, 0, 1);
    }
    return sands_meter;
}

static void sands_draw_box(SDL_GPURenderPass *pass, SDL_GPUTexture *image, float x, float y, float w, float h)
{
    SDL_GPUViewport view = {x, y, w, h, 0, 1};
    SDL_GPUTextureSamplerBinding binding = {image, s_ng.linear};
    SDL_SetGPUViewport(pass, &view);
    SDL_BindGPUFragmentSamplers(pass, 0, &binding, 1);
    SDL_DrawGPUPrimitives(pass, 3, 1, 0, 0);
}

/* `meter` only says that there is something to draw. */
static void sands_draw_meter(SDL_GPURenderPass *pass, SDL_GPUTexture *meter, float width)
{
    int what = atomic_load_explicit(&sands_on_screen, memory_order_relaxed);
    (void)meter;
    if (what & 1 && sands_meter) sands_draw_box(pass, sands_meter, width - COUNTER_W - 8, 8, COUNTER_W, COUNTER_H);
    /* On the left, so that the picture beside it shows what a change does. */
    if (what & 2 && sands_page_image) sands_draw_box(pass, sands_page_image, 16, 40, PAGE_W, sands_page_height(sands_page_lines()));
}
