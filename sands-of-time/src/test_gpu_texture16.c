/* Sample the SDL texture view in the game's shader. A transfer or a
 * vkCmdBlitImage alone would miss the component mapping on 4444. */
#include <SDL3/SDL.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <unistd.h>
extern void RESOT_SetVulkanPipelineCachePath(const char *);
extern bool RESOT_SaveVulkanPipelineCache(SDL_GPUDevice *);
#include "nv2a_native_shaders.h"
#include "texture_formats.inc"

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "%s:%d %s: %s\n", __FILE__, __LINE__, #x, SDL_GetError()); exit(1); } } while (0)

static void probe(SDL_GPUDevice *dev, SDL_GPUGraphicsPipeline *pipe, unsigned kind)
{
    /* Constant 2x2 squares survive a linear mip blit. Include RGB under
     * transparent alpha and four distinct nibbles in the 4444 case. */
    uint32_t colors[] = {0xffff0000, 0xff00ff00, 0xff0000ff, 0xff00ffff};
    if (kind == SANDS_1555) colors[3] = 0x0000ffff;
    if (kind == SANDS_4444) colors[3] = 0x335599dd;
    uint32_t px[16];
    for (unsigned i = 0; i < 16; ++i) px[i] = colors[(i % 8) / 2];
    sands_pack_texture(px, 16, kind);
    SDL_GPUTransferBufferCreateInfo t = {.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD, .size = 32};
    SDL_GPUTransferBuffer *upload = SDL_CreateGPUTransferBuffer(dev, &t);
    CHECK(upload);
    void *map = SDL_MapGPUTransferBuffer(dev, upload, false);
    CHECK(map);
    SDL_memcpy(map, px, 32);
    SDL_UnmapGPUTransferBuffer(dev, upload);
    SDL_GPUSamplerCreateInfo sci = {.min_filter = SDL_GPU_FILTER_LINEAR, .mag_filter = SDL_GPU_FILTER_LINEAR,
        .mipmap_mode = SDL_GPU_SAMPLERMIPMAPMODE_LINEAR, .max_lod = 1};
    SDL_GPUSampler *sampler = SDL_CreateGPUSampler(dev, &sci);
    CHECK(sampler);
    int mips = !!(sands_supported[0][1] & (1u << kind));
    SDL_GPUTextureCreateInfo ci = {.type = SDL_GPU_TEXTURETYPE_2D, .format = sands_formats[kind],
        .usage = SDL_GPU_TEXTUREUSAGE_SAMPLER | (mips ? SDL_GPU_TEXTUREUSAGE_COLOR_TARGET : 0),
        .width = 8, .height = 2, .layer_count_or_depth = 1, .num_levels = 1 + mips,
        .sample_count = SDL_GPU_SAMPLECOUNT_1};
    SDL_GPUTexture *tex = sands_sampled_image(dev, ci.width, ci.height, 0, ci.num_levels, ci.format);
    CHECK(tex);
    SDL_GPUCommandBuffer *cmd = SDL_AcquireGPUCommandBuffer(dev);
    CHECK(cmd);
    SDL_GPUCopyPass *copy = SDL_BeginGPUCopyPass(cmd);
    CHECK(copy);
    SDL_UploadToGPUTexture(copy, &(SDL_GPUTextureTransferInfo){upload, 0, 8, 2},
        &(SDL_GPUTextureRegion){.texture = tex, .w = 8, .h = 2, .d = 1}, false);
    SDL_EndGPUCopyPass(copy);
    if (mips) SDL_GenerateMipmapsForGPUTexture(cmd, tex);
    CHECK(SDL_SubmitGPUCommandBuffer(cmd));
    for (int level = 0; level <= mips; ++level) {
        unsigned w = 8 >> level, h = 2 >> level;
        ci.format = SDL_GPU_TEXTUREFORMAT_B8G8R8A8_UNORM;
        ci.width = w; ci.height = h; ci.usage = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET; ci.num_levels = 1;
        SDL_GPUTexture *dst = SDL_CreateGPUTexture(dev, &ci);
        t.usage = SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD; t.size = w * h * 4;
        SDL_GPUTransferBuffer *download = SDL_CreateGPUTransferBuffer(dev, &t);
        CHECK(dst && download);
        cmd = SDL_AcquireGPUCommandBuffer(dev);
        CHECK(cmd);
        SDL_GPUColorTargetInfo target = {.texture = dst, .load_op = SDL_GPU_LOADOP_CLEAR,
                                         .store_op = SDL_GPU_STOREOP_STORE};
        SDL_GPURenderPass *pass = SDL_BeginGPURenderPass(cmd, &target, 1, NULL);
        CHECK(pass);
        SDL_BindGPUGraphicsPipeline(pass, pipe);
        SDL_BindGPUFragmentSamplers(pass, 0, &(SDL_GPUTextureSamplerBinding){tex, sampler}, 1);
        SDL_DrawGPUPrimitives(pass, 3, 1, 0, 0);
        SDL_EndGPURenderPass(pass);
        copy = SDL_BeginGPUCopyPass(cmd);
        CHECK(copy);
        SDL_DownloadFromGPUTexture(copy, &(SDL_GPUTextureRegion){.texture = dst, .w = w, .h = h, .d = 1},
                                   &(SDL_GPUTextureTransferInfo){download, 0, w, h});
        SDL_EndGPUCopyPass(copy);
        CHECK(SDL_SubmitGPUCommandBuffer(cmd) && SDL_WaitForGPUIdle(dev));
        uint32_t *out = SDL_MapGPUTransferBuffer(dev, download, false);
        CHECK(out);
        for (unsigned i = 0; i < w*h; ++i) {
            uint32_t expected = colors[(i % w) * 4 / w];
            if (out[i] != expected)
                fprintf(stderr, "kind=%u mip=%d texel=%u got %08x expected %08x\n", kind, level, i, out[i], expected);
            CHECK(out[i] == expected);
        }
        SDL_UnmapGPUTransferBuffer(dev, download);
        SDL_ReleaseGPUTransferBuffer(dev, download);
        SDL_ReleaseGPUTexture(dev, dst);
    }
    SDL_ReleaseGPUTexture(dev, tex);
    SDL_ReleaseGPUSampler(dev, sampler);
    SDL_ReleaseGPUTransferBuffer(dev, upload);
    printf("Vulkan packed format %u, %d levels, RGBA readback OK\n", kind, 1 + mips);
}

static void run(const char *file, int warm)
{
    SDL_GPUDevice *dev = SDL_CreateGPUDevice(SDL_GPU_SHADERFORMAT_SPIRV, false, "vulkan");
    CHECK(dev);
    sands_probe_formats(dev);
    SDL_GPUShaderCreateInfo info = {.format = SDL_GPU_SHADERFORMAT_SPIRV, .stage = SDL_GPU_SHADERSTAGE_VERTEX,
        .entrypoint = "vs_blit", .code = ng_vs_blit_spirv, .code_size = sizeof ng_vs_blit_spirv};
    SDL_GPUShader *vs = SDL_CreateGPUShader(dev, &info);
    info.stage = SDL_GPU_SHADERSTAGE_FRAGMENT; info.num_samplers = 1;
    info.entrypoint = "ps_debug"; info.code = ng_ps_debug_spirv; info.code_size = sizeof ng_ps_debug_spirv;
    SDL_GPUShader *ps = SDL_CreateGPUShader(dev, &info);
    CHECK(vs && ps);
    SDL_GPUColorTargetDescription color = {.format = SDL_GPU_TEXTUREFORMAT_B8G8R8A8_UNORM};
    SDL_GPUGraphicsPipelineCreateInfo pipeline = {.vertex_shader = vs, .fragment_shader = ps,
        .primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST, .multisample_state.sample_count = SDL_GPU_SAMPLECOUNT_1,
        .target_info = {.color_target_descriptions = &color, .num_color_targets = 1}};
    SDL_GPUGraphicsPipeline *pipe = SDL_CreateGPUGraphicsPipeline(dev, &pipeline);
    CHECK(pipe);
    struct stat saved, after;
    if (warm) CHECK(!stat(file, &saved));
    CHECK(RESOT_SaveVulkanPipelineCache(dev));
    CHECK(!stat(file, &after) && after.st_size > 0);
    if (warm) CHECK(saved.st_ino == after.st_ino);
    saved = after;
    SDL_GPUGraphicsPipeline *repeat = SDL_CreateGPUGraphicsPipeline(dev, &pipeline);
    CHECK(repeat && RESOT_SaveVulkanPipelineCache(dev) && RESOT_SaveVulkanPipelineCache(dev));
    CHECK(!stat(file, &after) && saved.st_ino == after.st_ino);
    SDL_ReleaseGPUGraphicsPipeline(dev, repeat);
    for (unsigned kind = 1; kind < SANDS_FORMAT_COUNT; ++kind) {
        CHECK(sands_supported[0][0] & (1u << kind));
        probe(dev, pipe, kind);
    }
    SDL_ReleaseGPUGraphicsPipeline(dev, pipe);
    SDL_ReleaseGPUShader(dev, vs);
    SDL_ReleaseGPUShader(dev, ps);
    SDL_DestroyGPUDevice(dev);
}

int main(void)
{
    char dir[] = "/tmp/sands-cache-XXXXXX", name[128];
    CHECK(mkdtemp(dir) && SDL_Init(SDL_INIT_VIDEO));
    snprintf(name, sizeof name, "%s/cache.bin", dir);
    RESOT_SetVulkanPipelineCachePath(name);
    run(name, 0);
    run(name, 1);
    CHECK(!unlink(name) && !rmdir(dir));
    puts("Vulkan pipeline repeat and reload kept original cache file");
    SDL_Quit();
}
