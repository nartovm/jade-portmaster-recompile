/* gpu-trace.py's "bind only the changed descriptor sets": every draw paints
 * one pixel from its vertex constants, fragment constants and textures, and a
 * random part of that state changes between draws, across pipelines with
 * different layouts, passes, uniform buffer wraps and command buffers. A set
 * left stale shows as a wrong pixel. With an argument: CPU time per draw. */
#include <SDL3/SDL.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define CHECK(x) do { if (!(x)) { fprintf(stderr, "%d %s: %s\n", __LINE__, #x, SDL_GetError()); exit(1); } } while (0)

enum { W = 128, H = 128, TEXTURES = 7, LAYOUTS = 3 };
static SDL_GPUDevice *dev;
static uint32_t seed = 1;
static uint32_t rnd(void) { seed ^= seed << 13; seed ^= seed >> 17; seed ^= seed << 5; return seed; }

static SDL_GPUShader *shader(const char *name, int vertex, Uint32 samplers, Uint32 uniforms)
{
    size_t size;
    void *code = SDL_LoadFile(name, &size);
    CHECK(code);
    SDL_GPUShader *s = SDL_CreateGPUShader(dev, &(SDL_GPUShaderCreateInfo){
        .code = code, .code_size = size, .entrypoint = "main", .format = SDL_GPU_SHADERFORMAT_SPIRV,
        .stage = vertex ? SDL_GPU_SHADERSTAGE_VERTEX : SDL_GPU_SHADERSTAGE_FRAGMENT,
        .num_samplers = samplers, .num_uniform_buffers = uniforms });
    CHECK(s);
    SDL_free(code);
    return s;
}

int main(int argc, char **argv)
{
    static const Uint32 vs_uniforms[LAYOUTS] = {2, 1, 2}, ps_uniforms[LAYOUTS] = {1, 0, 2}, samplers[LAYOUTS] = {1, 0, 2};
    SDL_GPUGraphicsPipeline *pipe[LAYOUTS];
    SDL_GPUTexture *tex[TEXTURES];
    static Uint8 want[W * H][4];
    (void)argv;
    CHECK(SDL_Init(SDL_INIT_VIDEO));
    dev = SDL_CreateGPUDevice(SDL_GPU_SHADERFORMAT_SPIRV, false, "vulkan");
    CHECK(dev);
    for (int i = 0; i < LAYOUTS; i++) {
        char vs[16], ps[16];
        snprintf(vs, sizeof vs, "vs%d.spirv", i); snprintf(ps, sizeof ps, "ps%d.spirv", i);
        pipe[i] = SDL_CreateGPUGraphicsPipeline(dev, &(SDL_GPUGraphicsPipelineCreateInfo){
            .vertex_shader = shader(vs, 1, 0, vs_uniforms[i]),
            .fragment_shader = shader(ps, 0, samplers[i], ps_uniforms[i]),
            .primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLESTRIP,
            .target_info = { .num_color_targets = 1, .color_target_descriptions =
                &(SDL_GPUColorTargetDescription){ .format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM } } });
        CHECK(pipe[i]);
    }
    SDL_GPUSampler *sampler = SDL_CreateGPUSampler(dev, &(SDL_GPUSamplerCreateInfo){0});
    SDL_GPUTexture *target = SDL_CreateGPUTexture(dev, &(SDL_GPUTextureCreateInfo){
        .format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, .usage = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET,
        .width = W, .height = H, .layer_count_or_depth = 1, .num_levels = 1 });
    SDL_GPUTransferBuffer *down = SDL_CreateGPUTransferBuffer(dev, &(SDL_GPUTransferBufferCreateInfo){
        .usage = SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD, .size = W * H * 4 });
    CHECK(sampler && target && down);
    SDL_GPUCommandBuffer *cmd = SDL_AcquireGPUCommandBuffer(dev);
    for (int i = 0; i < TEXTURES; i++) {   /* texture i holds i * 20 in green */
        tex[i] = SDL_CreateGPUTexture(dev, &(SDL_GPUTextureCreateInfo){
            .format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM,
            .usage = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER,
            .width = 1, .height = 1, .layer_count_or_depth = 1, .num_levels = 1 });
        CHECK(tex[i]);
        SDL_EndGPURenderPass(SDL_BeginGPURenderPass(cmd, &(SDL_GPUColorTargetInfo){ .texture = tex[i],
            .load_op = SDL_GPU_LOADOP_CLEAR, .clear_color = {0, i * 20 / 255.0f, 0, 1} }, 1, NULL));
    }
    CHECK(SDL_SubmitGPUCommandBuffer(cmd));

    if (argc > 1) {   /* the usual guest draw: only vertex constants change */
        Uint64 best = UINT64_MAX;
        for (int round = 0; round < 40; round++) {
            enum { DRAWS = 1200 };
            float v[4] = {0}, c[4] = {0};
            cmd = SDL_AcquireGPUCommandBuffer(dev);
            SDL_GPURenderPass *pass = SDL_BeginGPURenderPass(cmd, &(SDL_GPUColorTargetInfo){ .texture = target }, 1, NULL);
            SDL_BindGPUGraphicsPipeline(pass, pipe[2]);
            SDL_BindGPUFragmentSamplers(pass, 0, (SDL_GPUTextureSamplerBinding[2]){{tex[1], sampler}, {tex[2], sampler}}, 2);
            for (Uint32 s = 0; s < 2; s++) {
                SDL_PushGPUVertexUniformData(cmd, s, c, sizeof c); SDL_PushGPUFragmentUniformData(cmd, s, c, sizeof c);
            }
            Uint64 t0 = SDL_GetTicksNS();
            for (int i = 0; i < DRAWS; i++) {
                v[0] = (float)(i % W);
                SDL_PushGPUVertexUniformData(cmd, 0, v, sizeof v);
                SDL_DrawGPUPrimitives(pass, 4, 1, 0, 0);
            }
            t0 = SDL_GetTicksNS() - t0;
            if (t0 < best) best = t0;
            SDL_EndGPURenderPass(pass);
            CHECK(SDL_SubmitGPUCommandBuffer(cmd) && SDL_WaitForGPUIdle(dev));
        }
        printf("%.0f ns per draw\n", best / 1200.0);
        return 0;
    }

    for (int frame = 0; frame < 6; frame++) {
        float vc[2][4] = {{0}}, pc[2][4] = {{0}};
        int bound[2] = {0, 0}, layout = -1;
        SDL_GPURenderPass *pass = NULL;
        cmd = SDL_AcquireGPUCommandBuffer(dev);
        CHECK(cmd);
        for (Uint32 s = 0; s < 2; s++) {
            SDL_PushGPUVertexUniformData(cmd, s, vc[s], 16); SDL_PushGPUFragmentUniformData(cmd, s, pc[s], 16);
        }
        for (int i = 0; i < W * H; i++) {
            Uint32 change = rnd();
            int fresh = 0;
            if (!pass || i % 1000 == 0) {
                if (pass) SDL_EndGPURenderPass(pass);
                pass = SDL_BeginGPURenderPass(cmd, &(SDL_GPUColorTargetInfo){ .texture = target,
                    .load_op = i ? SDL_GPU_LOADOP_LOAD : SDL_GPU_LOADOP_CLEAR }, 1, NULL);
                CHECK(pass);
                layout = -1;
            }
            if (layout < 0 || !(change & 15)) {
                layout = (int)(rnd() % LAYOUTS);
                SDL_BindGPUGraphicsPipeline(pass, pipe[layout]);
                fresh = 1;
            }
            vc[0][0] = (float)(i % W); vc[0][1] = (float)(i / W);
            SDL_PushGPUVertexUniformData(cmd, 0, vc[0], 16);
            if (change & 0x100) { vc[1][0] = (float)(rnd() % 100); SDL_PushGPUVertexUniformData(cmd, 1, vc[1], 16); }
            if (change & 0x200) { pc[0][0] = (float)(rnd() % 100); SDL_PushGPUFragmentUniformData(cmd, 0, pc[0], 16); }
            if (change & 0x400) { pc[1][0] = (float)(rnd() % 100); SDL_PushGPUFragmentUniformData(cmd, 1, pc[1], 16); }
            if (fresh || !(change & 0x3000)) {
                SDL_GPUTextureSamplerBinding b[2];
                for (int s = 0; s < 2; s++) { bound[s] = (int)(rnd() % TEXTURES); b[s] = (SDL_GPUTextureSamplerBinding){tex[bound[s]], sampler}; }
                if (samplers[layout]) SDL_BindGPUFragmentSamplers(pass, 0, b, samplers[layout]);
            }
            SDL_DrawGPUPrimitives(pass, 4, 1, 0, 0);
            /* r: vertex block 1, g: textures, b: fragment block 0, a: fragment block 1 */
            want[i][0] = vs_uniforms[layout] > 1 ? (Uint8)vc[1][0] : 1;
            want[i][1] = (Uint8)(samplers[layout] == 2 ? bound[0] * 20 + bound[1] * 20 : samplers[layout] ? bound[0] * 20 : 2);
            want[i][2] = ps_uniforms[layout] ? (Uint8)pc[0][0] : 3;
            want[i][3] = ps_uniforms[layout] > 1 ? (Uint8)pc[1][0] : 4;
        }
        SDL_EndGPURenderPass(pass);
        SDL_GPUCopyPass *copy = SDL_BeginGPUCopyPass(cmd);
        SDL_DownloadFromGPUTexture(copy, &(SDL_GPUTextureRegion){ .texture = target, .w = W, .h = H, .d = 1 },
                                   &(SDL_GPUTextureTransferInfo){ .transfer_buffer = down });
        SDL_EndGPUCopyPass(copy);
        CHECK(SDL_SubmitGPUCommandBuffer(cmd) && SDL_WaitForGPUIdle(dev));
        const Uint8 *got = SDL_MapGPUTransferBuffer(dev, down, false);
        CHECK(got);
        for (int i = 0; i < W * H; i++)
            if (memcmp(got + i * 4, want[i], 4)) {
                fprintf(stderr, "frame %d draw %d: got %d,%d,%d,%d want %d,%d,%d,%d\n", frame, i, got[i * 4], got[i * 4 + 1],
                        got[i * 4 + 2], got[i * 4 + 3], want[i][0], want[i][1], want[i][2], want[i][3]);
                return 1;
            }
        SDL_UnmapGPUTransferBuffer(dev, down);
    }
    puts("descriptor binds: 98304 draws over 3 layouts match");
    return 0;
}
