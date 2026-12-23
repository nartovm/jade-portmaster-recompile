/* toolchain/gpu-trace.py, presentation (wave J): the present thread holds the
 * frame's rendering and blit fences, waits them apart and releases them.
 * Frames are presented as the port does it: one submission renders, a second
 * one blits to the swapchain. Runs on a headless surface. */
#include <SDL3/SDL.h>
#include <stdio.h>

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "%s:%d %s: %s\n", __FILE__, __LINE__, #x, SDL_GetError()); return 1; } } while (0)
/* The order of toolchain/gpu-trace.py. */
enum { FENCE, IMAGE, PRESENT, ROOM, QSUBMIT, CLEANUP, QPRESENT, SAMPLES, BUSY, SPAN, PRESENT_PASS, GAP, GAPS,
       PGPU, PIMG, COUNT };

int RESOT_GetSandsVulkanStats(Uint64 *out, int count);

static int run(const char *split)
{
    Uint64 stats[COUNT] = {0};
    CHECK(SDL_SetHint("SANDS_ASYNC_PRESENT", "1"));
    CHECK(SDL_SetHint("SANDS_PRESENT_QUEUE", "1"));
    CHECK(SDL_SetHint("SANDS_SWAPCHAIN_IMAGES", "3"));
    CHECK(SDL_SetHint("SANDS_PRESENT_SPLIT", split));
    SDL_GPUDevice *dev = SDL_CreateGPUDevice(SDL_GPU_SHADERFORMAT_SPIRV, false, "vulkan");
    CHECK(dev);
    SDL_Window *window = SDL_CreateWindow("present", 640, 480, SDL_WINDOW_VULKAN);
    if (!window || !SDL_ClaimWindowForGPUDevice(dev, window)) {
        printf("GPU present: skipped, no presentable surface (%s)\n", SDL_GetError());
        if (window) SDL_DestroyWindow(window);
        SDL_DestroyGPUDevice(dev);
        return 0;
    }
    CHECK(SDL_SetGPUAllowedFramesInFlight(dev, 2));
    SDL_GPUTexture *target = SDL_CreateGPUTexture(dev, &(SDL_GPUTextureCreateInfo){
        .type = SDL_GPU_TEXTURETYPE_2D, .format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM,
        .usage = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER,
        .width = 640, .height = 480, .layer_count_or_depth = 1, .num_levels = 1});
    CHECK(target);
    unsigned shown = 0;
    for (unsigned frame = 0; frame < 200; ++frame) {
        SDL_GPUCommandBuffer *cmd = SDL_AcquireGPUCommandBuffer(dev);
        CHECK(cmd);
        SDL_GPUColorTargetInfo ct = {.texture = target, .load_op = SDL_GPU_LOADOP_CLEAR,
                                     .store_op = SDL_GPU_STOREOP_STORE, .clear_color = {(frame & 7) / 7.0f, 0, 0, 1}};
        SDL_GPURenderPass *pass = SDL_BeginGPURenderPass(cmd, &ct, 1, NULL);
        CHECK(pass);
        SDL_EndGPURenderPass(pass);
        CHECK(SDL_SubmitGPUCommandBuffer(cmd));
        /* Now and then a submission with no present follows another. */
        if (frame % 5 == 0) CHECK(SDL_SubmitGPUCommandBuffer(SDL_AcquireGPUCommandBuffer(dev)));
        cmd = SDL_AcquireGPUCommandBuffer(dev);
        CHECK(cmd);
        SDL_GPUTexture *swap = NULL;
        CHECK(SDL_WaitAndAcquireGPUSwapchainTexture(cmd, window, &swap, NULL, NULL));
        if (swap) {
            SDL_BlitGPUTexture(cmd, &(SDL_GPUBlitInfo){
                .source = {.texture = target, .w = 640, .h = 480},
                .destination = {.texture = swap, .w = 640, .h = 480},
                .load_op = SDL_GPU_LOADOP_DONT_CARE, .filter = SDL_GPU_FILTER_NEAREST});
            ++shown;
        }
        CHECK(SDL_SubmitGPUCommandBuffer(cmd));
        if (frame == 100) CHECK(SDL_WaitForGPUIdle(dev));
    }
    CHECK(SDL_WaitForGPUIdle(dev));
    CHECK(RESOT_GetSandsVulkanStats(stats, COUNT) == COUNT);
    printf("GPU present (split=%s): %u frames shown, vkQueuePresentKHR %.3f ms, rendering %.3f ms, blit %.3f ms\n",
           split, shown, stats[QPRESENT] / 1e6, stats[PGPU] / 1e6, stats[PIMG] / 1e6);
    CHECK(shown > 100 && stats[QPRESENT] > 0);
    if (split[0] == '1') CHECK(stats[PGPU] > 0 && stats[PIMG] > 0);
    else CHECK(!stats[PGPU] && !stats[PIMG]);
    SDL_ReleaseGPUTexture(dev, target);
    SDL_ReleaseWindowFromGPUDevice(dev, window);
    SDL_DestroyWindow(window);
    SDL_DestroyGPUDevice(dev);
    return 0;
}

int main(void)
{
    CHECK(SDL_Init(SDL_INIT_VIDEO));
    if (run("1") || run("0")) return 1;
    SDL_Quit();
    return 0;
}
