/* Integration regression for our pinned SDL Vulkan backend. Run against
 * libSDL3 built with the toolchain patches, e.g. offscreen + lavapipe. */
#include <SDL3/SDL.h>
#include <stdint.h>
#include <stdio.h>
#define CHECK(x) do { if (!(x)) { fprintf(stderr, "%s failed at %d, %s\n", #x, __LINE__, SDL_GetError()); return 1; } } while (0)

int main(void)
{
    CHECK(SDL_Init(SDL_INIT_VIDEO));
    SDL_GPUDevice *dev = SDL_CreateGPUDevice(SDL_GPU_SHADERFORMAT_SPIRV, false, "vulkan");
    CHECK(dev);
    enum { bytes = 128 * 1024 };
    SDL_GPUTransferBufferCreateInfo ti = { .size = bytes, .usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD };
    SDL_GPUBufferCreateInfo bi = { .size = bytes, .usage = SDL_GPU_BUFFERUSAGE_VERTEX };
    SDL_GPUTransferBuffer *upload = SDL_CreateGPUTransferBuffer(dev, &ti);
    SDL_GPUBuffer *buffer = SDL_CreateGPUBuffer(dev, &bi);
    CHECK(upload && buffer);
    SDL_GPUCommandBuffer *initial = SDL_AcquireGPUCommandBuffer(dev);
    CHECK(initial);
    SDL_GPUFence *held = SDL_SubmitGPUCommandBufferAndAcquireFence(initial);
    CHECK(held);
    uintptr_t previous = 0;
    for (unsigned i = 0; i < 6400; ++i) {
        SDL_GPUCommandBuffer *cmd = SDL_AcquireGPUCommandBuffer(dev);
        CHECK(cmd);
        void *ptr = SDL_MapGPUTransferBuffer(dev, upload, true);
        CHECK(ptr);
        SDL_memset(ptr, i, bytes);
        SDL_UnmapGPUTransferBuffer(dev, upload);
        SDL_GPUCopyPass *pass = SDL_BeginGPUCopyPass(cmd);
        CHECK(pass);
        SDL_UploadToGPUBuffer(pass, &(SDL_GPUTransferBufferLocation){upload, 0},
                              &(SDL_GPUBufferRegion){buffer, 0, bytes}, true);
        SDL_EndGPUCopyPass(pass);
        if (i >= 3200) {
            CHECK(SDL_SubmitGPUCommandBuffer(cmd));
            continue;
        }
        SDL_GPUFence *fence = SDL_SubmitGPUCommandBufferAndAcquireFence(cmd);
        CHECK(fence && held != fence);
        /* This backend acquires a fence before retiring old commands.
         * The last submission still owns its fence at that point. */
        CHECK(previous != (uintptr_t)fence);
        previous = (uintptr_t)fence;
        Uint64 start = SDL_GetTicks();
        while (!SDL_QueryGPUFence(dev, fence)) {
            CHECK(SDL_GetTicks() - start < 5000);
            SDL_DelayNS(1000);
        }
        SDL_ReleaseGPUFence(dev, fence);
    }
    SDL_GPUCommandBuffer *cmd = SDL_AcquireGPUCommandBuffer(dev);
    CHECK(cmd && SDL_CancelGPUCommandBuffer(cmd));
    SDL_ReleaseGPUTransferBuffer(dev, upload);
    SDL_ReleaseGPUBuffer(dev, buffer);
    CHECK(SDL_WaitForGPUIdle(dev));
    /* The other ownership direction. The client can retain its fence
     * across cleanup and reuse of the underlying command buffer. */
    CHECK(SDL_QueryGPUFence(dev, held));
    SDL_ReleaseGPUFence(dev, held);
    SDL_DestroyGPUDevice(dev);
    SDL_Quit();
    puts("6400 cycled Vulkan uploads OK");
    return 0;
}
