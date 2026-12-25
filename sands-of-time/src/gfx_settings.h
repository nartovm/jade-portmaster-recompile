/* Granular graphics settings (decoupled from presets) for R36S / Mali-G31.
 *
 * Allows independent configuration and A/B benchmarking of every major
 * GPU/memory lever without forcing coarse 0/1/2/3 presets or a shared effect
 * resolution scaler:
 *
 *   Setting              INI ([CustomGraphics])   Env override         Values
 *   ------------------------------------------------------------------------------------------
 *   Bloom / PostFX       PostFX                   SANDS_POSTFX         -1=Auto, 0=Off, 4=Fast (1/4, no H/V blur), 2=Quarter, 1=Half, 3=Full
 *   Bloom target scale   BloomScalePercent        SANDS_BLOOM_SCALE    -1=Auto, 25, 50, 100  (legacy fallback: EffectScalePercent / SANDS_EFFECT_SCALE)
 *   Character shadows    Shadows                  SANDS_SHADOWS        -1=Auto, 0=Off, 25=25% (64x64), 50=50% (128x128), 100=100% (256x256) (legacy 1 -> 100)
 *   Texture glow         TextureGlow              SANDS_GLOW           -1=Auto, 0=Off, 1=On
 *   Max world tex size   MaxTextureSize           SANDS_TEX_MAX        64, 128, 256, 0=Native
 *   Texture filter       TextureFilter            SANDS_TEX_FILTER     1=Bilinear, 2=Trilinear
 *   Mipmaps              Mipmaps                  SANDS_MIPMAPS        0=Off, 1=On
 *   Mip LOD bias (x10)   DetailDistance (0..3)    SANDS_LOD_BIAS       -20 (-2.0, sharpest) .. 15 (+1.5), steps of 5
 *   Skip draw layers     SkipLayers               SANDS_SKIP_LAYERS    bitmask: 1=add, 2=mul, 4=alpha, 8=atest, 16=blend_noz
 *   FPS counter          ShowFPS                  SANDS_FPS            0=Off, 1=On
 *   Text size (percent)  TextSize                 SANDS_TEXT_SIZE      100 (the title's own), 110, 120, 130, 140
 *
 * All getters are C11 atomic (relaxed) so menu changes take effect live.
 */
#ifndef SANDS_GFX_SETTINGS_H
#define SANDS_GFX_SETTINGS_H

#include <stdatomic.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

typedef struct SandsGfxSettings {
    _Atomic int initialized;
    _Atomic int postfx;          /* -1=auto, 0=off, 1=half, 2=quarter, 3=full, 4=fast */
    _Atomic int bloom_scale;     /* -1=auto, 25, 50, 100 (bloom/postfx targets only) */
    _Atomic int shadows;         /* -1=auto, 0=off, 25, 50, 100 (256x256 shadow map scale) */
    _Atomic int glow;            /* -1=auto, 0=off, 1=on */
    _Atomic int tex_max;         /* 0=native, 64, 128, 256 */
    _Atomic int tex_filter;      /* 1=bilinear, 2=trilinear */
    _Atomic int mipmaps;         /* 0=off, 1=on */
    _Atomic int lod_bias_x10;    /* -20..15 in steps of 5 */
    _Atomic int skip_layers;     /* bitmask 0..31 */
    _Atomic int show_fps;        /* 0=off, 1=on */
    _Atomic int text_size;       /* 100..140 percent (text_size.inc) */
    _Atomic uint32_t tex_gen;    /* bumped when tex_max or mipmaps change */
    /* Env-override flags so CLI benchmarks stay authoritative over INI. */
    int env_postfx, env_bloom_scale, env_shadows, env_glow;
    int env_tex_max, env_tex_filter, env_mipmaps, env_lod_bias, env_skip_layers, env_show_fps, env_text_size;
} SandsGfxSettings;

/* Defined once in options_android.c (or test harness). */
extern SandsGfxSettings g_sands_gfx;

static inline int sands_gfx_clamp_postfx(int v) { return (v >= -1 && v <= 4) ? v : -1; }
static inline int sands_gfx_clamp_eff(int v) { return (v == -1 || v == 25 || v == 50 || v == 100) ? v : -1; }
static inline int sands_gfx_clamp_shadows(int v) {
    if (v == 1) return 100; /* legacy boolean On -> 100% (256x256) */
    return (v == -1 || v == 0 || v == 25 || v == 50 || v == 100) ? v : -1;
}
static inline int sands_gfx_clamp_tri(int v) { return (v >= -1 && v <= 1) ? v : -1; }
static inline int sands_gfx_clamp_texmax(int v) { return (v == 0 || v == 64 || v == 128 || v == 256) ? v : 0; }
static inline int sands_gfx_clamp_filter(int v) { return v == 0 || v == 1 ? 1 : 2; }   /* 0 was Nearest */
static inline int sands_gfx_clamp_lod(int v) { return v < -20 ? -20 : v > 15 ? 15 : v; }

/* Detail distance: Low, Medium, High, Max, as a shift of the mip level. High is
 * the title's own choice. Every step keeps its mip chain: without one, as the
 * old Max was, distant textures shimmer. A sharper level costs the GPU 1-2 ms a
 * frame, so only a title that needs it has a ladder of its own. */
#ifndef SANDS_DETAIL_BIAS
#define SANDS_DETAIL_BIAS { 10, 5, 0, -10 }
#endif
static inline int sands_detail_bias(int level)
{
    static const int bias[4] = SANDS_DETAIL_BIAS;
    return bias[level < 0 ? 0 : level > 3 ? 3 : level];
}
static inline int sands_detail_level(int b)
{
    int i, best = 0;
    for (i = 1; i < 4; i++) if (abs(sands_detail_bias(i) - b) < abs(sands_detail_bias(best) - b)) best = i;
    return best;
}
/* The level kept in the file, or the nearest to what an older file asked for. */
static inline int sands_detail_saved(int level, int mipmaps, int old_bias)
{
    if (level >= 0) return sands_detail_bias(level);
    return sands_detail_bias(!mipmaps ? 3 : old_bias >= 15 ? 0 : old_bias >= 5 ? 1 : 2);
}
static inline int sands_gfx_clamp_text(int v) { return v < 100 ? 100 : v > 140 ? 140 : v / 10 * 10; }

static inline void sands_gfx_init_defaults(void)
{
    int expected = 0;
    if (!atomic_compare_exchange_strong(&g_sands_gfx.initialized, &expected, 1))
        return;
    atomic_store_explicit(&g_sands_gfx.postfx, -1, memory_order_relaxed);
    atomic_store_explicit(&g_sands_gfx.bloom_scale, -1, memory_order_relaxed);
    atomic_store_explicit(&g_sands_gfx.shadows, -1, memory_order_relaxed);
    atomic_store_explicit(&g_sands_gfx.glow, -1, memory_order_relaxed);
    atomic_store_explicit(&g_sands_gfx.tex_max, 0, memory_order_relaxed);
    atomic_store_explicit(&g_sands_gfx.tex_filter, 2, memory_order_relaxed);
    atomic_store_explicit(&g_sands_gfx.mipmaps, 1, memory_order_relaxed);
    atomic_store_explicit(&g_sands_gfx.lod_bias_x10, sands_detail_bias(2), memory_order_relaxed);
    atomic_store_explicit(&g_sands_gfx.skip_layers, 0, memory_order_relaxed);
    atomic_store_explicit(&g_sands_gfx.show_fps, 1, memory_order_relaxed);
    atomic_store_explicit(&g_sands_gfx.text_size, 120, memory_order_relaxed);
    atomic_store_explicit(&g_sands_gfx.tex_gen, 1, memory_order_relaxed);

    const char *e;
    if ((e = getenv("SANDS_POSTFX")) && e[0]) {
        g_sands_gfx.env_postfx = 1;
        atomic_store_explicit(&g_sands_gfx.postfx, sands_gfx_clamp_postfx(atoi(e)), memory_order_relaxed);
    }
    if ((e = getenv("SANDS_BLOOM_SCALE")) && e[0]) {
        g_sands_gfx.env_bloom_scale = 1;
        atomic_store_explicit(&g_sands_gfx.bloom_scale, sands_gfx_clamp_eff(atoi(e)), memory_order_relaxed);
    } else if ((e = getenv("SANDS_EFFECT_SCALE")) && e[0]) {
        g_sands_gfx.env_bloom_scale = 1;
        atomic_store_explicit(&g_sands_gfx.bloom_scale, sands_gfx_clamp_eff(atoi(e)), memory_order_relaxed);
    }
    if ((e = getenv("SANDS_SHADOWS")) && e[0]) {
        g_sands_gfx.env_shadows = 1;
        atomic_store_explicit(&g_sands_gfx.shadows, sands_gfx_clamp_shadows(atoi(e)), memory_order_relaxed);
    }
    if ((e = getenv("SANDS_GLOW")) && e[0]) {
        g_sands_gfx.env_glow = 1;
        atomic_store_explicit(&g_sands_gfx.glow, sands_gfx_clamp_tri(atoi(e)), memory_order_relaxed);
    }
    if ((e = getenv("SANDS_TEX_MAX")) && e[0]) {
        g_sands_gfx.env_tex_max = 1;
        atomic_store_explicit(&g_sands_gfx.tex_max, sands_gfx_clamp_texmax(atoi(e)), memory_order_relaxed);
    }
    if ((e = getenv("SANDS_TEX_FILTER")) && e[0]) {
        g_sands_gfx.env_tex_filter = 1;
        atomic_store_explicit(&g_sands_gfx.tex_filter, sands_gfx_clamp_filter(atoi(e)), memory_order_relaxed);
    }
    if ((e = getenv("SANDS_MIPMAPS")) && e[0]) {
        g_sands_gfx.env_mipmaps = 1;
        atomic_store_explicit(&g_sands_gfx.mipmaps, atoi(e) != 0 ? 1 : 0, memory_order_relaxed);
    }
    if ((e = getenv("SANDS_LOD_BIAS")) && e[0]) {
        g_sands_gfx.env_lod_bias = 1;
        atomic_store_explicit(&g_sands_gfx.lod_bias_x10, sands_gfx_clamp_lod(atoi(e)), memory_order_relaxed);
    }
    if ((e = getenv("SANDS_SKIP_LAYERS")) && e[0]) {
        g_sands_gfx.env_skip_layers = 1;
        atomic_store_explicit(&g_sands_gfx.skip_layers, atoi(e) & 31, memory_order_relaxed);
    }
    if ((e = getenv("SANDS_FPS")) && e[0] == '0') {
        g_sands_gfx.env_show_fps = 1;
        atomic_store_explicit(&g_sands_gfx.show_fps, 0, memory_order_relaxed);
    }
    if ((e = getenv("SANDS_TEXT_SIZE")) && e[0]) {
        g_sands_gfx.env_text_size = 1;
        atomic_store_explicit(&g_sands_gfx.text_size, sands_gfx_clamp_text(atoi(e)), memory_order_relaxed);
    }
}

/* Effective policy queries combining explicit setting with fallback preset. */
static inline int sands_gfx_postfx_enabled(int preset)
{
    int v;
    sands_gfx_init_defaults();
    v = atomic_load_explicit(&g_sands_gfx.postfx, memory_order_relaxed);
    return v < 0 ? (preset != 0) : (v != 0);
}

/* Returns 0=full-size bloom composites, 2=half-size, 4=quarter-size. */
static inline int sands_gfx_bloom_divisor(int preset)
{
    int v;
    const char *e;
    sands_gfx_init_defaults();
    v = atomic_load_explicit(&g_sands_gfx.postfx, memory_order_relaxed);
    if (v == 1) return 2;
    if (v == 2 || v == 4) return 4;
    if (v == 3) return 0;
    if (v == 0) return 0;
    /* Auto: honor legacy SANDS_HALF_BLOOM=0, otherwise half-size (div 2). */
    e = getenv("SANDS_HALF_BLOOM");
    if (e && e[0] == '0') return 0;
    (void)preset;
    return 2;
}

/* Returns 0 when ping-pong same-size H+V bloom blur passes are skipped (PostFX=4
 * "Fast" or SANDS_BLOOM_BLUR=0), cutting 10 render passes/frame while keeping
 * all 6 bilinearly-downsampled bloom mip levels intact. */
static inline int sands_gfx_bloom_blur_enabled(int preset)
{
    static int env_checked = 0, env_val = -1;
    int v;
    sands_gfx_init_defaults();
    if (!env_checked) {
        const char *e = getenv("SANDS_BLOOM_BLUR");
        if (e && e[0]) env_val = atoi(e) != 0 ? 1 : 0;
        env_checked = 1;
    }
    if (env_val >= 0) return env_val;
    v = atomic_load_explicit(&g_sands_gfx.postfx, memory_order_relaxed);
    (void)preset;
    return v != 4;
}

/* Per-effect auxiliary target resolution scale:
 * - Character shadow map (256x256): controlled independently by Shadows (Off/25/50/100).
 * - Bloom / postfx pyramid (320x240..40x30): controlled independently by Bloom scale (25/50/100). */
static inline unsigned sands_gfx_effect_percent(int preset, uint32_t w, uint32_t h)
{
    int v;
    sands_gfx_init_defaults();
    if (w < 40 || h < 30 || w >= 640 || h > 512) return 100;
    if (w == 256 && h == 256) {
        v = atomic_load_explicit(&g_sands_gfx.shadows, memory_order_relaxed);
        if (v == 25 || v == 50 || v == 100) return (unsigned)v;
        if (v == 0) return 25u;
        return preset == 0 ? 25u : preset == 1 ? 50u : 100u;
    }
    v = atomic_load_explicit(&g_sands_gfx.bloom_scale, memory_order_relaxed);
    if (v > 0) return (unsigned)v;
    return preset == 0 ? 25u : preset == 1 ? 50u : 100u;
}

static inline int sands_gfx_shadows_enabled(int preset)
{
    int v;
    sands_gfx_init_defaults();
    v = atomic_load_explicit(&g_sands_gfx.shadows, memory_order_relaxed);
    return v < 0 ? (preset != 1) : (v != 0);
}

static inline int sands_gfx_glow_enabled(int preset)
{
    int v;
    sands_gfx_init_defaults();
    v = atomic_load_explicit(&g_sands_gfx.glow, memory_order_relaxed);
    return v < 0 ? (preset == 3) : (v != 0);
}

static inline int sands_gfx_tex_max(void)
{
    sands_gfx_init_defaults();
    return atomic_load_explicit(&g_sands_gfx.tex_max, memory_order_relaxed);
}

static inline int sands_gfx_tex_filter(void)
{
    sands_gfx_init_defaults();
    return atomic_load_explicit(&g_sands_gfx.tex_filter, memory_order_relaxed);
}

static inline int sands_gfx_mipmaps_enabled(void)
{
    sands_gfx_init_defaults();
    return atomic_load_explicit(&g_sands_gfx.mipmaps, memory_order_relaxed);
}

static inline int sands_gfx_lod_bias_x10(void)
{
    sands_gfx_init_defaults();
    return atomic_load_explicit(&g_sands_gfx.lod_bias_x10, memory_order_relaxed);
}

static inline int sands_gfx_skip_layers(void)
{
    sands_gfx_init_defaults();
    return atomic_load_explicit(&g_sands_gfx.skip_layers, memory_order_relaxed);
}

static inline int sands_gfx_show_fps(void)
{
    sands_gfx_init_defaults();
    return atomic_load_explicit(&g_sands_gfx.show_fps, memory_order_relaxed);
}

static inline uint32_t sands_gfx_tex_gen(void)
{
    sands_gfx_init_defaults();
    return atomic_load_explicit(&g_sands_gfx.tex_gen, memory_order_relaxed);
}

/* 2x2 box-filter downsampler for BGRA/RGBA8888 textures (preserves alpha).
 * Iteratively halves width/height while either exceeds max_dim (min 16px). */
static inline uint32_t *sands_gfx_downsample(uint32_t *px, uint32_t *pw, uint32_t *ph, int max_dim)
{
    uint32_t w = *pw, h = *ph;
    if (!px || max_dim <= 0) return px;
    while ((w > (uint32_t)max_dim || h > (uint32_t)max_dim) && w >= 16 && h >= 16) {
        uint32_t nw = w > 1 ? (w >> 1) : 1;
        uint32_t nh = h > 1 ? (h >> 1) : 1;
        uint32_t *dst = (uint32_t *)malloc((size_t)nw * nh * 4u);
        if (!dst) break;
        for (uint32_t y = 0; y < nh; y++) {
            uint32_t y0 = y * 2, y1 = (y0 + 1 < h) ? (y0 + 1) : y0;
            const uint32_t *r0 = px + (size_t)y0 * w;
            const uint32_t *r1 = px + (size_t)y1 * w;
            uint32_t *out = dst + (size_t)y * nw;
            for (uint32_t x = 0; x < nw; x++) {
                uint32_t x0 = x * 2, x1 = (x0 + 1 < w) ? (x0 + 1) : x0;
                uint32_t p00 = r0[x0], p10 = r0[x1], p01 = r1[x0], p11 = r1[x1];
                uint32_t rb = (((p00 & 0x00FF00FFu) + (p10 & 0x00FF00FFu) +
                                (p01 & 0x00FF00FFu) + (p11 & 0x00FF00FFu) + 0x00020002u) >> 2) & 0x00FF00FFu;
                uint32_t ag = ((((p00 >> 8) & 0x00FF00FFu) + ((p10 >> 8) & 0x00FF00FFu) +
                                ((p01 >> 8) & 0x00FF00FFu) + ((p11 >> 8) & 0x00FF00FFu) + 0x00020002u) >> 2) & 0x00FF00FFu;
                out[x] = rb | (ag << 8);
            }
        }
        free(px);
        px = dst;
        w = nw;
        h = nh;
    }
    *pw = w;
    *ph = h;
    return px;
}

#endif /* SANDS_GFX_SETTINGS_H */
