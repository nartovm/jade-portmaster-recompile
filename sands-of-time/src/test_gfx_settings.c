#define _POSIX_C_SOURCE 200809L
/* Host unit test for src/gfx_settings.h. */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

#include "gfx_settings.h"

SandsGfxSettings g_sands_gfx;

int main(void)
{
    uint32_t *px, w = 256, h = 128;

    /* Auto mode follows presets identically. */
    unsetenv("SANDS_POSTFX");
    unsetenv("SANDS_BLOOM_SCALE");
    unsetenv("SANDS_EFFECT_SCALE");
    unsetenv("SANDS_SHADOWS");
    unsetenv("SANDS_GLOW");
    unsetenv("SANDS_TEX_MAX");
    unsetenv("SANDS_TEX_FILTER");
    unsetenv("SANDS_MIPMAPS");
    unsetenv("SANDS_LOD_BIAS");
    unsetenv("SANDS_SKIP_LAYERS");
    unsetenv("SANDS_FPS");

    assert(sands_gfx_show_fps() == 1);
    atomic_store(&g_sands_gfx.show_fps, 0);
    assert(sands_gfx_show_fps() == 0);
    atomic_store(&g_sands_gfx.show_fps, 1);
    assert(sands_gfx_show_fps() == 1);

    assert(sands_gfx_postfx_enabled(0) == 0);
    assert(sands_gfx_postfx_enabled(1) == 1);
    assert(sands_gfx_shadows_enabled(0) == 1);
    assert(sands_gfx_shadows_enabled(1) == 0);
    assert(sands_gfx_shadows_enabled(2) == 1);
    assert(sands_gfx_glow_enabled(2) == 0);
    assert(sands_gfx_glow_enabled(3) == 1);
    assert(sands_gfx_effect_percent(0, 320, 240) == 25);
    assert(sands_gfx_effect_percent(1, 320, 240) == 50);
    assert(sands_gfx_effect_percent(2, 320, 240) == 100);
    assert(sands_gfx_effect_percent(0, 256, 256) == 25);
    assert(sands_gfx_effect_percent(2, 256, 256) == 100);
    assert(sands_gfx_effect_percent(0, 640, 480) == 100); /* protect display target */

    /* Legacy Shadows=1 clamps to 100%. */
    assert(sands_gfx_clamp_shadows(1) == 100);
    assert(sands_gfx_clamp_shadows(25) == 25);
    assert(sands_gfx_clamp_shadows(50) == 50);
    assert(sands_gfx_clamp_shadows(0) == 0);

    /* Shadows and Bloom scale are completely independent. */
    atomic_store(&g_sands_gfx.shadows, 25);
    atomic_store(&g_sands_gfx.bloom_scale, 100);
    assert(sands_gfx_shadows_enabled(1) == 1);
    assert(sands_gfx_effect_percent(1, 256, 256) == 25);
    assert(sands_gfx_effect_percent(1, 320, 240) == 100);
    assert(sands_gfx_effect_percent(1, 160, 120) == 100);

    atomic_store(&g_sands_gfx.shadows, 50);
    atomic_store(&g_sands_gfx.bloom_scale, 25);
    assert(sands_gfx_effect_percent(2, 256, 256) == 50);
    assert(sands_gfx_effect_percent(2, 320, 240) == 25);
    assert(sands_gfx_effect_percent(2, 640, 480) == 100);

    atomic_store(&g_sands_gfx.shadows, 0);
    assert(sands_gfx_shadows_enabled(2) == 0);

    /* Full composites stay at display size. The padded tail is kept at
     * native size so that all six input levels have their original samples. */
    atomic_store(&g_sands_gfx.postfx, 3);
    atomic_store(&g_sands_gfx.bloom_scale, 50);
    atomic_store(&g_sands_gfx.shadows, 100);
    assert(!sands_gfx_bloom_divisor(3) && sands_gfx_bloom_blur_enabled(3));
    for (int w = 320; w >= 10; w /= 2)
        assert(sands_gfx_effect_percent(3, w, w*3/4) == (w >= 40 ? 50u : 100u));
    assert(sands_gfx_effect_percent(3, 320, 239) == 50);
    assert(sands_gfx_effect_percent(3, 256, 256) == 100);
    assert(sands_gfx_effect_percent(3, 640, 480) == 100);

    /* Bloom modes decoupled from preset. */
    atomic_store(&g_sands_gfx.postfx, 2);
    assert(sands_gfx_postfx_enabled(0) == 1);
    assert(sands_gfx_bloom_divisor(0) == 4);
    assert(sands_gfx_bloom_blur_enabled(1) == 1);
    atomic_store(&g_sands_gfx.postfx, 4);
    assert(sands_gfx_postfx_enabled(1) == 1);
    assert(sands_gfx_bloom_divisor(1) == 4);
    assert(sands_gfx_bloom_blur_enabled(1) == 0);

    /* Box-filter downsample preserves constant RGBA color exactly. */
    px = (uint32_t *)malloc(w * h * 4u);
    assert(px);
    for (uint32_t i = 0; i < w * h; i++) px[i] = 0x8040C020u;
    px = sands_gfx_downsample(px, &w, &h, 64);
    assert(w == 64 && h == 32);
    for (uint32_t i = 0; i < w * h; i++) assert(px[i] == 0x8040C020u);
    free(px);

    printf("test_gfx_settings: OK\n");
    return 0;
}
