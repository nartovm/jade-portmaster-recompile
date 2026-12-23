/* Offscreen regression for the private full-upload contract. Keep a burst
 * live on one command buffer, including released handles. Check every byte
 * on the first upload and after checkout, and let the idle pool expire. */
#include <SDL3/SDL.h>
#include <stdio.h>
#include <string.h>
#include "texture_formats.inc"

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "%d %s: %s\n", __LINE__, #x, SDL_GetError()); return 1; } } while (0)
static unsigned submissions, created, hits, idle, kib, blocks;
static void SDLCALL stats(void *unused, int category, SDL_LogPriority priority, const char *line)
{
    (void)unused; (void)category; (void)priority;
    const char *p = strstr(line, "sampled_new=");
    if (p && sscanf(p, "sampled_new=%u reused=%u idle=%u idle_kib=%u",
                    &created, &hits, &idle, &kib) == 4) {
        ++submissions;
        sscanf(line, "[SANDS] Vulkan blocks=%u", &blocks);
    }
}

enum { COUNT = 100, BYTES = 128*128*4 };
static int burst(SDL_GPUDevice *dev, SDL_GPUTransferBuffer *src, SDL_GPUTransferBuffer *dst, int seed)
{
    SDL_GPUCommandBuffer *cmd = SDL_AcquireGPUCommandBuffer(dev);
    CHECK(cmd);
    unsigned start = submissions;
    SDL_GPUCopyPass *pass = SDL_BeginGPUCopyPass(cmd);
    CHECK(pass);
    for (unsigned i = 0; i < COUNT; ++i) {
        SDL_GPUTexture *tex = sands_sampled_image(dev, 128, 128, 0, 1, SDL_GPU_TEXTUREFORMAT_B8G8R8A8_UNORM);
        void *ptr = SDL_MapGPUTransferBuffer(dev, src, true);
        CHECK(tex && ptr);
        memset(ptr, seed+i, BYTES);
        SDL_UnmapGPUTransferBuffer(dev, src);
        SDL_GPUTextureRegion region = {.texture=tex, .w=128, .h=128, .d=1};
        SDL_UploadToGPUTexture(pass, &(SDL_GPUTextureTransferInfo){.transfer_buffer=src}, &region, false);
        SDL_DownloadFromGPUTexture(pass, &region, &(SDL_GPUTextureTransferInfo){.transfer_buffer=dst, .offset=i*BYTES});
        SDL_ReleaseGPUTexture(dev, tex);
    }
    SDL_EndGPUCopyPass(pass);
    CHECK(start == submissions);
    CHECK(SDL_SubmitGPUCommandBuffer(cmd) && SDL_WaitForGPUIdle(dev));
    CHECK(submissions == start + 1);
    const unsigned char *data = SDL_MapGPUTransferBuffer(dev, dst, false);
    CHECK(data);
    for (unsigned i = 0; i < COUNT*BYTES; ++i) CHECK(data[i] == seed+i/BYTES);
    SDL_UnmapGPUTransferBuffer(dev, dst);
    CHECK(SDL_SubmitGPUCommandBuffer(SDL_AcquireGPUCommandBuffer(dev)));
    CHECK(idle && idle <= 32 && kib <= 2048);
    return 0;
}

static int mips(SDL_GPUDevice *dev, SDL_GPUTransferBuffer *src, SDL_GPUTransferBuffer *dst)
{
    SDL_GPUTexture *tex = sands_sampled_image(dev, 16, 16, 1, 5, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM);
    SDL_GPUCommandBuffer *cmd = SDL_AcquireGPUCommandBuffer(dev);
    CHECK(tex && cmd);
    unsigned char *data = SDL_MapGPUTransferBuffer(dev, src, true);
    CHECK(data);
    for (unsigned i = 0; i < 6; ++i) memset(data+i*1024, i+30, 1024);
    SDL_UnmapGPUTransferBuffer(dev, src);
    SDL_GPUCopyPass *pass = SDL_BeginGPUCopyPass(cmd);
    CHECK(pass);
    for (unsigned i = 0; i < 6; ++i)
        SDL_UploadToGPUTexture(pass, &(SDL_GPUTextureTransferInfo){.transfer_buffer=src, .offset=i*1024},
            &(SDL_GPUTextureRegion){.texture=tex, .layer=i, .w=16, .h=16, .d=1}, false);
    SDL_EndGPUCopyPass(pass);
    SDL_GenerateMipmapsForGPUTexture(cmd, tex);
    pass = SDL_BeginGPUCopyPass(cmd);
    CHECK(pass);
    for (unsigned i = 0; i < 6; ++i)
        SDL_DownloadFromGPUTexture(pass, &(SDL_GPUTextureRegion){.texture=tex, .layer=i, .mip_level=4, .w=1, .h=1, .d=1},
            &(SDL_GPUTextureTransferInfo){.transfer_buffer=dst, .offset=i*4});
    SDL_EndGPUCopyPass(pass);
    CHECK(SDL_SubmitGPUCommandBuffer(cmd) && SDL_WaitForGPUIdle(dev));
    data = SDL_MapGPUTransferBuffer(dev, dst, false);
    CHECK(data);
    for (unsigned i = 0; i < 24; ++i) CHECK(data[i] == i/4+30);
    SDL_UnmapGPUTransferBuffer(dev, dst);
    SDL_ReleaseGPUTexture(dev, tex);
    return 0;
}

/* The second version cycles to another backing image while the first
 * version is still referenced by this same command buffer. */
static int cycle_mips(SDL_GPUDevice *dev, SDL_GPUTransferBuffer *src, SDL_GPUTransferBuffer *dst)
{
    SDL_GPUTexture *tex = sands_sampled_image(dev, 128, 128, 0, 3, SDL_GPU_TEXTUREFORMAT_B8G8R8A8_UNORM);
    SDL_GPUCommandBuffer *cmd = SDL_AcquireGPUCommandBuffer(dev);
    CHECK(tex && cmd);
    for (unsigned i = 0; i < 2; ++i) {
        void *ptr = SDL_MapGPUTransferBuffer(dev, src, true);
        CHECK(ptr);
        memset(ptr, i ? 187 : 29, BYTES);
        SDL_UnmapGPUTransferBuffer(dev, src);
        SDL_GPUCopyPass *pass = SDL_BeginGPUCopyPass(cmd);
        CHECK(pass);
        SDL_UploadToGPUTexture(pass, &(SDL_GPUTextureTransferInfo){.transfer_buffer=src},
            &(SDL_GPUTextureRegion){.texture=tex, .w=128, .h=128, .d=1}, i != 0);
        SDL_EndGPUCopyPass(pass);
        SDL_GenerateMipmapsForGPUTexture(cmd, tex);
        pass = SDL_BeginGPUCopyPass(cmd);
        CHECK(pass);
        SDL_DownloadFromGPUTexture(pass, &(SDL_GPUTextureRegion){.texture=tex, .mip_level=2, .w=32, .h=32, .d=1},
            &(SDL_GPUTextureTransferInfo){.transfer_buffer=dst, .offset=i*4096});
        SDL_EndGPUCopyPass(pass);
    }
    SDL_ReleaseGPUTexture(dev, tex);
    CHECK(SDL_SubmitGPUCommandBuffer(cmd) && SDL_WaitForGPUIdle(dev));
    const unsigned char *data = SDL_MapGPUTransferBuffer(dev, dst, false);
    CHECK(data);
    for (unsigned i = 0; i < 8192; ++i) CHECK(data[i] == (i >= 4096 ? 187 : 29));
    SDL_UnmapGPUTransferBuffer(dev, dst);
    return 0;
}

int main(void)
{
    CHECK(SDL_Init(SDL_INIT_VIDEO) && SDL_SetHint("SANDS_TEST_BLOCKS", "1"));
    SDL_GPUDevice *dev = SDL_CreateGPUDevice(SDL_GPU_SHADERFORMAT_SPIRV, false, "vulkan");
    CHECK(dev);
    SDL_SetLogOutputFunction(stats, NULL);
    CHECK(SDL_SubmitGPUCommandBuffer(SDL_AcquireGPUCommandBuffer(dev)) && submissions);
    unsigned baseline = blocks;
    SDL_GPUTransferBuffer *src = SDL_CreateGPUTransferBuffer(dev,
        &(SDL_GPUTransferBufferCreateInfo){.size=BYTES, .usage=SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD});
    SDL_GPUTransferBuffer *dst = SDL_CreateGPUTransferBuffer(dev,
        &(SDL_GPUTransferBufferCreateInfo){.size=COUNT*BYTES, .usage=SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD});
    CHECK(src && dst && !burst(dev, src, dst, 1));
    CHECK(!hits && created == COUNT);
    unsigned retained = idle;
    /* Same dimensions but a different format, extent or mip count must miss.
     * Release before first use to exercise the defrag pin cleanup. */
    for (unsigned i = 0; i < 3; ++i) {
        SDL_GPUTexture *t = sands_sampled_image(dev, i == 0 ? 64 : 128, 128, 0, i == 1 ? 2 : 1,
            i == 2 ? SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM : SDL_GPU_TEXTUREFORMAT_B8G8R8A8_UNORM);
        CHECK(t);
        SDL_ReleaseGPUTexture(dev, t);
    }
    CHECK(SDL_SubmitGPUCommandBuffer(SDL_AcquireGPUCommandBuffer(dev)) && !hits);
    CHECK(!burst(dev, src, dst, 103));
    CHECK(hits && hits <= retained && hits + created == 2*COUNT + 3);
    printf("Two 100-image bursts, one submission each, %u retired images reused, %u KiB idle\n", hits, kib);
    CHECK(!mips(dev, src, dst));
    CHECK(!cycle_mips(dev, src, dst));
    SDL_ReleaseGPUTransferBuffer(dev, src);
    SDL_ReleaseGPUTransferBuffer(dev, dst);
    for (unsigned i = 0; i < 130; ++i) CHECK(SDL_SubmitGPUCommandBuffer(SDL_AcquireGPUCommandBuffer(dev)));
    CHECK(SDL_WaitForGPUIdle(dev) && SDL_SubmitGPUCommandBuffer(SDL_AcquireGPUCommandBuffer(dev)));
    CHECK(!idle && !kib && blocks == baseline);
    SDL_DestroyGPUDevice(dev);
    SDL_Quit();
    return 0;
}
