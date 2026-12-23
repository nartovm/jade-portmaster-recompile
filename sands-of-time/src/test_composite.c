/* composite.hlsl on Vulkan: the bloom composites with the border in the sampler
 * and no division (ps_pair_plain, ps_quad_plain) paint what ps_pair and ps_quad
 * paint, also from images wider than the level (sands_texel_scale), and ps_sum
 * what ps_blit and an added ps_debug leave on the screen. */
#include <SDL3/SDL.h>
#include <stdio.h>
#include <stdlib.h>
#include "border.h"
#include "fast_test_shaders.h"
#define CHECK(x) do { if (!(x)) { fprintf(stderr, "%d %s: %s\n", __LINE__, #x, SDL_GetError()); exit(1); } } while (0)
bool SDLCALL RESOT_SamplerBorders(void); /* sdl-border.patch */
uint32_t *resot_compile_vertex(const char *, size_t *);
enum { W = 160, H = 120 };
static SDL_GPUDevice *dev;
static uint32_t seed = 11;
static uint32_t rnd(void) { seed ^= seed << 13; seed ^= seed >> 17; seed ^= seed << 5; return seed; }

typedef struct {
    uint32_t cw[8][4]; float fac0[8][4], fac1[8][4];
    uint32_t ctl[4], atest[4]; float finc0[4], finc1[4], fogc[4];
    float tscale[4][4]; uint32_t misc[4]; float border[4][4], border_info[4][4];
} Psc;

static SDL_GPUShader *shader(const void *code, size_t size, const char *entry, int vertex, uint32_t samplers, uint32_t uniforms)
{
    SDL_GPUShader *s = SDL_CreateGPUShader(dev, &(SDL_GPUShaderCreateInfo){
        .code = code, .code_size = size, .entrypoint = entry, .format = SDL_GPU_SHADERFORMAT_SPIRV,
        .stage = vertex ? SDL_GPU_SHADERSTAGE_VERTEX : SDL_GPU_SHADERSTAGE_FRAGMENT,
        .num_samplers = samplers, .num_uniform_buffers = uniforms });
    CHECK(s);
    return s;
}
#define PS(name, samplers, uniforms) shader(name##_spirv, sizeof name##_spirv, "ps_" #name, 0, samplers, uniforms)

static SDL_GPUGraphicsPipeline *pipeline(SDL_GPUShader *vs, SDL_GPUShader *ps, SDL_GPUPrimitiveType type, int add)
{
    SDL_GPUGraphicsPipeline *p = SDL_CreateGPUGraphicsPipeline(dev, &(SDL_GPUGraphicsPipelineCreateInfo){
        .vertex_shader = vs, .fragment_shader = ps, .primitive_type = type,
        .target_info = { .num_color_targets = 1, .color_target_descriptions = &(SDL_GPUColorTargetDescription){
            .format = SDL_GPU_TEXTUREFORMAT_B8G8R8A8_UNORM, .blend_state = {
                .enable_blend = add, .color_blend_op = SDL_GPU_BLENDOP_ADD, .alpha_blend_op = SDL_GPU_BLENDOP_ADD,
                .src_color_blendfactor = SDL_GPU_BLENDFACTOR_ONE, .dst_color_blendfactor = SDL_GPU_BLENDFACTOR_ONE,
                .src_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ONE, .dst_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ONE } } } });
    CHECK(p);
    return p;
}
static SDL_GPUTexture *image(uint32_t w, uint32_t h, SDL_GPUTextureUsageFlags usage)
{
    SDL_GPUTexture *t = SDL_CreateGPUTexture(dev, &(SDL_GPUTextureCreateInfo){ .format = SDL_GPU_TEXTUREFORMAT_B8G8R8A8_UNORM,
        .usage = usage, .width = w, .height = h, .layer_count_or_depth = 1, .num_levels = 1 });
    CHECK(t);
    return t;
}
/* t and, when it is there, the same texels at the left of an image `pitch` wide. */
static void fill(SDL_GPUTexture *t, uint32_t w, uint32_t h, int smooth, SDL_GPUTexture *wide, uint32_t pitch)
{
    SDL_GPUTransferBuffer *up2 = NULL;
    SDL_GPUTransferBuffer *up = SDL_CreateGPUTransferBuffer(dev, &(SDL_GPUTransferBufferCreateInfo){
        .usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD, .size = w * h * 4 });
    uint32_t *px = SDL_MapGPUTransferBuffer(dev, up, false);
    CHECK(px);
    for (uint32_t i = 0; i < w * h; i++) {
        uint32_t x = i % w * 255 / w, y = i / w * 255 / h;
        px[i] = smooth ? x | y << 8 | (255 - x) << 16 | (255 - y) << 24 : rnd();
    }
    if (wide) {
        up2 = SDL_CreateGPUTransferBuffer(dev, &(SDL_GPUTransferBufferCreateInfo){ .usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD, .size = pitch * h * 4 });
        uint32_t *row = SDL_MapGPUTransferBuffer(dev, up2, false);
        CHECK(row);
        for (uint32_t y = 0; y < h; y++, row += pitch, px += w) { memset(row, 0, pitch * 4); memcpy(row, px, w * 4); }
        SDL_UnmapGPUTransferBuffer(dev, up2);
    }
    SDL_UnmapGPUTransferBuffer(dev, up);
    SDL_GPUCommandBuffer *cmd = SDL_AcquireGPUCommandBuffer(dev);
    SDL_GPUCopyPass *copy = SDL_BeginGPUCopyPass(cmd);
    SDL_UploadToGPUTexture(copy, &(SDL_GPUTextureTransferInfo){ .transfer_buffer = up },
                           &(SDL_GPUTextureRegion){ .texture = t, .w = w, .h = h, .d = 1 }, false);
    if (wide) SDL_UploadToGPUTexture(copy, &(SDL_GPUTextureTransferInfo){ .transfer_buffer = up2 },
                                     &(SDL_GPUTextureRegion){ .texture = wide, .w = pitch, .h = h, .d = 1 }, false);
    SDL_EndGPUCopyPass(copy);
    CHECK(SDL_SubmitGPUCommandBuffer(cmd));
    if (wide) SDL_ReleaseGPUTransferBuffer(dev, up2);
    SDL_ReleaseGPUTransferBuffer(dev, up);
}

/* Outputs at the places the translated programs use; t0 to t3 span a little
 * more than the image, q.x switches a real q on for the general programs. */
static const char *vertex_source =
    "#version 450\n"
    "layout(std140,set=1,binding=0) uniform U { vec4 q; };\n"
    "layout(location=0) out vec4 out_d0; layout(location=1) out vec4 out_d1; layout(location=2) out vec4 out_fog;\n"
    "layout(location=3) out vec4 out_t0; layout(location=4) out vec4 out_t1; layout(location=5) out vec4 out_t2;\n"
    "layout(location=6) out vec4 out_t3;\n"
    "void main() { vec2 p = vec2(gl_VertexIndex & 1, gl_VertexIndex >> 1);\n"
    "gl_Position = vec4(p * 2.0 - 1.0, 0.0, 1.0); out_d0 = out_d1 = out_fog = vec4(1);\n"
    "vec2 t = p * (1.0 + q.y * 2.0) - q.y; out_t0 = vec4(t / q.z, 0, 1); out_t1 = vec4((t + 0.003) / q.z, 0, 1);\n"
    "out_t2 = vec4((t - 0.007) / q.z, 0, 1); out_t3 = vec4((t * 0.98 + 0.01) / q.z, 0, 1); }\n";

int main(void)
{
    static const uint32_t size[4][2] = {{80, 60}, {40, 30}, {20, 15}, {10, 7}}, pitch[4] = {80, 48, 32, 16};
    size_t vbytes, inside = 0, edge = 0, sum_worst = 0, differ = 0, pixels = 0;
    static uint8_t want[W * H * 4];
    CHECK(SDL_Init(SDL_INIT_VIDEO));
    dev = SDL_CreateGPUDevice(SDL_GPU_SHADERFORMAT_SPIRV, false, "vulkan");
    CHECK(dev && RESOT_SamplerBorders());
    uint32_t *vcode = resot_compile_vertex(vertex_source, &vbytes);
    CHECK(vcode);
    SDL_GPUShader *vs = shader(vcode, vbytes, "main", 1, 0, 1), *blit_vs = shader(vs_blit_spirv, sizeof vs_blit_spirv, "vs_blit", 1, 0, 0);
    SDL_GPUGraphicsPipeline *pipe[2][2] = {
        {pipeline(vs, PS(pair, 2, 1), SDL_GPU_PRIMITIVETYPE_TRIANGLESTRIP, 0), pipeline(vs, PS(pair_plain, 2, 1), SDL_GPU_PRIMITIVETYPE_TRIANGLESTRIP, 0)},
        {pipeline(vs, PS(quad, 4, 1), SDL_GPU_PRIMITIVETYPE_TRIANGLESTRIP, 0), pipeline(vs, PS(quad_plain, 4, 1), SDL_GPU_PRIMITIVETYPE_TRIANGLESTRIP, 0)}};
    SDL_GPUGraphicsPipeline *copy_pipe = pipeline(blit_vs, PS(blit, 1, 0), SDL_GPU_PRIMITIVETYPE_TRIANGLELIST, 0),
        *add_pipe = pipeline(blit_vs, PS(debug, 1, 0), SDL_GPU_PRIMITIVETYPE_TRIANGLELIST, 1),
        *sum_pipe = pipeline(blit_vs, PS(sum, 2, 0), SDL_GPU_PRIMITIVETYPE_TRIANGLELIST, 0);
    SDL_GPUSampler *edge_sampler = SDL_CreateGPUSampler(dev, &(SDL_GPUSamplerCreateInfo){
        .min_filter = SDL_GPU_FILTER_LINEAR, .mag_filter = SDL_GPU_FILTER_LINEAR,
        .address_mode_u = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE, .address_mode_v = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE });
    SDL_GPUSampler *border[4] = {edge_sampler};
    for (uint32_t kind = 1; kind < 4; kind++) {
        SDL_GPUSamplerCreateInfo ci = {.min_filter = SDL_GPU_FILTER_LINEAR, .mag_filter = SDL_GPU_FILTER_LINEAR, .props = SDL_CreateProperties(),
            .address_mode_u = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE, .address_mode_v = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE};
        CHECK(SDL_SetNumberProperty(ci.props, "RESOT.sampler.border", sands_border_property(kind, 1, 1)));
        border[kind] = SDL_CreateGPUSampler(dev, &ci);
        CHECK(border[kind]);
    }
    SDL_GPUTexture *level[2][4], *wide[2][4], *target = image(W, H, SDL_GPU_TEXTUREUSAGE_COLOR_TARGET), *picture = image(W, H, SDL_GPU_TEXTUREUSAGE_SAMPLER);
    for (int s = 0; s < 2; s++)
        for (int k = 0; k < 4; k++) {
            level[s][k] = image(size[k][0], size[k][1], SDL_GPU_TEXTUREUSAGE_SAMPLER);
            wide[s][k] = image(pitch[k], size[k][1], SDL_GPU_TEXTUREUSAGE_SAMPLER);
            fill(level[s][k], size[k][0], size[k][1], s, wide[s][k], pitch[k]);
        }
    fill(picture, W, H, 0, NULL, 0);
    SDL_GPUTransferBuffer *down = SDL_CreateGPUTransferBuffer(dev, &(SDL_GPUTransferBufferCreateInfo){
        .usage = SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD, .size = W * H * 4 });
    CHECK(edge_sampler && down);

    for (int round = 0; round < 240; round++) {
        int four = round & 1, smooth = round >> 1 & 1, sum = round % 8 == 7, padded = round >> 3 & 1;
        uint32_t n = four ? 4 : 2, kind[4];
        float reach = (round & 4) ? 0.06f : 0.0f, scale = (rnd() & 1) ? 1.0f : 1.0f / 64, u[4] = {0, reach, scale, 0};
        Psc pc = {0};
        for (uint32_t k = 0; k < 4; k++) {
            static const float color[4][4] = {{0}, {0}, {0, 0, 0, 1}, {1, 1, 1, 1}};
            kind[k] = padded ? 1 : rnd() % 4;   /* a padded level is black beyond its width */
            for (int i = 0; i < 4; i++) { pc.fac0[k][i] = (float)(rnd() & 255) / 255.0f; pc.border[k][i] = color[kind[k]][i]; }
            pc.tscale[k][0] = pc.tscale[k][1] = scale; pc.tscale[k][2] = 1;
            pc.border_info[k][0] = (float)size[k][0]; pc.border_info[k][1] = (float)size[k][1];
            pc.border_info[k][2] = pc.border_info[k][3] = kind[k] ? 1 : 0;
        }
        for (int plain = 0; plain < 2; plain++) {
            SDL_GPUTextureSamplerBinding t[4];
            SDL_GPUCommandBuffer *cmd = SDL_AcquireGPUCommandBuffer(dev);
            for (uint32_t k = 0; k < 4; k++) {
                t[k] = (SDL_GPUTextureSamplerBinding){(plain && padded ? wide : level)[smooth][k], border[plain ? kind[k] : 0]};
                if (plain && padded) pc.tscale[k][0] *= (float)size[k][0] / (float)pitch[k];
            }
            if (plain) memset(pc.border_info, 0, sizeof pc.border_info);
            SDL_PushGPUVertexUniformData(cmd, 0, u, sizeof u);
            SDL_PushGPUFragmentUniformData(cmd, 0, &pc, sizeof pc);
            SDL_GPURenderPass *pass = SDL_BeginGPURenderPass(cmd, &(SDL_GPUColorTargetInfo){ .texture = target, .load_op = SDL_GPU_LOADOP_CLEAR }, 1, NULL);
            if (sum) {
                SDL_GPUTextureSamplerBinding both[2] = {{picture, edge_sampler}, {level[smooth][0], edge_sampler}};
                SDL_BindGPUGraphicsPipeline(pass, plain ? sum_pipe : copy_pipe);
                SDL_BindGPUFragmentSamplers(pass, 0, both, plain ? 2 : 1);
                SDL_DrawGPUPrimitives(pass, 3, 1, 0, 0);
                if (!plain) {
                    SDL_BindGPUGraphicsPipeline(pass, add_pipe);
                    SDL_BindGPUFragmentSamplers(pass, 0, both + 1, 1);
                    SDL_DrawGPUPrimitives(pass, 3, 1, 0, 0);
                }
            } else {
                SDL_BindGPUGraphicsPipeline(pass, pipe[four][plain]);
                SDL_BindGPUFragmentSamplers(pass, 0, t, n);
                SDL_DrawGPUPrimitives(pass, 4, 1, 0, 0);
            }
            SDL_EndGPURenderPass(pass);
            SDL_GPUCopyPass *copy = SDL_BeginGPUCopyPass(cmd);
            SDL_DownloadFromGPUTexture(copy, &(SDL_GPUTextureRegion){ .texture = target, .w = W, .h = H, .d = 1 },
                                       &(SDL_GPUTextureTransferInfo){ .transfer_buffer = down });
            SDL_EndGPUCopyPass(copy);
            CHECK(SDL_SubmitGPUCommandBuffer(cmd) && SDL_WaitForGPUIdle(dev));
            const uint8_t *got = SDL_MapGPUTransferBuffer(dev, down, false);
            CHECK(got);
            if (!plain) memcpy(want, got, sizeof want);
            else for (int i = 0; i < W * H * 4; i++) {
                size_t d = (size_t)abs(got[i] - want[i]), limit;
                int x = i / 4 % W, y = i / 4 / W;
                /* Half a texel of the coarsest level, plus the coordinates' shifts and reach: 1/32 and 1/14 of the picture. */
                int near = !sum && (x < 18 || x >= W - 18 || y < 18 || y >= H - 18);
                if (sum && i % 4 == 3) continue;          /* the screen shows no alpha */
                limit = sum ? 1 : near ? smooth ? 3 : 10 : 1;
                if (sum) { if (d > sum_worst) sum_worst = d; } else if (near) { if (d > edge) edge = d; } else if (d > inside) inside = d;
                differ += d != 0; pixels++;
                if (d > limit) {
                    fprintf(stderr, "round %d (%s%s) pixel %d,%d channel %d: %d, general %d\n", round, sum ? "sum" : four ? "four levels" : "two levels",
                            smooth ? ", smooth" : "", x, y, i % 4, got[i], want[i]);
                    return 1;
                }
            }
            SDL_UnmapGPUTransferBuffer(dev, down);
        }
    }
    printf("bloom composites: %.2f%% of the values differ, by at most %zu/255 inside, %zu/255 at the borders; the picture with its bloom by %zu/255 (%s)\n",
           100.0 * (double)differ / (double)pixels, inside, edge, sum_worst, SDL_GetGPUDeviceDriver(dev));
    return 0;
}
