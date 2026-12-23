/* Compiled alongside the staged upstream GPU comparison in test_projection.py. */
#include <SDL3/SDL.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "shader_compiler.h"
#include "nv2a_native_shaders.h"
#define REQUIRE(x) do { if (!(x)) { fprintf(stderr, "%d %s %s\n", __LINE__, #x, SDL_GetError()); return 1; } } while (0)
#include "test_simple_combiner.inc"

int main(void)
{
    REQUIRE(SDL_Init(SDL_INIT_VIDEO));
    SDL_GPUDevice *dev = SDL_CreateGPUDevice(SDL_GPU_SHADERFORMAT_SPIRV, false, "vulkan");
    REQUIRE(dev);
    SDL_GPUTexture *target = SDL_CreateGPUTexture(dev, &(SDL_GPUTextureCreateInfo){
        .type=SDL_GPU_TEXTURETYPE_2D, .format=SDL_GPU_TEXTUREFORMAT_B8G8R8A8_UNORM,
        .usage=SDL_GPU_TEXTUREUSAGE_COLOR_TARGET, .width=128, .height=128,
        .layer_count_or_depth=1, .num_levels=1});
    SDL_GPUTransferBuffer *dst = SDL_CreateGPUTransferBuffer(dev, &(SDL_GPUTransferBufferCreateInfo){
        .usage=SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD, .size=128*128*4});
    REQUIRE(target && dst);
    REQUIRE(!test_simple_combiner(dev, target, dst, 0, 2));
    SDL_ReleaseGPUTransferBuffer(dev, dst);
    SDL_ReleaseGPUTexture(dev, target);
    SDL_DestroyGPUDevice(dev);
    SDL_Quit();
}
