#ifndef SANDS_DISCARD_H
#define SANDS_DISCARD_H
/* Discarded stores, checked, and frame-scratch depth (wave H follow-up).
 *
 * Every render pass and every sampled texture of the native renderer goes
 * through here (followup.inc wraps the SDL calls). An image whose last
 * pass stored DONT_CARE holds undefined pixels until a pass initialises it
 * completely (CLEAR or DONT_CARE load on every aspect). A LOAD or a sample
 * before that reads garbage: it is counted and logged as a violation. This
 * checks wave H's store elimination and the coverage proofs behind it.
 *
 * Frame scratch: on Mali every pass that keeps D24S8 writes 1.2 MiB at
 * 640x480. The main depth/stencil image is cleared (both aspects) by its
 * first pass of each frame and is never sampled, so its last store of the
 * frame is dead. That holds only for the frames seen so far: the image
 * must have started SANDS_ZS_STREAK consecutive frames with a full clear
 * before its frame-end store is dropped (both aspects together), and the
 * frame doing it must have started the same way. A later frame that loads
 * the image instead is a violation. Its content is undefined, so that one
 * pass clears it to the last cleared values instead of loading, and the
 * proof starts over: the image needs a fresh streak before its store is
 * dropped again. A violation soon after the previous one doubles the streak
 * needed, up to SANDS_ZS_STREAK_MAX, so a scene that keeps doing it stops
 * dropping; one after SANDS_ZS_CALM good frames starts from the shortest
 * again. SANDS_ZS_SCRATCH=0 never drops.
 *
 * "Frame" is the guest's, ended by its flip. The violations seen in Wave I
 * and J play came from the idle repaint, which composes in the middle of a
 * frame longer than 100 ms and was taken for its end (sands_compose_async). */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

enum { SANDS_DT_IMAGES = 24, SANDS_ZS_STREAK = 60, SANDS_ZS_STREAK_MAX = 3840, SANDS_ZS_CALM = 1800 };
/* SDL_GPULoadOp / SDL_GPUStoreOp values. */
enum { SANDS_LOAD = 0, SANDS_CLEAR = 1, SANDS_LOAD_DONT_CARE = 2, SANDS_STORE = 0, SANDS_STORE_DONT_CARE = 1 };

typedef struct {
    const void *image;
    uint32_t streak;      /* consecutive frames whose first pass initialised it */
    uint32_t last_use;    /* use counter, for replacement */
    uint8_t seen;         /* used since the last frame end */
    uint8_t undefined;    /* last pass discarded its store */
    uint8_t depth;
    uint8_t cleared_stencil;
    float cleared_depth;  /* the last values the image was cleared to */
    uint8_t cleared;      /* bit 0: cleared_depth holds one, bit 1: cleared_stencil */
} SandsDiscardEntry;

typedef struct {
    SandsDiscardEntry e[SANDS_DT_IMAGES];
    uint32_t uses;
    int mode;             /* -1 unread, 0 off, 1 on */
    uint32_t need;        /* streak a depth image must reach; 0: SANDS_ZS_STREAK */
    uint32_t depth_violations;
    uint64_t frames, violations, scratch_drops;
    uint64_t depth_violation_frame; /* the last one */
} SandsDiscard;

static SandsDiscard s_dt = { .mode = -1 };

static int sands_zs_scratch_enabled(void)
{
    if (s_dt.mode < 0) {
        const char *e = getenv("SANDS_ZS_SCRATCH");
        s_dt.mode = !(e && e[0] == '0');
        fprintf(stderr, "[SANDS] frame-scratch depth store: %s\n", s_dt.mode ? "dropped when proven" : "off");
    }
    return s_dt.mode;
}

static uint32_t sands_zs_need(void) { return s_dt.need ? s_dt.need : SANDS_ZS_STREAK; }

static SandsDiscardEntry *sands_dt_entry(const void *image, int create)
{
    SandsDiscardEntry *victim = &s_dt.e[0];
    for (unsigned i = 0; i < SANDS_DT_IMAGES; ++i)
        if (s_dt.e[i].image == image) { s_dt.e[i].last_use = ++s_dt.uses; return &s_dt.e[i]; }
    if (!create) return NULL;
    /* An empty slot, else the least recently used one. Replacing an
     * undefined image only loses checking for it. */
    for (unsigned i = 0; i < SANDS_DT_IMAGES; ++i) {
        if (!s_dt.e[i].image) { victim = &s_dt.e[i]; break; }
        if (s_dt.e[i].last_use < victim->last_use) victim = &s_dt.e[i];
    }
    *victim = (SandsDiscardEntry){ .image = image, .last_use = ++s_dt.uses };
    return victim;
}

static void sands_dt_violation(SandsDiscardEntry *e, const char *how)
{
    uint32_t streak = e->streak;
    ++s_dt.violations;
    if (e->depth) {
        if (s_dt.depth_violations++) {
            if (s_dt.frames - s_dt.depth_violation_frame > sands_zs_need() + SANDS_ZS_CALM) s_dt.need = 0;
            else if (sands_zs_need() < SANDS_ZS_STREAK_MAX) s_dt.need = sands_zs_need() * 2;
        }
        s_dt.depth_violation_frame = s_dt.frames;
        e->streak = 0;
    }
    if (s_dt.violations <= 8) {
        fprintf(stderr, "[SANDS] %s of %p after a discarded store (%s, frame %llu, streak %u)",
                how, e->image, e->depth ? "depth/stencil" : "colour", (unsigned long long)s_dt.frames, streak);
        if (e->depth) fprintf(stderr, ": store kept until %u frames begin with a clear", sands_zs_need());
        fputc('\n', stderr);
    }
    e->undefined = 0;
}

/* A render pass attaching image. full: every aspect starts cleared or
 * don't-care. discard: every aspect's store is DONT_CARE. */
static int sands_dt_pass(const void *image, int depth, int full, int discard)
{
    SandsDiscardEntry *e;
    int violated;
    if (!image) return 0;
    e = sands_dt_entry(image, 1);
    e->depth = (uint8_t)depth;
    violated = e->undefined && !full;
    if (violated) sands_dt_violation(e, "load");
    if (!e->seen) {
        e->seen = 1;
        e->streak = full ? e->streak + 1 : 0;
    }
    e->undefined = (uint8_t)discard;
    return violated;
}

static void sands_dt_color_pass(const void *image, int load, int store)
{
    sands_dt_pass(image, 0, load != SANDS_LOAD, store == SANDS_STORE_DONT_CARE);
}

/* Returns 1 when the pass would load discarded content: the caller then
 * clears instead (sands_dt_clear_values). */
static int sands_dt_zs_pass(const void *image, int load, int stencil_load, int store, int stencil_store)
{
    return sands_dt_pass(image, 1, load != SANDS_LOAD && stencil_load != SANDS_LOAD,
                         store == SANDS_STORE_DONT_CARE && stencil_store == SANDS_STORE_DONT_CARE);
}

/* Every pass that clears an aspect of the image records its value. */
static void sands_dt_cleared(const void *image, const float *depth, const uint8_t *stencil)
{
    SandsDiscardEntry *e = image && (depth || stencil) ? sands_dt_entry(image, 1) : NULL;
    if (!e) return;
    if (depth) { e->cleared_depth = *depth; e->cleared |= 1; }
    if (stencil) { e->cleared_stencil = *stencil; e->cleared |= 2; }
}

/* The values to clear a discarded image to: the last ones, else far and 0. */
static void sands_dt_clear_values(const void *image, float *depth, uint8_t *stencil)
{
    SandsDiscardEntry *e = sands_dt_entry(image, 0);
    *depth = e && e->cleared & 1 ? e->cleared_depth : 1.0f;
    *stencil = e && e->cleared & 2 ? e->cleared_stencil : 0;
}

static void sands_dt_sample(const void *image)
{
    for (unsigned i = 0; i < SANDS_DT_IMAGES; ++i)
        if (s_dt.e[i].image == image) {
            if (s_dt.e[i].undefined) sands_dt_violation(&s_dt.e[i], "sample");
            return;
        }
}

/* The frame's last batch: may its last pass on this depth image drop the
 * store? Only after a streak of frames that each began by clearing it, this
 * one included: an earlier batch did (seen, the streak goes on), or this
 * batch's first pass on it will (starts_full). */
static int sands_zs_scratch(const void *image, int starts_full)
{
    SandsDiscardEntry *e;
    if (!image || !sands_zs_scratch_enabled()) return 0;
    e = sands_dt_entry(image, 0);
    return e && e->depth && e->streak >= sands_zs_need() && (e->seen || starts_full);
}

static void sands_dt_frame_end(void)
{
    ++s_dt.frames;
    for (unsigned i = 0; i < SANDS_DT_IMAGES; ++i) s_dt.e[i].seen = 0;
}

static void sands_dt_forget(const void *image)
{
    for (unsigned i = 0; i < SANDS_DT_IMAGES; ++i)
        if (s_dt.e[i].image == image) s_dt.e[i] = (SandsDiscardEntry){0};
}
#endif
