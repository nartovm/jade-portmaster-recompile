/* toolchain/gpu-trace.py: with SANDS_GPU_PASS_TIME=1 every submission's
 * passes are timestamped and reported; RESOT_GetSandsVulkanStats counts the
 * sampled submissions, GPU time, idle gaps and SDL's waits. */
#include <SDL3/SDL.h>
#include <stdio.h>
#include <string.h>
#define CHECK(x) do { if (!(x)) { fprintf(stderr, "%s:%d %s: %s\n", __FILE__, __LINE__, #x, SDL_GetError()); return 1; } } while (0)

extern int SDLCALL RESOT_GetSandsVulkanStats(Uint64 *out, int count);
enum { FENCE, IMAGE, PRESENT, ROOM, QSUBMIT, CLEANUP, QPRESENT, SAMPLES, BUSY, SPAN, PRESENT_PASS, GAP, GAPS, COUNT };

static unsigned summaries, passes, unsupported;
static void SDLCALL lines(void *unused, int category, SDL_LogPriority priority, const char *line)
{
    (void)unused; (void)category; (void)priority;
    if (strstr(line, "[GPUtime] submission=")) summaries++;
    else if (strstr(line, " render target=") && strstr(line, "[GPUtime] ")) passes++;
    else if (strstr(line, "[GPUtime] pass timing unsupported")) unsupported++;
}

int main(void)
{
    Uint64 stats[COUNT] = {0};
    CHECK(SDL_Init(SDL_INIT_VIDEO));
    CHECK(SDL_SetHint("SANDS_GPU_PASS_TIME", "1"));
    CHECK(SDL_SetHint("SANDS_GPU_SLOW_MS", "0"));
    SDL_SetLogOutputFunction(lines, NULL);
    SDL_GPUDevice *dev = SDL_CreateGPUDevice(SDL_GPU_SHADERFORMAT_SPIRV, false, "vulkan");
    CHECK(dev);
    CHECK(RESOT_GetSandsVulkanStats(stats, COUNT) == COUNT);
    SDL_GPUTexture *target = SDL_CreateGPUTexture(dev, &(SDL_GPUTextureCreateInfo){
        .type = SDL_GPU_TEXTURETYPE_2D, .format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM,
        .usage = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER,
        .width = 640, .height = 480, .layer_count_or_depth = 1, .num_levels = 1});
    CHECK(target);
    for (unsigned frame = 0; frame < 8; ++frame) {
        SDL_GPUCommandBuffer *cmd = SDL_AcquireGPUCommandBuffer(dev);
        CHECK(cmd);
        for (unsigned p = 0; p < 3; ++p) {
            SDL_GPUColorTargetInfo ct = {.texture = target, .load_op = SDL_GPU_LOADOP_CLEAR,
                                         .store_op = SDL_GPU_STOREOP_STORE,
                                         .clear_color = {p / 3.0f, 0, 0, 1}};
            SDL_GPURenderPass *pass = SDL_BeginGPURenderPass(cmd, &ct, 1, NULL);
            CHECK(pass);
            SDL_EndGPURenderPass(pass);
        }
        CHECK(SDL_SubmitGPUCommandBuffer(cmd));
    }
    CHECK(SDL_WaitForGPUIdle(dev));
    /* Reports trail by two retirements: push them out with empty submissions. */
    for (unsigned i = 0; i < 4; ++i) {
        CHECK(SDL_SubmitGPUCommandBuffer(SDL_AcquireGPUCommandBuffer(dev)));
        CHECK(SDL_WaitForGPUIdle(dev));
    }
    CHECK(RESOT_GetSandsVulkanStats(stats, COUNT) == COUNT);
    printf("GPU timing: %s, %llu sampled submissions, %u summaries, %u pass lines, busy %.3f ms, span %.3f ms,"
           " %llu gaps; waits qsubmit %.3f cleanup %.3f fence %.3f ms\n",
           unsupported ? "unsupported by this ICD" : "on", (unsigned long long)stats[SAMPLES], summaries, passes,
           stats[BUSY] / 1e6, stats[SPAN] / 1e6, (unsigned long long)stats[GAPS],
           stats[QSUBMIT] / 1e6, stats[CLEANUP] / 1e6, stats[FENCE] / 1e6);
    /* Every submission waits in vkQueueSubmit and runs cleanup (no window). */
    CHECK(stats[QSUBMIT] > 0 && stats[CLEANUP] > 0);
    if (!unsupported) {
        /* 8 frames plus 2 of the 4 flushes have been reported; each frame has 3 passes. */
        CHECK(stats[SAMPLES] >= 8 && summaries == stats[SAMPLES] && passes >= 24);
        CHECK(stats[SPAN] >= stats[BUSY] / 2 && stats[GAPS] >= 1);
    }
    SDL_ReleaseGPUTexture(dev, target);
    SDL_DestroyGPUDevice(dev);
    SDL_Quit();
    return 0;
}
