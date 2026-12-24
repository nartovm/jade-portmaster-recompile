/* Exercise the actual pad -> synthesized A -> menu callback handshake. */
#include <assert.h>
#include <stdio.h>
#include "gfx_settings.h"

SandsGfxSettings g_sands_gfx;
static int s_fps = 30, s_vsync, s_resolution, s_render_scales[8], s_post_quality, s_texture_glow;
static int saves, limit;
static void save_config(void) { ++saves; }
static void xbox_SetFrameLimit(int n) { limit = n; }
static void xbox_SetVSync(int n) { (void)n; }
static void xbox_SetRenderScalePercent(int n) { (void)n; }
static void xbox_SetPostProcessingQuality(int n) { (void)n; }
static void sands_set_counter(int n) { (void)n; }
enum { RESOT_NATIVE_GRAPHICS = 3 };
static void resot_native_label(int page, int item, char *out, size_t size) { snprintf(out, size, "Page %d item %d: x", page, item); }
#include <time.h>
static long s_ms = 5000;                 /* the page counts by the clock */
static int test_clock(clockid_t id, struct timespec *t) { (void)id; t->tv_sec = s_ms / 1000; t->tv_nsec = s_ms % 1000 * 1000000; return 0; }
#define clock_gettime test_clock
#include "graphicsmenu.h"
#undef clock_gettime

/* The page over the picture: the same settings, changed at once, one step a press. */
static void hold(int ms, uint8_t digital, int b)
{
    for (int i = 0; i < ms; i += 16, s_ms += 16) {
        uint8_t rep[20] = {0};
        rep[2] = digital; rep[5] = b ? 255 : 0;
        sands_graphics_pad(0, rep);
    }
}
static void over_the_picture(void)
{
    char text[64];
    int before = saves;
    hold(800, 0xC0, 0);
    assert(sands_settings_open() && !s_gfx_open);
    hold(48, 0, 0);
    hold(48, 8, 0);                                        /* the first line: the frame limit */
    assert(limit == 60 && saves == before + 1 && !s_gfx_open && !s_gfx_step);
    hold(48, 0, 0); hold(48, 4, 0);
    assert(limit == 30 && saves == before + 2);
    hold(48, 0, 0); hold(48, 2, 0); hold(48, 0, 0);
    sands_page_label(1, text, sizeof text);
    assert(!strcmp(text, "Page 3 item 2: x"));             /* the second one is the resolution */
    hold(48, 0, 1); hold(48, 0, 0);
    assert(!sands_settings_open());
    /* Lines of other titles. */
    for (int on = 1; on >= 0; on--) {
        s_gfx_step = on ? 1 : -1; gfx_activate(12);
        s_gfx_step = on ? 1 : -1; gfx_activate(13);
        assert(atomic_load(&g_sands_gfx.postfx) == (on ? 3 : 0) && sands_gfx_glow_enabled(0) == on && s_texture_glow == on);
    }
    s_gfx_open = s_gfx_step = s_gfx_wait = 0;
}

static int poll_pad(int dir)
{
    uint8_t rep[20] = {0};
    rep[2] = dir > 0 ? 8 : dir < 0 ? 4 : 0;
    sands_graphics_pad(0, rep);
    assert(!rep[2]);
    return rep[4];
}

static void closed(void)
{
    assert(!s_gfx_open && !s_gfx_step && !s_gfx_held);
    assert(!s_gfx_press && !s_gfx_rest && !s_gfx_wait);
}

int main(void)
{
    sands_graphics_open();
    assert(poll_pad(1) == 255);
    for (int i = 1; i <= 150; ++i)
        assert(poll_pad(1) == (i < GFX_PRESS ? 255 : 0));
    assert(s_gfx_open && s_gfx_step == 1 && s_gfx_wait == 150);
    gfx_activate(0);
    assert(saves == 1 && limit == 60 && !poll_pad(1));
    gfx_activate(0);
    assert(saves == 1 && limit == 60);

    assert(!poll_pad(0) && poll_pad(-1) == 255);
    assert(poll_pad(0) == 255 && !s_gfx_held); /* release during press */
    gfx_activate(0);
    assert(limit == 30 && saves == 2 && !s_gfx_press && !s_gfx_wait);
    assert(!poll_pad(-1) && s_gfx_held == -1); /* no second A */
    assert(!poll_pad(0) && !s_gfx_held);       /* release during rest */
    assert(poll_pad(-1) == 255);
    for (int i = 1; i < GFX_PATIENCE; ++i) poll_pad(-1);
    assert(s_gfx_open);
    assert(!poll_pad(-1));
    closed();

    for (int i = 0; i < 3; ++i) {
        uint8_t rep[20] = {0};
        sands_graphics_open();
        assert(poll_pad(1) == 255);
        if (!i) rep[5] = 255;
        else rep[2] = i == 1 ? 0x10 : 0x20;
        sands_graphics_pad(0, rep);
        closed();
        assert(!rep[4] && saves == 2);
    }
    over_the_picture();
    return 0;
}
