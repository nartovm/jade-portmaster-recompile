/* level.h: the quads of the title's bloom chain are recognised, and ps_level
 * and ps_bright on Vulkan paint what the title's passes paint one after
 * another, each with its own rounding to eight bits. */
#include <SDL3/SDL.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include "border.h"
#include "fast_test_shaders.h"
#define CHECK(x) do { if (!(x)) { fprintf(stderr, "%d %s: %s\n", __LINE__, #x, SDL_GetError()); exit(1); } } while (0)
typedef struct { float pos[4], d0[4], d1[4], fog[4], tex[4][4]; } Nv2aVshOutput;
typedef struct {
    uint32_t cw[8][4]; float fac0[8][4], fac1[8][4];
    uint32_t ctl[4], atest[4]; float finc0[4], finc1[4], fogc[4];
    float tscale[4][4]; uint32_t misc[4]; float border[4][4], border_info[4][4];
} HwPsConst;
#include "level.h"
bool SDLCALL RESOT_SamplerBorders(void); /* sdl-border.patch */
uint32_t *resot_compile_vertex(const char *, size_t *);

static uint32_t seed = 5;
static uint32_t rnd(void) { seed ^= seed << 13; seed ^= seed >> 17; seed ^= seed << 5; return seed; }

/* ---- what the executor recognises ---- */
static void quad(Nv2aVshOutput v[4], float w, float h, float scale, float across, float down)
{
    static const float corner[4][2] = {{0, 0}, {1, 0}, {1, 1}, {0, 1}};
    memset(v, 0, 4 * sizeof *v);
    for (int i = 0; i < 4; i++) {
        float x = corner[i][0] * w, y = corner[i][1] * h;
        v[i].pos[0] = x + 0.03125f; v[i].pos[1] = y + 0.03125f; v[i].pos[3] = 1;
        for (int k = 0; k < 4; k++) {
            v[i].tex[k][0] = x * scale + across * (float)(k - 1); v[i].tex[k][1] = y * scale + down * (float)(k - 1);
            v[i].tex[k][3] = 1;
        }
    }
}
static HwPsConst blur_state(void)
{
    static const uint32_t word[5][4] = { /* from a frame of map 1301 */
        {0xC1C8C2C9, 0xD1D8D2D9, 0x00010C00, 0x00010C00}, {0xC1CA00CB, 0xD1DA10DB, 0x00010D00, 0x00010D00},
        {0xCC20C140, 0xDC30D150, 0x00000C00, 0x00000C00}, {0xCD20C140, 0xDD30D150, 0x00000D00, 0x00000D00},
        {0x0C200D20, 0x1C301D30, 0x00030C00, 0x00030C00}};
    HwPsConst p = {.ctl = {0x11105, 0x421, 0xC, 0x1C80}, .misc = {1}};
    memcpy(p.cw, word, sizeof word);
    for (int c = 0; c < 4; c++) { p.fac0[0][c] = p.fac1[0][c] = p.fac0[1][c] = 0x5C / 255.0f; p.fac0[2][c] = p.fac0[3][c] = 1 / 255.0f; }
    for (int k = 0; k < 3; k++) p.tscale[k][2] = 1;
    return p;
}
static void logic(void)
{
    static const unsigned level[6][2] = {{320, 240}, {160, 120}, {80, 60}, {40, 30}, {20, 15}, {10, 7}};
    Nv2aVshOutput v[4];
    float k, e;
    for (int i = 0; i < 6; i++) {
        float w = (float)level[i][0], h = (float)level[i][1];
        quad(v, w, i == 5 ? 7.5f : h, 2, 0, 0); CHECK(sands_level_kind(v, 0.03125f, 0.03125f) == SANDS_LEVEL_HALF);
        quad(v, w, h, 1, 1, 0); CHECK(sands_level_kind(v, 0.03125f, 0.03125f) == SANDS_LEVEL_ACROSS);
        quad(v, w, h, 1, 0, 1); CHECK(sands_level_kind(v, 0.03125f, 0.03125f) == SANDS_LEVEL_DOWN);
        quad(v, w, h, 1, 0, 0); CHECK(!sands_level_kind(v, 0.03125f, 0.03125f));      /* a copy */
        quad(v, w, h, 1, -1, 0); CHECK(!sands_level_kind(v, 0.03125f, 0.03125f));     /* the halves are not alike: order counts */
        quad(v, w, h, 1, 2, 0); CHECK(!sands_level_kind(v, 0.03125f, 0.03125f));
        quad(v, w, h, 1, 1, 0); v[2].tex[1][3] = 2; CHECK(!sands_level_kind(v, 0.03125f, 0.03125f));
        CHECK(sands_level_percent(25, level[i][0], level[i][1]) == (i ? 100u : 50u));
        CHECK(sands_level_percent(100, level[i][0], level[i][1]) == 100);
    }
    CHECK(sands_level_percent(25, 256, 256) == 25 && sands_level_percent(50, 640, 480) == 50 && sands_level_percent(25, 160, 160) == 25);
    HwPsConst p = blur_state();
    CHECK(sands_level_blurs(&p, &k, &e) && k == 0x5C / 255.0f && e == 1 / 255.0f);
    for (int i = 0; i < 200; i++) {                                                   /* any other state is left alone */
        p = blur_state();
        if (i < 160) ((uint32_t *)p.cw)[rnd() % 20] ^= 1u << (rnd() & 31);
        else if (i < 170) p.fac0[rnd() % 4][rnd() & 3] += 0.01f;
        else if (i < 180) p.border_info[1 + rnd() % 2][2 + (rnd() & 1)] = 1;
        else if (i < 190) p.misc[1 + (rnd() & 1)] = 1u << rnd() % 3;
        else p.tscale[rnd() % 3][2] = 0;
        CHECK(!sands_level_blurs(&p, &k, &e));
    }
    HwPsConst c = {.ctl = {1, 1, 0xC, 0x1C80}, .cw = {{0x08040000, 0x18140000, 0x00010C00, 0x00000C00}}, .tscale = {{1, 1, 1}}};
    CHECK(sands_level_copies(&c) && !sands_level_copies(&p));
    c.ctl[0] = c.ctl[3] = c.cw[0][3] = 0; CHECK(sands_level_copies(&c));                /* as the one-stage path fills it */
    c.cw[0][2] = 0xc00; CHECK(!sands_level_copies(&c));
    CHECK(sands_composite_samplers(2) == 2 && sands_composite_samplers(4) == 4 && sands_composite_samplers(SANDS_COMPOSITE_LEVEL) == 1 &&
          sands_composite_samplers(SANDS_COMPOSITE_BRIGHT) == 1);
}

/* ---- the title's passes, in eight bits ---- */
typedef struct { int w, h; uint8_t (*px)[4]; } Picture;
static Picture picture(int w, int h) { return (Picture){w, h, calloc((size_t)(w * h), 4)}; }
static float at(const Picture *p, int x, int y, int c, int border)
{
    if (border && (x < 0 || y < 0 || x >= p->w || y >= p->h)) return 0;
    x = x < 0 ? 0 : x >= p->w ? p->w - 1 : x; y = y < 0 ? 0 : y >= p->h ? p->h - 1 : y;
    return p->px[y * p->w + x][c] / 255.0f;
}
static uint8_t unorm(float v) { return (uint8_t)(v <= 0 ? 0 : v >= 1 ? 255 : v * 255 + 0.5f); }
static float limit(float v) { return v < -1 ? -1 : v > 1 ? 1 : v; }
static Picture halve(const Picture *s, int w, int h, const float d0[4], int bright)
{
    Picture d = picture(w, h);
    for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) {
        float t[4];
        for (int c = 0; c < 4; c++) {
            t[c] = (at(s, 2 * x, 2 * y, c, 0) + at(s, 2 * x + 1, 2 * y, c, 0) + at(s, 2 * x, 2 * y + 1, c, 0) + at(s, 2 * x + 1, 2 * y + 1, c, 0)) / 4;
            t[c] = limit((c < 3 ? 2 : 1) * t[c] * d0[c]);
        }
        for (int c = 0; c < 4; c++) d.px[y * w + x][c] = unorm(bright ? t[c] * t[3] : t[c]);
    }
    return d;
}
static Picture blur(const Picture *s, int dx, int dy)
{
    const float k = 0x5C / 255.0f, e = 1 / 255.0f;
    Picture d = picture(s->w, s->h);
    for (int y = 0; y < s->h; y++) for (int x = 0; x < s->w; x++) for (int c = 0; c < 4; c++) {
        float r0 = limit(2 * (k * at(s, x - dx, y - dy, c, 1) + k * at(s, x, y, c, 1)));
        float r1 = limit(2 * k * at(s, x + dx, y + dy, c, 1));
        r0 = limit(r0 - e); r1 = limit(r1 - e);
        d.px[y * s->w + x][c] = unorm((r0 + r1) / 2);
    }
    return d;
}

/* ---- the new programs ---- */
static SDL_GPUDevice *dev;
static SDL_GPUShader *shader(const void *code, size_t size, const char *entry, int vertex)
{
    SDL_GPUShader *s = SDL_CreateGPUShader(dev, &(SDL_GPUShaderCreateInfo){ .code = code, .code_size = size, .entrypoint = entry,
        .format = SDL_GPU_SHADERFORMAT_SPIRV, .stage = vertex ? SDL_GPU_SHADERSTAGE_VERTEX : SDL_GPU_SHADERSTAGE_FRAGMENT,
        .num_samplers = vertex ? 0 : 1, .num_uniform_buffers = 1 });
    CHECK(s);
    return s;
}
static SDL_GPUGraphicsPipeline *pipeline(SDL_GPUShader *vs, SDL_GPUShader *ps)
{
    SDL_GPUGraphicsPipeline *p = SDL_CreateGPUGraphicsPipeline(dev, &(SDL_GPUGraphicsPipelineCreateInfo){
        .vertex_shader = vs, .fragment_shader = ps, .primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLESTRIP,
        .target_info = { .num_color_targets = 1, .color_target_descriptions = &(SDL_GPUColorTargetDescription){ .format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM } } });
    CHECK(p);
    return p;
}
static SDL_GPUTexture *image(int w, int h, SDL_GPUTextureUsageFlags usage)
{
    SDL_GPUTexture *t = SDL_CreateGPUTexture(dev, &(SDL_GPUTextureCreateInfo){ .format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, .usage = usage,
        .width = (Uint32)w, .height = (Uint32)h, .layer_count_or_depth = 1, .num_levels = 1 });
    CHECK(t);
    return t;
}
static const char *vertex_source =
    "#version 450\n"
    "layout(std140,set=1,binding=0) uniform U { vec4 size; vec4 color; };\n"
    "layout(location=0) out vec4 out_d0; layout(location=1) out vec4 out_d1; layout(location=2) out vec4 out_fog;\n"
    "layout(location=3) out vec4 out_t0; layout(location=4) out vec4 out_t1; layout(location=5) out vec4 out_t2; layout(location=6) out vec4 out_t3;\n"
    "void main() { vec2 p = vec2(gl_VertexIndex & 1, gl_VertexIndex >> 1);\n"
    "gl_Position = vec4(p.x * 2.0 - 1.0, 1.0 - p.y * 2.0, 0.0, 1.0); out_d0 = color; out_d1 = out_fog = vec4(1);\n"
    "out_t0 = out_t1 = out_t2 = out_t3 = vec4(p * size.xy, 0, 1); }\n";

/* s in an image `pitch` wide, painted by one draw into w x h texels that span tw x th of its own. */
static Picture paint(SDL_GPUGraphicsPipeline *pipe, SDL_GPUSampler *sampler, const Picture *s, int pitch, int w, int h, int tw, int th, const float d0[4])
{
    Picture d = picture(w, h);
    SDL_GPUTexture *source = image(pitch, s->h, SDL_GPU_TEXTUREUSAGE_SAMPLER), *target = image(w, h, SDL_GPU_TEXTUREUSAGE_COLOR_TARGET);
    SDL_GPUTransferBuffer *up = SDL_CreateGPUTransferBuffer(dev, &(SDL_GPUTransferBufferCreateInfo){ .usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD, .size = (Uint32)(pitch * s->h * 4) }),
        *down = SDL_CreateGPUTransferBuffer(dev, &(SDL_GPUTransferBufferCreateInfo){ .usage = SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD, .size = (Uint32)(w * h * 4) });
    uint8_t *row = SDL_MapGPUTransferBuffer(dev, up, false);
    CHECK(row);
    memset(row, 0, (size_t)(pitch * s->h * 4));
    for (int y = 0; y < s->h; y++) memcpy(row + y * pitch * 4, s->px[y * s->w], (size_t)s->w * 4);
    SDL_UnmapGPUTransferBuffer(dev, up);
    HwPsConst pc = {.tscale = {{1.0f / (float)pitch, 1.0f / (float)s->h, 1}}, .fac0 = {{0}, {0x5C / 255.0f, 1 / 255.0f, (float)th / (float)s->h}}};
    float u[8] = {(float)tw, (float)th, 0, 0, d0[0], d0[1], d0[2], d0[3]};
    SDL_GPUCommandBuffer *cmd = SDL_AcquireGPUCommandBuffer(dev);
    SDL_GPUCopyPass *copy = SDL_BeginGPUCopyPass(cmd);
    SDL_UploadToGPUTexture(copy, &(SDL_GPUTextureTransferInfo){ .transfer_buffer = up }, &(SDL_GPUTextureRegion){ .texture = source, .w = (Uint32)pitch, .h = (Uint32)s->h, .d = 1 }, false);
    SDL_EndGPUCopyPass(copy);
    SDL_PushGPUVertexUniformData(cmd, 0, u, sizeof u);
    SDL_PushGPUFragmentUniformData(cmd, 0, &pc, sizeof pc);
    SDL_GPURenderPass *pass = SDL_BeginGPURenderPass(cmd, &(SDL_GPUColorTargetInfo){ .texture = target, .load_op = SDL_GPU_LOADOP_CLEAR }, 1, NULL);
    SDL_BindGPUGraphicsPipeline(pass, pipe);
    SDL_BindGPUFragmentSamplers(pass, 0, &(SDL_GPUTextureSamplerBinding){source, sampler}, 1);
    SDL_DrawGPUPrimitives(pass, 4, 1, 0, 0);
    SDL_EndGPURenderPass(pass);
    copy = SDL_BeginGPUCopyPass(cmd);
    SDL_DownloadFromGPUTexture(copy, &(SDL_GPUTextureRegion){ .texture = target, .w = (Uint32)w, .h = (Uint32)h, .d = 1 }, &(SDL_GPUTextureTransferInfo){ .transfer_buffer = down });
    SDL_EndGPUCopyPass(copy);
    CHECK(SDL_SubmitGPUCommandBuffer(cmd) && SDL_WaitForGPUIdle(dev));
    const void *got = SDL_MapGPUTransferBuffer(dev, down, false);
    CHECK(got);
    memcpy(d.px, got, (size_t)(w * h * 4));
    SDL_UnmapGPUTransferBuffer(dev, down);
    SDL_ReleaseGPUTexture(dev, source); SDL_ReleaseGPUTexture(dev, target);
    SDL_ReleaseGPUTransferBuffer(dev, up); SDL_ReleaseGPUTransferBuffer(dev, down);
    return d;
}

typedef struct { int worst; double sum, off; size_t n; } Gap;
static void gap(Gap *g, const Picture *got, const Picture *want, int allowed, const char *what)
{
    for (int i = 0; i < got->w * got->h; i++) for (int c = 0; c < 4; c++) {
        int d = got->px[i][c] - want->px[i][c];
        if (abs(d) > g->worst) g->worst = abs(d);
        g->sum += d; g->off += abs(d); g->n++;
        if (abs(d) > allowed) {
            fprintf(stderr, "%s %dx%d, texel %d,%d channel %d: %d, the title's passes %d\n", what, got->w, got->h, i % got->w, i / got->w, c, got->px[i][c], want->px[i][c]);
            exit(1);
        }
    }
}

int main(void)
{
    static const int level[5][3] = {{320, 160, 120}, {160, 80, 60}, {80, 40, 30}, {48, 20, 15}, {32, 10, 7}}; /* source pitch, target */
    static const float gray[4] = {128 / 255.0f, 128 / 255.0f, 128 / 255.0f, 1};
    size_t vbytes;
    Gap blurred = {0}, bright = {0};
    logic();
    CHECK(SDL_Init(SDL_INIT_VIDEO));
    dev = SDL_CreateGPUDevice(SDL_GPU_SHADERFORMAT_SPIRV, false, "vulkan");
    CHECK(dev && RESOT_SamplerBorders());
    uint32_t *vcode = resot_compile_vertex(vertex_source, &vbytes);
    CHECK(vcode);
    SDL_GPUShader *vs = shader(vcode, vbytes, "main", 1);
    SDL_GPUGraphicsPipeline *level_pipe = pipeline(vs, shader(level_spirv, sizeof level_spirv, "ps_level", 0)),
        *bright_pipe = pipeline(vs, shader(bright_spirv, sizeof bright_spirv, "ps_bright", 0));
    SDL_GPUSampler *sampler[2];
    for (int border = 0; border < 2; border++) {
        SDL_GPUSamplerCreateInfo ci = {.min_filter = SDL_GPU_FILTER_LINEAR, .mag_filter = SDL_GPU_FILTER_LINEAR,
            .address_mode_u = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE, .address_mode_v = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE};
        if (border) { ci.props = SDL_CreateProperties(); CHECK(SDL_SetNumberProperty(ci.props, "RESOT.sampler.border", sands_border_property(1, 1, 1))); }
        CHECK((sampler[border] = SDL_CreateGPUSampler(dev, &ci)));
    }
    for (int round = 0; round < 60; round++) {
        const int l = round % 5, w = level[l][1], h = level[l][2], kind = round / 5 % 4;
        Picture s = picture(w * 2, l == 4 ? 15 : h * 2);
        for (int i = 0; i < s.w * s.h; i++) {
            int x = i % s.w, y = i / s.w;
            for (int c = 0; c < 4; c++)                 /* noise, a ramp, thin bright lines, small lamps */
                s.px[i][c] = (uint8_t)(kind == 0 ? rnd() & 255 : kind == 1 ? (x * 255 / s.w + c * y * 60 / s.h) & 255 :
                                       kind == 2 ? ((x + y / 3) % 11 == 0 ? 255 : 12 * c) : ((x / 6 + y / 6) % 5 == 0 ? 250 - 9 * c : 3));
        }
        Picture a = halve(&s, w, h, gray, 0), b = blur(&a, 1, 0), want = blur(&b, 0, 1);
        Picture got = paint(level_pipe, sampler[1], &s, level[l][0], w, h, w * 2, h * 2, gray);
        gap(&blurred, &got, &want, 3, "level");
        free(a.px); free(b.px); free(want.px); free(got.px);
        if (l < 2) {                                    /* the frame: 4x4 pixels for each texel */
            const int fw = w * 2, fh = h * 2;
            Picture full = halve(&s, fw / 2, fh / 2, gray, 1), half = picture(fw / 4, fh / 4);
            for (int i = 0; i < half.w * half.h; i++) for (int c = 0; c < 4; c++) {
                int x = i % half.w * 2, y = i / half.w * 2;
                half.px[i][c] = unorm((at(&full, x, y, c, 0) + at(&full, x + 1, y, c, 0) + at(&full, x, y + 1, c, 0) + at(&full, x + 1, y + 1, c, 0)) / 4);
            }
            got = paint(bright_pipe, sampler[0], &s, fw, half.w, half.h, fw, fh, gray);
            gap(&bright, &got, &half, 2, "first level");
            free(got.px); free(full.px); free(half.px);
        }
        free(s.px);
    }
    printf("bloom levels in one pass: at most %d/255 from the title's three, %.2f on average, bias %+.3f (%s)\n",
           blurred.worst, blurred.off / (double)blurred.n, blurred.sum / (double)blurred.n, SDL_GetGPUDeviceDriver(dev));
    printf("the first level by four samples: at most %d/255 from the title's own at half its size, bias %+.3f\n",
           bright.worst, bright.sum / (double)bright.n);
    return 0;
}
