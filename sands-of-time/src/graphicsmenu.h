/* The Graphics page of the game's menu: Left and Right change the chosen
 * setting by one step and stop at either end, A changes nothing.
 *
 * Every quality row is ordered strictly from worst/fastest (left) to
 * best/highest (right), with independent per-effect resolution scales:
 *   0: FPS limit          (30 / 60 / 120 / None)
 *   1: VSync              (Off / On)
 *   2: Resolution         (240p 50% .. 480p 100%, safe handheld steps)
 *   3: Preset             (Debug Off / Reduced / Standard / Full)
 *   4: Bloom              (Auto / Off / Fast / Quarter / Half / Full)
 *   5: Bloom scale        (Auto / 25% / 50% / 100%)
 *   6: Shadows            (Auto / Off / 25% / 50% / 100%)
 *   7: Texture size       (64 / 128 / 256 / Native)
 *   8: Texture filter     (Nearest / Bilinear / Trilinear)
 *   9: Detail distance    (Low / Medium / High / Max)
 *  10: FPS counter        (Off / On)
 *  11: Text size          (100% .. 140%, by 10)
 *  12: Bloom              (Off / On), 13: Soft glow (Off / On): other titles (page_items.h)
 *
 * Included at the end of options_android.c. Runs on the pad/menu thread. */
enum { GFX_PRESS = 3, GFX_REST = 2, GFX_PATIENCE = 300 };   /* pad polls; generous so low FPS / stalls never disarm the page */
static int s_gfx_open, s_gfx_step, s_gfx_held, s_gfx_press, s_gfx_rest, s_gfx_wait;

static int gfx_move(int at, int step, int last)
{
    at += step;
    return at < 0 ? 0 : at > last ? last : at;
}

static int gfx_find(const int *vals, int n, int cur)
{
    for (int i = 0; i < n; i++) if (vals[i] == cur) return i;
    return 0;
}

/* The title's side, text_size.inc. */
int sands_text_percent(void)
{
    sands_gfx_init_defaults();
    return atomic_load_explicit(&g_sands_gfx.text_size, memory_order_relaxed);
}

/* The page's Graphics choice was taken: the page opens. */
void sands_graphics_open(void)
{
    s_gfx_open = 1;
    s_gfx_step = s_gfx_press = s_gfx_rest = s_gfx_wait = 0;
}

/* A line's message. Without a direction it was the player's own A. */
static void gfx_activate(int item)
{
    static const int limits[] = { 30, 60, 120, 0 };
    static const int postfx_vals[] = { -1, 0, 4, 2, 1, 3 };    /* Auto, Off, Fast, Quarter, Half, Full */
    static const int bloom_sc[] = { -1, 25, 50, 100 };         /* Auto, 25%, 50%, 100% */
    static const int shadow_vals[] = { -1, 0, 25, 50, 100 };   /* Auto, Off, 25%, 50%, 100% */
    static const int tex_vals[] = { 64, 128, 256, 0 };         /* 64, 128, 256, Native (worst -> best) */
    static const int filt_vals[] = { 0, 1, 2 };                /* Nearest, Bilinear, Trilinear (worst -> best) */
    int step = s_gfx_step, i, cur, nxt;
    s_gfx_open = 1;
    s_gfx_step = s_gfx_press = s_gfx_wait = 0;
    if (!step) return;
    sands_gfx_init_defaults();
    switch (item) {
    case 0:
        i = gfx_find(limits, 4, s_fps);
        s_fps = limits[gfx_move(i, step, 3)];
        xbox_SetFrameLimit(s_fps);
        break;
    case 1:
        s_vsync = step > 0;
        xbox_SetVSync(s_vsync);
        break;
    case 2:
        /* Stop at 100% (480p) on handheld so Left/Right never enters 1440p OOM. */
        i = gfx_move(s_resolution, step, 7);
        if (i != s_resolution) { s_resolution = i; xbox_SetRenderScalePercent(s_render_scales[i]); }
        break;
    case 3:
        i = gfx_move(s_post_quality, step, 3);                 /* 0: Debug Off .. 3: Full */
        if (i != s_post_quality) { s_post_quality = i; xbox_SetPostProcessingQuality(i); }
        s_texture_glow = sands_gfx_glow_enabled(s_post_quality);
        break;
    case 4:
        cur = atomic_load_explicit(&g_sands_gfx.postfx, memory_order_relaxed);
        nxt = postfx_vals[gfx_move(gfx_find(postfx_vals, 6, cur), step, 5)];
        atomic_store_explicit(&g_sands_gfx.postfx, nxt, memory_order_relaxed);
        break;
    case 5:
        cur = atomic_load_explicit(&g_sands_gfx.bloom_scale, memory_order_relaxed);
        nxt = bloom_sc[gfx_move(gfx_find(bloom_sc, 4, cur), step, 3)];
        atomic_store_explicit(&g_sands_gfx.bloom_scale, nxt, memory_order_relaxed);
        break;
    case 6:
        cur = atomic_load_explicit(&g_sands_gfx.shadows, memory_order_relaxed);
        nxt = shadow_vals[gfx_move(gfx_find(shadow_vals, 5, cur), step, 4)];
        atomic_store_explicit(&g_sands_gfx.shadows, nxt, memory_order_relaxed);
        break;
    case 7:
        cur = atomic_load_explicit(&g_sands_gfx.tex_max, memory_order_relaxed);
        nxt = tex_vals[gfx_move(gfx_find(tex_vals, 4, cur), step, 3)];
        if (nxt != cur) {
            atomic_store_explicit(&g_sands_gfx.tex_max, nxt, memory_order_relaxed);
            atomic_fetch_add_explicit(&g_sands_gfx.tex_gen, 1, memory_order_relaxed);
        }
        break;
    case 8:
        cur = atomic_load_explicit(&g_sands_gfx.tex_filter, memory_order_relaxed);
        nxt = filt_vals[gfx_move(gfx_find(filt_vals, 3, cur), step, 2)];
        atomic_store_explicit(&g_sands_gfx.tex_filter, nxt, memory_order_relaxed);
        break;
    case 9: {
        int m = atomic_load_explicit(&g_sands_gfx.mipmaps, memory_order_relaxed);
        int b = atomic_load_explicit(&g_sands_gfx.lod_bias_x10, memory_order_relaxed);
        /* Detail distance (worst -> best): 0=Low (Bias 2), 1=Medium (Bias 1), 2=High (Mips On), 3=Max (No Mip) */
        int mode = !m ? 3 : b >= 15 ? 0 : b >= 5 ? 1 : 2;
        int nmode = gfx_move(mode, step, 3);
        int nm = nmode == 3 ? 0 : 1;
        int nb = nmode == 0 ? 20 : nmode == 1 ? 10 : 0;
        if (nm != m) {
            atomic_store_explicit(&g_sands_gfx.mipmaps, nm, memory_order_relaxed);
            atomic_fetch_add_explicit(&g_sands_gfx.tex_gen, 1, memory_order_relaxed);
        }
        atomic_store_explicit(&g_sands_gfx.lod_bias_x10, nb, memory_order_relaxed);
        break;
    }
    case 10: {
        int nxt = step > 0 ? 1 : 0;
        atomic_store_explicit(&g_sands_gfx.show_fps, nxt, memory_order_relaxed);
        sands_set_counter(nxt);
        break;
    }
    case 11:
        cur = atomic_load_explicit(&g_sands_gfx.text_size, memory_order_relaxed);
        atomic_store_explicit(&g_sands_gfx.text_size, sands_gfx_clamp_text(cur + step * 10), memory_order_relaxed);
        break;
    case 12:                                               /* titles whose bloom has no steps */
        atomic_store_explicit(&g_sands_gfx.postfx, step > 0 ? 3 : 0, memory_order_relaxed);
        break;
    case 13:
        atomic_store_explicit(&g_sands_gfx.glow, step > 0 ? 1 : 0, memory_order_relaxed);
        s_texture_glow = sands_gfx_glow_enabled(s_post_quality);
        break;
    }
    save_config();
}

/* The page over the picture (page.h), with the same lines. */
#include <time.h>
#include "page.h"
#include "page_items.h"
SandsPage g_sands_page;
enum { PAGE_LINES = sizeof sands_page_items / sizeof *sands_page_items };
int sands_page_lines(void) { return PAGE_LINES; }
int sands_settings_open(void) { return atomic_load_explicit(&g_sands_page.open, memory_order_relaxed); }
void sands_page_label(int row, char *out, size_t size)
{
    resot_native_label(RESOT_NATIVE_GRAPHICS, sands_page_items[row], out, size);
}

static int gfx_page_pad(uint8_t *rep)
{
    struct timespec t;
    int step, was = s_gfx_open;
    clock_gettime(CLOCK_MONOTONIC, &t);
    step = sands_page_pad(&g_sands_page, rep, (uint32_t)(t.tv_sec * 1000 + t.tv_nsec / 1000000), PAGE_LINES);
    if (step) {
        s_gfx_step = step;
        gfx_activate(sands_page_items[atomic_load_explicit(&g_sands_page.row, memory_order_relaxed)]);
        s_gfx_open = was;
    }
    return sands_settings_open();
}

/* The report the game is about to read: 2 digital buttons, 4.. the analog
 * ones (A, B), 12 the left stick's x. */
void sands_graphics_pad(unsigned port, uint8_t *rep)
{
    int16_t x;
    int dir;
    if (!port && gfx_page_pad(rep)) return;
    if (port || !s_gfx_open) return;
    if (rep[5] > 30 || (rep[2] & 0x30)) {                  /* B, Start, Back leave the page */
        s_gfx_open = s_gfx_step = s_gfx_press = s_gfx_rest = s_gfx_wait = s_gfx_held = 0;
        return;
    }
    memcpy(&x, rep + 12, 2);
    dir = rep[2] & 8 ? 1 : rep[2] & 4 ? -1 : x > 20000 ? 1 : x < -20000 ? -1 : 0;
    rep[2] &= (uint8_t)~0x0C;
    memset(rep + 12, 0, 2);
    if (s_gfx_wait && --s_gfx_wait == 0) {                 /* no message: not on this page */
        s_gfx_open = s_gfx_step = s_gfx_press = s_gfx_rest = s_gfx_held = 0;
        return;
    }
    if (s_gfx_press) { s_gfx_press--; s_gfx_held = dir; rep[4] = 255; return; }
    if (s_gfx_rest) { s_gfx_rest--; s_gfx_held = dir; rep[4] = 0; return; }
    if (dir && dir != s_gfx_held && rep[4] <= 30 && !s_gfx_step) {
        s_gfx_step = dir;
        s_gfx_press = GFX_PRESS - 1; s_gfx_rest = GFX_REST; s_gfx_wait = GFX_PATIENCE;
        rep[4] = 255;
    }
    s_gfx_held = dir;
}
