// discard.h: loads and samples after a discarded store are violations; the
// frame-scratch proof needs SANDS_ZS_STREAK frames that each begin with a
// full depth/stencil initialisation, the current one included; a violation
// starts the proof over, and one soon after another needs a longer streak.
#include <assert.h>
#include <stdio.h>
#include "discard.h"

static char main_zs, other_zs, bloom, frame;

/* One frame like Log B's PostFX=4 X-ray: pass 2 clears D24S8 (1/1), the
 * HUD pass 16 loads colour and starts depth as DONT_CARE, then frame end. */
static void play_frame(int drop)
{
    sands_dt_color_pass(&frame, SANDS_CLEAR, SANDS_STORE);
    sands_dt_zs_pass(&main_zs, SANDS_CLEAR, SANDS_CLEAR, SANDS_STORE, SANDS_STORE);
    sands_dt_color_pass(&bloom, SANDS_LOAD_DONT_CARE, SANDS_STORE);
    sands_dt_sample(&frame);
    sands_dt_color_pass(&frame, SANDS_LOAD, SANDS_STORE);
    int scratch = drop && sands_zs_scratch(&main_zs, 0); /* seen: cleared above */
    sands_dt_zs_pass(&main_zs, SANDS_LOAD_DONT_CARE, SANDS_LOAD_DONT_CARE,
                     scratch ? SANDS_STORE_DONT_CARE : SANDS_STORE,
                     scratch ? SANDS_STORE_DONT_CARE : SANDS_STORE);
    sands_dt_sample(&bloom);
    sands_dt_frame_end();
}

int main(void)
{
    assert(sands_zs_scratch_enabled());
    for (unsigned f = 0; f < SANDS_ZS_STREAK; ++f) {
        assert(!sands_zs_scratch(&main_zs, 1));
        play_frame(1);
    }
    assert(sands_zs_scratch(&main_zs, 1) == 1 && !sands_zs_scratch(&bloom, 1));
    for (unsigned f = 0; f < 100; ++f) play_frame(1);
    assert(s_dt.violations == 0 && sands_zs_scratch(&main_zs, 1));

    /* Mixed aspects never count as a full start or a discard. */
    sands_dt_zs_pass(&other_zs, SANDS_CLEAR, SANDS_LOAD, SANDS_STORE, SANDS_STORE);
    sands_dt_zs_pass(&other_zs, SANDS_LOAD, SANDS_LOAD, SANDS_STORE_DONT_CARE, SANDS_STORE);
    sands_dt_zs_pass(&other_zs, SANDS_LOAD, SANDS_LOAD, SANDS_STORE, SANDS_STORE);
    assert(s_dt.violations == 0);

    /* Colour: a sample after a discarded store is a violation, a full
     * overwrite (DONT_CARE load) or clear makes the image defined again. */
    sands_dt_color_pass(&bloom, SANDS_LOAD_DONT_CARE, SANDS_STORE_DONT_CARE);
    sands_dt_color_pass(&bloom, SANDS_LOAD_DONT_CARE, SANDS_STORE);
    sands_dt_sample(&bloom);
    assert(s_dt.violations == 0);
    sands_dt_color_pass(&bloom, SANDS_CLEAR, SANDS_STORE_DONT_CARE);
    sands_dt_sample(&bloom);
    assert(s_dt.violations == 1 && sands_zs_scratch(&main_zs, 1)); /* colour does not stop scratch */
    sands_dt_sample(&bloom);
    assert(s_dt.violations == 1); /* reported once */

    /* A frame that starts by loading the dropped depth (the menu -> game
     * load): violation, the caller clears to the last values, and the store
     * is kept until a new streak of clearing frames. */
    float depth = 0;
    uint8_t stencil = 1;
    sands_dt_clear_values(&main_zs, &depth, &stencil);
    assert(depth == 1.0f && stencil == 0); /* nothing recorded yet */
    float half = 0.5f, one = 1.0f;
    uint8_t seven = 7;
    sands_dt_cleared(&main_zs, &half, &seven);
    sands_dt_cleared(&main_zs, NULL, NULL);
    sands_dt_clear_values(&main_zs, &depth, &stencil);
    assert(depth == 0.5f && stencil == 7);
    sands_dt_cleared(&main_zs, &one, NULL); /* a depth-only clear keeps the stencil value */
    sands_dt_clear_values(&main_zs, &depth, &stencil);
    assert(depth == 1.0f && stencil == 7);
    assert(sands_dt_zs_pass(&main_zs, SANDS_LOAD, SANDS_LOAD, SANDS_STORE, SANDS_STORE) == 1);
    assert(s_dt.violations == 2 && !sands_zs_scratch(&main_zs, 1) && sands_zs_need() == SANDS_ZS_STREAK);
    sands_dt_frame_end();
    for (unsigned f = 0; f < SANDS_ZS_STREAK; ++f) {
        assert(!sands_zs_scratch(&main_zs, 1));
        play_frame(1);
    }
    assert(sands_zs_scratch(&main_zs, 1) && s_dt.violations == 2); /* re-armed */

    /* A frame wholly in its last batch: dropped only if it starts with a
     * clear itself. Loading instead costs one violation, not two. */
    play_frame(1);
    assert(!sands_zs_scratch(&main_zs, 0) && sands_zs_scratch(&main_zs, 1));

    /* A second violation doubles the streak needed, a third again. */
    play_frame(1);
    assert(sands_dt_zs_pass(&main_zs, SANDS_LOAD, SANDS_CLEAR, SANDS_STORE, SANDS_STORE) == 1);
    assert(sands_zs_need() == 2 * SANDS_ZS_STREAK);
    sands_dt_frame_end();
    for (unsigned f = 0; f < 2 * SANDS_ZS_STREAK; ++f) {
        assert(!sands_zs_scratch(&main_zs, 1));
        play_frame(1);
    }
    assert(sands_zs_scratch(&main_zs, 1));
    for (unsigned n = 0; n < 16; ++n) {
        sands_dt_zs_pass(&main_zs, SANDS_CLEAR, SANDS_CLEAR, SANDS_STORE_DONT_CARE, SANDS_STORE_DONT_CARE);
        sands_dt_zs_pass(&main_zs, SANDS_LOAD, SANDS_LOAD, SANDS_STORE, SANDS_STORE);
    }
    assert(sands_zs_need() == SANDS_ZS_STREAK_MAX);
    sands_dt_frame_end();

    /* Violations far apart do not add up. */
    for (unsigned f = 0; f <= SANDS_ZS_STREAK_MAX + SANDS_ZS_CALM; ++f) play_frame(0);
    sands_dt_zs_pass(&main_zs, SANDS_CLEAR, SANDS_CLEAR, SANDS_STORE_DONT_CARE, SANDS_STORE_DONT_CARE);
    sands_dt_zs_pass(&main_zs, SANDS_LOAD, SANDS_LOAD, SANDS_STORE, SANDS_STORE);
    assert(sands_zs_need() == SANDS_ZS_STREAK);
    sands_dt_frame_end();

    /* Released images are forgotten; a new image at the same address starts over. */
    sands_dt_forget(&main_zs);
    assert(!sands_dt_entry(&main_zs, 0));

    /* More images than slots: replacement keeps working. */
    static char many[SANDS_DT_IMAGES * 2];
    for (unsigned i = 0; i < sizeof many; ++i) sands_dt_color_pass(&many[i], SANDS_CLEAR, SANDS_STORE_DONT_CARE);
    assert(sands_dt_entry(&many[sizeof many - 1], 0) && !sands_dt_entry(&many[0], 0));
    puts("discard: violations, scratch streak and replacement OK");
    return 0;
}
