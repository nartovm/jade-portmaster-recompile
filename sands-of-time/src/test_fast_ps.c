/* fast_ps.h: every specialized program and lean vertex shader paints what
 * ps_simple / ps_simple_alpha paint behind the full vertex outputs, and the
 * sampler's border (border.h) what guest_border mixed in. */
#include <SDL3/SDL.h>
#include <stddef.h>
#include <stdio.h>
#include "fast_ps.h"
#include "border.h"
#include "fast_test_shaders.h"
#define CHECK(x) do { if (!(x)) { fprintf(stderr, "%d %s: %s\n", __LINE__, #x, SDL_GetError()); exit(1); } } while (0)
bool SDLCALL RESOT_SamplerBorders(void); /* sdl-border.patch */
uint32_t *resot_optimize_fragment(const uint32_t *, size_t, size_t *);
uint32_t *resot_compile_vertex(const char *, size_t *);
enum { S = 64 };
static SDL_GPUDevice *dev;
static uint32_t seed = 7;
static uint32_t rnd(void) { seed ^= seed << 13; seed ^= seed >> 17; seed ^= seed << 5; return seed; }

typedef struct {
    uint32_t cw[8][4]; float fac0[8][4], fac1[8][4];
    uint32_t ctl[4], atest[4]; float finc0[4], finc1[4], fogc[4];
    float tscale[4][4]; uint32_t misc[4]; float border[4][4], border_info[4][4];
} Psc;

static SDL_GPUShader *shader(const void *code, size_t size, const char *entry, int vertex)
{
    SDL_GPUShader *s = SDL_CreateGPUShader(dev, &(SDL_GPUShaderCreateInfo){
        .code = code, .code_size = size, .entrypoint = entry, .format = SDL_GPU_SHADERFORMAT_SPIRV,
        .stage = vertex ? SDL_GPU_SHADERSTAGE_VERTEX : SDL_GPU_SHADERSTAGE_FRAGMENT,
        .num_samplers = vertex ? 0 : 1, .num_uniform_buffers = 1 });
    CHECK(s);
    return s;
}

static const char *vertex_source =
    "#version 450\n"
    "layout(std140,set=1,binding=0) uniform U { vec4 q, haze; };\n"
    "layout(location=0) out vec4 out_d0; layout(location=1) out vec4 out_d1; layout(location=2) out vec4 out_fog;\n"
    "layout(location=3) out vec4 out_t0; layout(location=4) out vec4 out_t1; layout(location=5) out vec4 out_t2;\n"
    "layout(location=6) out vec4 out_t3;\n"
    "void main() { vec2 p = vec2(gl_VertexIndex & 1, gl_VertexIndex >> 1); float w = 1.0 + p.x * 0.5;\n"
    "gl_Position = vec4((p * 2.0 - 1.0) * w, 0.0, w);\n"
    "out_d0 = vec4(p.x, p.y, 1.0 - p.x * p.y, 0.2 + 0.8 * p.y); out_d1 = vec4(p, 0.3, 0.4); float f = clamp(p.y * 1.6 - 0.3, 0.0, 1.0); out_fog = vec4(f, haze.rgb * (1.0 - f));\n"
    "float t = mix(1.0, 1.0 + p.y, q.x); out_t0 = vec4((p * 2.5 - 0.7) * t, 0.0, t);\n"
    "out_t1 = vec4(p, 1, 2); out_t2 = vec4(p.yx, 3, 4); out_t3 = vec4(p, 5, 6); }\n";

/* Where the program takes oT0.w from (resot_native_translate.h's words). */
static void test_q(void)
{
    uint32_t end = 0x4000000, out = 0x1000000;
    /* ILU move of v4.xyzw into every component of oT0, as the game does it */
    uint32_t move[4] = {end | out | 0x800000 | 15u << 19 | 1u << 4 | 1, 4u << 16 | 9, 0, 0x1Bu << 6 | 2};
    CHECK(sands_vs_q(move, 1) == SANDS_Q_INPUT + 4);
    move[3] |= 0x4000; CHECK(sands_vs_q(move, 1) == SANDS_Q_COMPUTED); move[3] &= ~0x4000u;
    move[3] = 0x15u << 6 | 2; CHECK(sands_vs_q(move, 1) == SANDS_Q_COMPUTED); /* .yyyy */
    move[0] = end | out | 12u << 19 | 7; CHECK(sands_vs_q(move, 1) == SANDS_Q_ONE); /* DP4 into x and y only */
    move[0] = end | out | 15u << 19 | 5; CHECK(sands_vs_q(move, 1) == SANDS_Q_COMPUTED);
}

int main(void)
{
    static uint8_t seen[SANDS_FAST_MODES];
    size_t vbytes, lbytes, worst = 0, differ = 0, border_worst = 0;
    uint32_t programs = 0, states = 0, bordered = 0, compared = 0, noisy = 0, edges = 0, shadows = 0;
    CHECK(offsetof(Psc, fac0) == SANDS_PC_FACTOR && offsetof(Psc, atest[3]) == SANDS_PC_ALPHA_FLOOR &&
          offsetof(Psc, tscale) == SANDS_PC_SCALE);
    test_q();
    CHECK(SDL_Init(SDL_INIT_VIDEO));
    dev = SDL_CreateGPUDevice(SDL_GPU_SHADERFORMAT_SPIRV, false, "vulkan");
    CHECK(dev);
    uint32_t *vcode = resot_compile_vertex(vertex_source, &vbytes);
    CHECK(vcode);
    SDL_GPUShader *vs = shader(vcode, vbytes, "main", 1), *lean[2];
    for (int fog = 0; fog < 2; fog++) {
        uint32_t *l = sands_lean_vertex(vcode, vbytes, fog, &lbytes);
        CHECK(l && lbytes < vbytes);
        lean[fog] = shader(l, lbytes, "main", 1);
        free(l);
    }
    SDL_GPUShader *simple[2] = {shader(simple_spirv, sizeof simple_spirv, "ps_simple", 0),
                               shader(simple_alpha_spirv, sizeof simple_alpha_spirv, "ps_simple_alpha", 0)};
    SDL_GPUSampler *sampler = SDL_CreateGPUSampler(dev, &(SDL_GPUSamplerCreateInfo){
        .min_filter = SDL_GPU_FILTER_LINEAR, .mag_filter = SDL_GPU_FILTER_LINEAR });
    /* [0] clamps to the edge for the shader's border, 1..3 is sands_border_kind. */
    static const uint32_t colors[4] = {0, 0, 0xFF000000u, 0xFFFFFFFFu};
    SDL_GPUSampler *borders[2][3][4]; /* linear, axes - 1 */
    CHECK(RESOT_SamplerBorders());
    for (int i = 0; i < 24; i++) {
        int linear = i / 12, axes = i / 4 % 3 + 1, kind = i % 4;
        SDL_GPUFilter filter = linear ? SDL_GPU_FILTER_LINEAR : SDL_GPU_FILTER_NEAREST;
        SDL_GPUSamplerCreateInfo ci = {.min_filter = filter, .mag_filter = filter, .props = SDL_CreateProperties(),
            .address_mode_u = axes & 1 ? SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE : SDL_GPU_SAMPLERADDRESSMODE_REPEAT,
            .address_mode_v = axes & 2 ? SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE : SDL_GPU_SAMPLERADDRESSMODE_REPEAT};
        CHECK(SDL_SetNumberProperty(ci.props, "RESOT.sampler.border", sands_border_property((uint32_t)kind, axes & 1, axes & 2)));
        borders[linear][axes - 1][kind] = SDL_CreateGPUSampler(dev, &ci);
        CHECK(borders[linear][axes - 1][kind]);
        SDL_DestroyProperties(ci.props);
    }
    SDL_GPUTexture *tex = SDL_CreateGPUTexture(dev, &(SDL_GPUTextureCreateInfo){ .format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM,
        .usage = SDL_GPU_TEXTUREUSAGE_SAMPLER, .width = S, .height = S, .layer_count_or_depth = 1, .num_levels = 1 });
    SDL_GPUTexture *target = SDL_CreateGPUTexture(dev, &(SDL_GPUTextureCreateInfo){ .format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM,
        .usage = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET, .width = S, .height = S, .layer_count_or_depth = 1, .num_levels = 1 });
    SDL_GPUTransferBuffer *up = SDL_CreateGPUTransferBuffer(dev, &(SDL_GPUTransferBufferCreateInfo){
        .usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD, .size = S * S * 4 });
    SDL_GPUTransferBuffer *down = SDL_CreateGPUTransferBuffer(dev, &(SDL_GPUTransferBufferCreateInfo){
        .usage = SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD, .size = S * S * 4 });
    CHECK(sampler && tex && target && up && down);
    uint32_t *noise = SDL_MapGPUTransferBuffer(dev, up, false);
    CHECK(noise);
    for (int i = 0; i < S * S; i++) noise[i] = rnd();
    SDL_UnmapGPUTransferBuffer(dev, up);
    SDL_GPUCommandBuffer *cmd = SDL_AcquireGPUCommandBuffer(dev);
    SDL_GPUCopyPass *copy = SDL_BeginGPUCopyPass(cmd);
    SDL_UploadToGPUTexture(copy, &(SDL_GPUTextureTransferInfo){ .transfer_buffer = up },
                           &(SDL_GPUTextureRegion){ .texture = tex, .w = S, .h = S, .d = 1 }, false);
    SDL_EndGPUCopyPass(copy);
    CHECK(SDL_SubmitGPUCommandBuffer(cmd));

    for (int round = 0; round < 700; round++) {
        static const uint32_t factors[4][2] = {{1, 0}, {0x302, 0x303}, {1, 1}, {0x302, 1}}, finals[3] = {0x130C0300, 0xC, 0};
        uint32_t r = rnd(), f = (r >> 2) & 3;
        SandsFastState s = {
            .alpha_test = (r & 3) != 0, .alpha_func = (r & 1) ? 0x206 : 0x204,
            .mask = (r >> 4 & 3) == 0 ? 0 : (r >> 4 & 3) == 1 ? 15 : 7, .blend = f != 0, .src = factors[f][0], .dst = factors[f][1],
            .color_in = r & 0x100 ? 0x08040000 : 0x08010000, .alpha_in = r & 0x200 ? 0x18140000 : 0x18110000,
            .color_out = r & 0x400 ? 0x10C00 : 0xC00, .final0 = finals[(r >> 12) % 3],
            .textured = (r & 0x7000000) != 0, .unit_scale = (r & 0x10000) != 0, .q_is_one = (r & 0x20000) != 0,
            .opaque_texture = (r & 0xC0000) == 0,
        };
        s.shadow = s.textured && s.alpha_test && s.alpha_func == 0x204 && (r & 0x300000) == 0;
        uint32_t mode = sands_fast_mode(&s), mask = s.mask ? s.mask : 8;
        CHECK(sands_fast_valid(mode));
        if (!s.mask && !s.alpha_test) continue; /* writes neither colour nor coverage that differs */
        programs += !seen[mode]; seen[mode] = 1; states++;
        Psc pc = {0};
        pc.cw[0][0] = s.color_in; pc.cw[0][1] = s.alpha_in; pc.cw[0][2] = s.color_out;
        for (int i = 0; i < 4; i++) { pc.fac0[0][i] = (rnd() & 255) / 255.0f; pc.fogc[i] = (rnd() & 255) / 255.0f; }
        pc.ctl[1] = 1; pc.ctl[2] = s.final0; pc.atest[1] = s.alpha_func; pc.atest[2] = rnd() & 255;
        pc.atest[3] = sands_alpha_floor(s.alpha_func, pc.atest[2]);
        pc.tscale[0][0] = pc.tscale[0][1] = s.unit_scale ? 1.0f : 0.37f; pc.tscale[0][2] = (float)s.textured;
        pc.misc[2] = (uint32_t)s.opaque_texture; pc.misc[1] = (uint32_t)s.shadow; shadows += (uint32_t)s.shadow;
        /* Most opaque states sample a map with a border on one axis or both. The
         * filter's weights have 8 bits, and the shader applies them in another
         * order: on noise that is up to 2/255 before the program doubles it. An
         * alpha test would turn that into whole pixels. */
        uint32_t b = rnd(), axes = b % 3 + 1, linear = b >> 8 & 1, kind = 0;
        if (s.textured && !s.alpha_test && (b & 0x300000)) {
            uint32_t argb = colors[(b >> 12) % 3 + 1];
            kind = sands_border_kind(argb, s.opaque_texture);
            for (int i = 0; i < 4; i++) pc.border[0][i] = (argb >> (i == 3 ? 24 : 16 - 8 * i) & 255) / 255.0f;
            pc.border_info[0][0] = pc.border_info[0][1] = S;
            pc.border_info[0][2] = axes & 1 ? linear ? 1 : -1 : 0;
            pc.border_info[0][3] = axes & 2 ? linear ? 1 : -1 : 0;
            if (!kind) memset(pc.border_info, 0, sizeof pc.border_info);
            bordered += kind != 0;
        }
        float q[8] = {s.q_is_one ? 0.0f : 1.0f, 0, 0, 0, pc.fogc[0], pc.fogc[1], pc.fogc[2], 0};
        size_t bytes;
        uint32_t *code = sands_fast_specialize(fast_spirv, sizeof fast_spirv, mode);
        uint32_t *small = code ? resot_optimize_fragment(code, sizeof fast_spirv, &bytes) : NULL;
        CHECK(small);
        SDL_GPUShader *fast = shader(small, bytes, "ps_fast", 0);
        free(code); free(small);
        static uint8_t want[S * S * 4];
        for (int k = 0; k < 2; k++) {
            SDL_GPUGraphicsPipeline *pipe = SDL_CreateGPUGraphicsPipeline(dev, &(SDL_GPUGraphicsPipelineCreateInfo){
                .vertex_shader = k ? lean[(mode & SANDS_FAST_FOG) != 0] : vs, .fragment_shader = k ? fast : simple[s.alpha_test],
                .primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLESTRIP,
                .target_info = { .num_color_targets = 1, .color_target_descriptions = &(SDL_GPUColorTargetDescription){
                    .format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, .blend_state = {
                        .enable_blend = s.blend, .enable_color_write_mask = true, .color_write_mask = (Uint8)mask,
                        .color_blend_op = SDL_GPU_BLENDOP_ADD, .alpha_blend_op = SDL_GPU_BLENDOP_ADD,
                        .src_color_blendfactor = s.src == 0x302 ? SDL_GPU_BLENDFACTOR_SRC_ALPHA : SDL_GPU_BLENDFACTOR_ONE,
                        .src_alpha_blendfactor = s.src == 0x302 ? SDL_GPU_BLENDFACTOR_SRC_ALPHA : SDL_GPU_BLENDFACTOR_ONE,
                        .dst_color_blendfactor = s.dst == 0x303 ? SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA : SDL_GPU_BLENDFACTOR_ONE,
                        .dst_alpha_blendfactor = s.dst == 0x303 ? SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA : SDL_GPU_BLENDFACTOR_ONE } } } });
            CHECK(pipe);
            if (k) memset(pc.border_info, 0, sizeof pc.border_info);
            /* The fast program gets noise in every word that
             * sands_fast_ps_changed does not compare. */
            Psc sent = pc;
            for (size_t w = 0; k && w < sizeof sent / 4; w++) {
                uint32_t *at = (uint32_t *)&sent + w, was = *at;
                *at = rnd();
                if (sands_fast_ps_changed(&pc, sizeof pc, &sent, mode)) { *at = was; compared++; }
                else noisy++;
            }
            cmd = SDL_AcquireGPUCommandBuffer(dev);
            SDL_PushGPUVertexUniformData(cmd, 0, q, sizeof q);
            SDL_PushGPUFragmentUniformData(cmd, 0, &sent, sizeof sent);
            SDL_GPURenderPass *pass = SDL_BeginGPURenderPass(cmd, &(SDL_GPUColorTargetInfo){ .texture = target,
                .load_op = SDL_GPU_LOADOP_CLEAR, .clear_color = {0.3f, 0.5f, 0.1f, 0.7f} }, 1, NULL);
            SDL_BindGPUGraphicsPipeline(pass, pipe);
            SDL_BindGPUFragmentSamplers(pass, 0, &(SDL_GPUTextureSamplerBinding){tex,
                                        kind ? borders[linear][axes - 1][k ? kind : 0] : sampler}, 1);
            SDL_DrawGPUPrimitives(pass, 4, 1, 0, 0);
            SDL_EndGPURenderPass(pass);
            copy = SDL_BeginGPUCopyPass(cmd);
            SDL_DownloadFromGPUTexture(copy, &(SDL_GPUTextureRegion){ .texture = target, .w = S, .h = S, .d = 1 },
                                       &(SDL_GPUTextureTransferInfo){ .transfer_buffer = down });
            SDL_EndGPUCopyPass(copy);
            CHECK(SDL_SubmitGPUCommandBuffer(cmd) && SDL_WaitForGPUIdle(dev));
            const uint8_t *got = SDL_MapGPUTransferBuffer(dev, down, false);
            CHECK(got);
            /* An alpha that lies on the test's edge to the last bit may fall on
             * either side: whole rows of the picture have one alpha. */
            uint32_t edge = 0;
            for (int i = 0; k && s.alpha_test && i < S * S; i++) {
                int far = 0;
                for (int c = 0; c < 4; c++) far |= abs(got[i * 4 + c] - want[i * 4 + c]) > 1;
                edge += (uint32_t)far;
            }
            if (edge > 2 * S) { fprintf(stderr, "mode %03x: %u pixels differ in the alpha test\n", mode, edge); return 1; }
            edges += edge != 0;
            if (!k) memcpy(want, got, sizeof want);
            else for (int i = 0; i < S * S * 4; i++) {
                size_t d = (size_t)abs(got[i] - want[i]);
                if (kind) { if (d > border_worst) border_worst = d; }
                else if (!edge) { differ += d != 0; if (d > worst) worst = d; }
                if (d > (kind ? mode & SANDS_FAST_TWICE ? 4 : 2 : 1) && !edge) {
                    fprintf(stderr, "mode %03x pixel %d channel %d: %d, general %d\n", mode, i / 4, i % 4, got[i], want[i]);
                    return 1;
                }
            }
            SDL_UnmapGPUTransferBuffer(dev, down);
            SDL_ReleaseGPUGraphicsPipeline(dev, pipe);
        }
        SDL_ReleaseGPUShader(dev, fast);
    }
    CHECK(bordered > 50 && compared && noisy > 100 * states);
    printf("fast fragment programs: %u states, %u programs, largest difference %zu/255 in %zu channels; %u with a border, %zu/255; "
           "%.1f of %zu constants needed; an alpha on the edge of its test in %u; %u with a shadow\n",
           states, programs, worst, differ, bordered, border_worst, (double)compared / states, sizeof(Psc) / 4, edges, shadows);
    return 0;
}
