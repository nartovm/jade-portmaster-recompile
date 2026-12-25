// RE-SoT: draw at display resolution, in the same pass as the final upscale.
// No extra full-screen copy, GPU readback, query or queue submission.
#include "counter.h"
extern int sands_counter_visible(void);
static SDL_GPUTexture *sands_meter;
static SandsCounter sands_stats;
static SDL_GPUTexture *sands_update_meter(void)
{
    if (!sands_counter_visible()) {
        sands_stats = (SandsCounter){0};
        return NULL;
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

static void sands_draw_meter(SDL_GPURenderPass *pass, SDL_GPUTexture *meter, float width)
{
    if (meter) sands_draw_box(pass, meter, width - COUNTER_W - 8, 8, COUNTER_W, COUNTER_H);
}
