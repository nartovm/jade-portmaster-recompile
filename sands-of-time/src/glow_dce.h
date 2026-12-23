#ifndef SANDS_GLOW_DCE_H
#define SANDS_GLOW_DCE_H
/* Dead auxiliary passes (wave J): the Texture glow producers.
 *
 * With Texture glow off (Auto below quality 3) the final glow composite is
 * skipped, but the passes that feed it are still drawn: 640x480 -> 160x120
 * -> 80x60 -> 40x30 -> 80x60, about 1.5 ms of GPU and 1.8 ms of CPU a frame.
 * Nothing in one draw says it feeds only the glow, and bloom downsamples
 * into the same 160x120 image first. So the proof is by consumers: every
 * opaque full-target quad into an auxiliary image starts a new version of
 * it, and the version is read if any queued draw samples the image before
 * the next such write. A producer whose versions went unread
 * SANDS_DEAD_STREAK times in a row is not drawn. Its own inputs then lose a
 * reader, so a chain retires from its end, one link per streak.
 *
 * A producer is identified by its state (target, size, position among the
 * frame's writes of that image, source size, channel mask, combiner words),
 * never by source addresses: the back buffers alternate. Channels the next
 * producer does not write survive it, so they count as read.
 *
 * A sample of a skipped version is a violation: that one frame read the
 * image's older content. The producer is then always drawn again, and after
 * SANDS_DEAD_VIOLATIONS the feature stays off. SANDS_GLOW_DCE=0 disables it.
 *
 * Executor thread only. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

enum { SANDS_DEAD_KEYS = 48, SANDS_DEAD_IMAGES = 12, SANDS_DEAD_STREAK = 30, SANDS_DEAD_VIOLATIONS = 4 };

typedef struct {
    uint64_t key;         /* 0: empty */
    const void *image;    /* what it writes */
    uint32_t unread;      /* consecutive unread versions */
    uint32_t used;
    uint8_t blocked;      /* a consumer showed up after all */
} SandsDeadKey;

typedef struct {
    const void *image;    /* NULL: empty */
    uint32_t frame, writes, used;
    uint32_t mask;        /* channels the last version wrote */
    int16_t key;          /* slot in keys, -1 none */
    uint8_t read, skipped;
} SandsDeadImage;

typedef struct {
    SandsDeadKey keys[SANDS_DEAD_KEYS];
    SandsDeadImage images[SANDS_DEAD_IMAGES];
    uint32_t uses, violations;
    unsigned tracked;     /* images in use: nothing to scan when zero */
    uint64_t filter;      /* sands_dead_bit of each image in use */
    int mode;             /* -1 unread, 0 off, 1 on */
    uint64_t skips;
} SandsDead;

static SandsDead s_dead = { .mode = -1 };

static int sands_dead_enabled(void)
{
    if (s_dead.mode < 0) {
        const char *e = getenv("SANDS_GLOW_DCE");
        s_dead.mode = !(e && e[0] == '0');
        fprintf(stderr, "[SANDS] dead glow pass elimination: %s\n", s_dead.mode ? "on" : "off");
    }
    return s_dead.mode && s_dead.violations < SANDS_DEAD_VIOLATIONS;
}

/* Every queued draw asks about nine images, almost never about a tracked
 * one: a bit per image answers that without the scan. */
static uint64_t sands_dead_bit(const void *image)
{
    return 1ull << (((uint64_t)(uintptr_t)image * 0x9E3779B97F4A7C15ull) >> 58);
}

static void sands_dead_filter(void)
{
    s_dead.filter = 0;
    for (unsigned i = 0; i < SANDS_DEAD_IMAGES; ++i)
        if (s_dead.images[i].image) s_dead.filter |= sands_dead_bit(s_dead.images[i].image);
}

/* Glow switched on, or surfaces recreated: forget every version and streak.
 * Blocked producers stay blocked. */
static void sands_dead_reset(void)
{
    for (unsigned i = 0; i < SANDS_DEAD_IMAGES; ++i) s_dead.images[i] = (SandsDeadImage){0};
    for (unsigned i = 0; i < SANDS_DEAD_KEYS; ++i) s_dead.keys[i].unread = 0;
    s_dead.tracked = 0;
    s_dead.filter = 0;
}

/* The image is released. A new image at the same address starts over: its
 * producers' streaks belong to the old one. */
static void sands_dead_forget(const void *image)
{
    if (!image) return;
    for (unsigned i = 0; i < SANDS_DEAD_IMAGES; ++i)
        if (s_dead.images[i].image == image) {
            s_dead.images[i] = (SandsDeadImage){0};
            --s_dead.tracked;
        }
    for (unsigned i = 0; i < SANDS_DEAD_KEYS; ++i)
        if (s_dead.keys[i].image == image) s_dead.keys[i].unread = 0;
    sands_dead_filter();
}

static uint64_t sands_dead_hash(uint64_t h, uint32_t v)
{
    for (unsigned i = 0; i < 4; ++i, v >>= 8) h = (h ^ (v & 255u)) * 0x100000001B3ull;
    return h;
}

static int sands_dead_key_slot(uint64_t key, const void *image)
{
    unsigned victim = 0;
    for (unsigned i = 0; i < SANDS_DEAD_KEYS; ++i)
        if (s_dead.keys[i].key == key) { s_dead.keys[i].used = ++s_dead.uses; return (int)i; }
    for (unsigned i = 0; i < SANDS_DEAD_KEYS; ++i) {
        if (!s_dead.keys[i].key) { victim = i; break; }
        /* A blocked producer keeps its slot while others can go. */
        if (s_dead.keys[i].blocked < s_dead.keys[victim].blocked ||
            (s_dead.keys[i].blocked == s_dead.keys[victim].blocked && s_dead.keys[i].used < s_dead.keys[victim].used))
            victim = i;
    }
    for (unsigned i = 0; i < SANDS_DEAD_IMAGES; ++i)
        if (s_dead.images[i].key == (int)victim) s_dead.images[i].key = -1;
    s_dead.keys[victim] = (SandsDeadKey){ .key = key, .image = image, .used = ++s_dead.uses };
    return (int)victim;
}

/* A queued draw samples image. */
static void sands_dead_read(const void *image)
{
    if (!image || !(s_dead.filter & sands_dead_bit(image))) return;
    for (unsigned i = 0; i < SANDS_DEAD_IMAGES; ++i) {
        SandsDeadImage *m = &s_dead.images[i];
        if (m->image != image) continue;
        m->read = 1;
        if (m->skipped) {
            if (m->key >= 0) s_dead.keys[m->key].blocked = 1;
            for (unsigned k = 0; k < SANDS_DEAD_KEYS; ++k) s_dead.keys[k].unread = 0;
            m->skipped = 0;
            ++s_dead.violations;
            fprintf(stderr, "[SANDS] sample of a skipped glow pass (frame %u): that producer is drawn again%s\n",
                    m->frame, s_dead.violations >= SANDS_DEAD_VIOLATIONS ? "; elimination off" : "");
        }
        return;
    }
}

/* A producer is about to write the whole of image. state identifies it
 * apart from the image and its position in the frame, mask is the channels it
 * writes. Returns 1 when the
 * write is dead and must not be drawn. */
static int sands_dead_write(const void *image, uint64_t state, uint32_t frame, uint32_t mask)
{
    SandsDeadImage *m = NULL, *victim = &s_dead.images[0];
    uint64_t key;
    int slot, skip;
    if (!image) return 0;
    for (unsigned i = 0; i < SANDS_DEAD_IMAGES; ++i)
        if (s_dead.images[i].image == image) { m = &s_dead.images[i]; break; }
    if (!m) {
        for (unsigned i = 0; i < SANDS_DEAD_IMAGES; ++i) {
            if (!s_dead.images[i].image) { victim = &s_dead.images[i]; break; }
            if (s_dead.images[i].used < victim->used) victim = &s_dead.images[i];
        }
        /* Replacing a skipped version would lose its check: leave this
         * image untracked and draw. */
        if (victim->image && victim->skipped) return 0;
        if (!victim->image) ++s_dead.tracked;
        m = victim;
        *m = (SandsDeadImage){ .image = image, .frame = frame, .key = -1 };
        sands_dead_filter();
    }
    if (m->mask & ~mask) sands_dead_read(image);
    m->used = ++s_dead.uses;
    if (m->frame != frame) { m->frame = frame; m->writes = 0; }
    /* The version that ends here. */
    if (m->key >= 0) {
        SandsDeadKey *k = &s_dead.keys[m->key];
        if (m->read) k->unread = 0;
        else if (k->unread < UINT32_MAX) ++k->unread;
    }
    key = sands_dead_hash(sands_dead_hash(sands_dead_hash(sands_dead_hash(0xCBF29CE484222325ull,
              (uint32_t)state), (uint32_t)(state >> 32)), (uint32_t)(uintptr_t)image), m->writes);
    ++m->writes;
    slot = sands_dead_key_slot(key ? key : 1, image);
    skip = !s_dead.keys[slot].blocked && s_dead.keys[slot].unread >= SANDS_DEAD_STREAK;
    m->key = (int16_t)slot;
    m->mask = mask;
    m->read = 0;
    m->skipped = (uint8_t)skip;
    s_dead.skips += (uint64_t)skip;
    return skip;
}

static inline void sands_dead_stats(uint32_t frames)
{
    static uint64_t last;
    if (frames && (s_dead.skips != last || s_dead.violations))
        fprintf(stderr, "[SANDS] dead glow passes: %.2f skipped per frame, %u violations\n",
                (double)(s_dead.skips - last) / frames, s_dead.violations);
    last = s_dead.skips;
}
#endif
