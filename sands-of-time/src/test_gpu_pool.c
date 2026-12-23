/* Hold every transfer live, check that cycling preserves distinct pixels
 * and that releasing the burst returns the pools to their baseline. */
#include <SDL3/SDL.h>
#include <stdio.h>
#include <string.h>
#define CHECK(x) do { if (!(x)) { fprintf(stderr, "%s:%d %s: %s\n", __FILE__, __LINE__, #x, SDL_GetError()); return 1; } } while (0)
static unsigned blocks, images, uploads, allocations;
static void SDLCALL stats(void *unused, int category, SDL_LogPriority priority, const char *line)
{
    (void)unused; (void)category; (void)priority;
    if (strstr(line, "[SANDS] Vulkan blocks="))
        sscanf(line, "[SANDS] Vulkan blocks=%u reserved_kib=%*u used_kib=%*u submitted=%*u vk_alloc=%u vk_free=%*u images=%u uploads=%u",
               &blocks, &allocations, &images, &uploads);
}
int main(void)
{
    enum { count = 100, size = 128*128*4 };
    CHECK(SDL_Init(SDL_INIT_VIDEO));
    CHECK(SDL_SetHint("SANDS_TEST_BLOCKS", "1"));
    SDL_GPUDevice *dev = SDL_CreateGPUDevice(SDL_GPU_SHADERFORMAT_SPIRV, false, "vulkan");
    CHECK(dev);
    SDL_SetLogOutputFunction(stats, NULL);
    CHECK(SDL_SubmitGPUCommandBuffer(SDL_AcquireGPUCommandBuffer(dev)));
    unsigned baseline = blocks, before = allocations;
    SDL_GPUTexture *tex[count];
    SDL_GPUTransferBuffer *src = SDL_CreateGPUTransferBuffer(dev,
        &(SDL_GPUTransferBufferCreateInfo){.size=size, .usage=SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD});
    SDL_GPUTransferBuffer *dst = SDL_CreateGPUTransferBuffer(dev,
        &(SDL_GPUTransferBufferCreateInfo){.size=count*size, .usage=SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD});
    SDL_GPUCommandBuffer *cmd = SDL_AcquireGPUCommandBuffer(dev);
    CHECK(src && dst && cmd);
    SDL_GPUCopyPass *pass = SDL_BeginGPUCopyPass(cmd);
    CHECK(pass);
    for (unsigned i=0; i<count; ++i) {
        tex[i] = SDL_CreateGPUTexture(dev, &(SDL_GPUTextureCreateInfo){
            .type=SDL_GPU_TEXTURETYPE_2D, .format=SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM,
            .usage=SDL_GPU_TEXTUREUSAGE_SAMPLER, .width=128, .height=128,
            .layer_count_or_depth=1, .num_levels=1});
        void *ptr = SDL_MapGPUTransferBuffer(dev, src, true);
        CHECK(tex[i] && ptr);
        memset(ptr, i, size);
        SDL_UnmapGPUTransferBuffer(dev, src);
        SDL_GPUTextureRegion region = {.texture=tex[i],.w=128,.h=128,.d=1};
        SDL_UploadToGPUTexture(pass, &(SDL_GPUTextureTransferInfo){.transfer_buffer=src}, &region, false);
        SDL_DownloadFromGPUTexture(pass, &region, &(SDL_GPUTextureTransferInfo){.transfer_buffer=dst,.offset=i*size});
    }
    SDL_EndGPUCopyPass(pass);
    CHECK(SDL_SubmitGPUCommandBuffer(cmd) && SDL_WaitForGPUIdle(dev));
    printf("100 images, %u allocations including download, %u image and %u upload blocks\n",
           allocations-before, images, uploads);
    CHECK(images && uploads && allocations-before <= 9);
    unsigned char *data = SDL_MapGPUTransferBuffer(dev, dst, false);
    CHECK(data);
    for (unsigned i=0; i<count*size; ++i) CHECK(data[i] == i/size);
    SDL_UnmapGPUTransferBuffer(dev, dst);
    for (unsigned i=0; i<count; ++i) SDL_ReleaseGPUTexture(dev, tex[i]);
    SDL_ReleaseGPUTransferBuffer(dev, src);
    SDL_ReleaseGPUTransferBuffer(dev, dst);
    for (unsigned i=0; i<24; ++i) CHECK(SDL_SubmitGPUCommandBuffer(SDL_AcquireGPUCommandBuffer(dev)));
    CHECK(SDL_WaitForGPUIdle(dev));
    CHECK(SDL_SubmitGPUCommandBuffer(SDL_AcquireGPUCommandBuffer(dev)));
    CHECK(blocks == baseline);
    SDL_DestroyGPUDevice(dev);
    SDL_Quit();
    return 0;
}
