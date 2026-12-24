/* The renderer's side of screen_copy.h. SANDS_SCREEN_COPY=0 keeps the general
 * program. */
#include "screen_copy.h"
static uint64_t s_screen_copies, s_screen_general;

/* Turns a queued draw of ng_draw into a one-stage one. Returns its kind for
 * sands_copy_vertices, with the scale of its coordinates, or 0. */
static int sands_screen_copy(NgDraw *d, const HwVertex *vertices, uint32_t count, float scale[2])
{
    static int on = -1;
    const Texture *t = &s_gpu.texs[0];
    int kind;
    if (on < 0) on = sands_env_on("SANDS_SCREEN_COPY");
    /* The bloom chain has programs of its own (level.h). */
    if (!on || !s_fast.on || d->sands_post_chain || !(kind = sands_copy_kind(d->pc))) return 0;
    s_screen_general++;
    if (!sands_vertices_q_is_one(vertices, count, 0)) return 0;
    if (d->pc->border_info[0][2] != 0 || d->pc->border_info[0][3] != 0) {
        const uint32_t border = sands_border_on() ? sands_border_kind(t->border_color, 0) : 0;
        if (!border || !sands_border_size(d->textures[0].texture, d->pc->border_info[0])) return 0;
        d->textures[0].sampler = ng_sampler_border(t, border);
    }
    memset(d->textures + 1, 0, sizeof d->textures - sizeof d->textures[0]);
    sands_copy_words(d->pc);
    scale[0] = d->pc->tscale[0][0]; scale[1] = d->pc->tscale[0][1];
    d->pc->tscale[0][0] = d->pc->tscale[0][1] = 1.0f;
    d->key.shader = 6;
    d->key.sands_fast = sands_fast_draw(d, NULL, 0, vertices, count);
    s_screen_general--; s_screen_copies++;
    return kind;
}

static void sands_screen_stats(uint32_t frames)
{
    if (frames && s_screen_copies + s_screen_general)
        fprintf(stderr, "[SANDS] copies of the picture: %.1f a frame in one stage, %llu by the general program\n",
                (double)s_screen_copies / frames, (unsigned long long)s_screen_general);
    s_screen_copies = s_screen_general = 0;
}
