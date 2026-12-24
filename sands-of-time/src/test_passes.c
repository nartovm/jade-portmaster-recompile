// passes.inc against random draw queues: the encode order must keep every
// pair of dependent draws in guest order and never move a draw across a
// visibility event; on the street pattern it must reach one pass per target.
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct SDL_GPUTexture SDL_GPUTexture;
typedef struct { SDL_GPUTexture *texture; void *sampler; } SDL_GPUTextureSamplerBinding;
typedef struct {
    SDL_GPUTexture *color, *depth;
    SDL_GPUTextureSamplerBinding textures[8];
    struct { unsigned composite; } key;
    unsigned sands_full_overwrite, sands_full_zs;
} NgDraw;
typedef struct { uint32_t draw, method, value; } NgVisEvent;
#define NG_DRAW_QUEUE 1024
static struct {
    NgDraw queued[NG_DRAW_QUEUE];
    uint32_t queued_count, vis_event_count;
    NgVisEvent vis_events[64];
} s_ng;

#include "passes.inc"
static const SandsBrief *briefs(const NgDraw *q, uint32_t n)
{
    static SandsBrief v[NG_DRAW_QUEUE];
    for (uint32_t i = 0; i < n; ++i) sands_brief(&v[i], &q[i]);
    return v;
}
#define sands_flush_order(q, n, ...) sands_flush_order(briefs(q, n), q, n, __VA_ARGS__)
#define sands_pass_lifetime(q, n, ...) sands_pass_lifetime(briefs(q, n), q, n, __VA_ARGS__)
#define sands_pass_lifetime_seeded(q, n, ...) sands_pass_lifetime_seeded(briefs(q, n), q, n, __VA_ARGS__)
#include <math.h>
typedef struct { float pos[4]; } Nv2aVshOutput;
#include "coverage.h"

static void test_coverage(void)
{
    Nv2aVshOutput v[4];
    unsigned full = 0;
    for (unsigned order = 0; order < 256; ++order) {
        for (unsigned i = 0; i < 4; ++i) {
            unsigned c = order >> (2*i);
            v[i] = (Nv2aVshOutput){{c & 1 ? 80 : 0, c & 2 ? 60 : 0, 0, 1}};
        }
        if (!sands_covers_target(v, 80, 60, 65535)) continue;
        ++full;
        for (unsigned j = 0; j < 4; ++j) {
            float old = v[1].pos[j];
            v[1].pos[j] = NAN;
            assert(!sands_covers_target(v, 80, 60, 65535));
            v[1].pos[j] = j == 2 ? -1 : .5f;
            assert(!sands_covers_target(v, 80, 60, 65535));
            v[1].pos[j] = old;
        }
    }
    assert(full == 8); /* four starting corners times two windings */
}

/* Xbox D3D's 0.53125 screen offset on a guest 320x240 bloom quad (wave H
 * follow-up): at the half-size host target every pixel centre is inside,
 * at full size column 0 and row 0 are not, and the proof must say so. */
static void quad(Nv2aVshOutput *v, float x0, float y0, float x1, float y1)
{
    const float c[4][2] = {{x0, y0}, {x1, y0}, {x1, y1}, {x0, y1}};
    for (unsigned i = 0; i < 4; ++i) v[i] = (Nv2aVshOutput){{c[i][0], c[i][1], 0, 1}};
}

static void test_pixel_centres(void)
{
    Nv2aVshOutput v[4];
    float r[4];
    const float o = 0.53125f;
    quad(v, o, o, 320 + o, 240 + o);
    assert(sands_quad_rect(v, 65535, r) && r[0] == o && r[3] == 240 + o);
    assert(sands_rect_covers(r, 320, 240, 160, 120));   /* BloomScale 50% */
    assert(sands_rect_covers(r, 320, 240, 80, 60));     /* 25% */
    assert(!sands_rect_covers(r, 320, 240, 320, 240));  /* 100%: column 0 missed */
    assert(!sands_covers_target(v, 320, 240, 65535));
    /* Half-pixel D3D quads land a 1/32 pixel inside: covered at any scale. */
    quad(v, -0.5f + o, -0.5f + o, 319.5f + o, 239.5f + o);
    assert(sands_quad_rect(v, 65535, r) && sands_rect_covers(r, 320, 240, 320, 240));
    assert(sands_rect_covers(r, 320, 240, 160, 120));
    /* One texel short on the right or bottom at any scale fails. */
    quad(v, 0, 0, 319, 240);
    assert(sands_quad_rect(v, 65535, r) && !sands_rect_covers(r, 320, 240, 160, 120));
    quad(v, 0, 0, 320, 239);
    assert(sands_quad_rect(v, 65535, r) && !sands_rect_covers(r, 320, 240, 160, 120));
    /* Larger than the target still covers it. */
    quad(v, -10, -10, 400, 300);
    assert(sands_quad_rect(v, 65535, r) && sands_rect_covers(r, 320, 240, 160, 120));
    /* A bow tie, a non-rectangle and an off-range z are not quads. */
    quad(v, 0, 0, 320, 240);
    Nv2aVshOutput t = v[1]; v[1] = v[2]; v[2] = t;
    assert(!sands_quad_rect(v, 65535, r));
    quad(v, 0, 0, 320, 240); v[2].pos[0] = 300;
    assert(!sands_quad_rect(v, 65535, r));
    quad(v, 0, 0, 320, 240); v[3].pos[2] = 70000;
    assert(!sands_quad_rect(v, 65535, r));
    quad(v, 0, 0, 320, 240); v[0].pos[0] = INFINITY;
    assert(!sands_quad_rect(v, 65535, r));
    assert(!sands_rect_covers(r, 0, 240, 160, 120));
}

static uint32_t rng = 12345;
static uint32_t rnd(uint32_t n)
{
    rng = rng * 1103515245u + 12345u;
    return (rng >> 8) % n;
}

static SDL_GPUTexture *img(int k) { return k ? (SDL_GPUTexture *)(uintptr_t)(0x1000 * k) : NULL; }

static int touches(const NgDraw *d, SDL_GPUTexture *t)
{
    if (!t) return 0;
    for (int s = 0; s < 8; s++)
        if (d->textures[s].texture == t) return 1;
    return 0;
}

static int depends(const NgDraw *a, const NgDraw *b)
{
    if (a->color == b->color || (a->depth && (a->depth == b->depth || a->depth == b->color)) ||
        (b->depth && b->depth == a->color))
        return 1;
    return touches(a, b->color) || touches(a, b->depth) || touches(b, a->color) || touches(b, a->depth);
}

static uint32_t runs(const uint16_t *order, uint32_t n)
{
    uint32_t r = n ? 1 : 0;
    for (uint32_t i = 1; i < n; i++) {
        const NgDraw *a = &s_ng.queued[order[i - 1]], *b = &s_ng.queued[order[i]];
        r += a->color != b->color || a->depth != b->depth;
    }
    return r;
}

static void check(const uint16_t *order)
{
    static uint32_t pos[NG_DRAW_QUEUE];
    uint32_t n = s_ng.queued_count;
    static uint8_t seen[NG_DRAW_QUEUE];
    memset(seen, 0, n);
    for (uint32_t i = 0; i < n; i++) {
        assert(order[i] < n && !seen[order[i]]);
        seen[order[i]] = 1;
        pos[order[i]] = i;
    }
    for (uint32_t a = 0; a < n; a++)
        for (uint32_t b = a + 1; b < n; b++)
            if (depends(&s_ng.queued[a], &s_ng.queued[b])) assert(pos[a] < pos[b]);
    // Events: every draw before an event's position stays before it.
    for (uint32_t e = 0; e < s_ng.vis_event_count; e++)
        for (uint32_t i = 0; i < n; i++)
            assert((i < s_ng.vis_events[e].draw) == (pos[i] < s_ng.vis_events[e].draw));
}

/* Model two pixels per image. A partial draw preserves one and reads the
 * previous other pixel. Every surviving draw samples its inputs. Simulate
 * discard at the end of the actual run, including joins across skips. */
static void simulate(const NgDraw *q, unsigned n, const uint16_t *order, const uint8_t *plan,
                     uint32_t values[12][2])
{
    unsigned stores = 0;
    const NgDraw *prev = NULL;
    for (unsigned i = 0; i <= n; ++i) {
        if (i < n && (plan[i] & SANDS_SKIP_DRAW)) continue;
        const NgDraw *d = i < n ? q + order[i] : NULL;
        if (!prev || !d || prev->color != d->color || prev->depth != d->depth) {
            if (stores & SANDS_DROP_COLOR) memset(values[(uintptr_t)prev->color/4096], 0xff, 8);
            if (stores & SANDS_DROP_ZS) memset(values[(uintptr_t)prev->depth/4096], 0xff, 8);
            if (!d) return;
            stores = plan[i];
        }
        prev = d;
        uint32_t v = 101 + i;
        for (int j = 0; j < 8; ++j) {
            unsigned sample = (uintptr_t)d->textures[j].texture/4096;
            if (sample) v = v*73 + values[sample][0] + values[sample][1];
        }
        unsigned c = (uintptr_t)d->color/4096, z = (uintptr_t)d->depth/4096;
        if (d->sands_full_overwrite) values[c][0] = values[c][1] = v;
        else if (!d->sands_full_zs) values[c][i&1] = v + 31*values[c][i&1] + values[z][0];
        if (d->sands_full_zs) values[z][0] = values[z][1] = v;
        else if (z) values[z][i&1] += v;
    }
}

/* Frame-scratch depth: a seeded depth image loses only its final store;
 * earlier passes that a later pass loads keep theirs, and no draw is skipped. */
static void test_seeded(void)
{
    uint16_t order[8];
    uint8_t plan[8] = {0};
    NgDraw q[8] = {0};
    SDL_GPUTexture *seed[1] = {img(6)};
    for (unsigned i = 0; i < 8; ++i) order[i] = i;
    /* main(depth) -> shadow -> main(depth) -> bloom: the last main pass drops ZS. */
    q[0].color = img(1); q[0].depth = img(6);
    q[1].color = img(2);
    q[2].color = img(1); q[2].depth = img(6);
    q[3].color = img(3); q[3].textures[0].texture = img(1);
    sands_pass_lifetime_seeded(q, 4, order, plan, 1, NULL, seed, 1);
    assert(!(plan[0] & SANDS_DROP_ZS) && (plan[2] & SANDS_DROP_ZS));
    for (unsigned i = 0; i < 4; ++i) assert(!(plan[i] & (SANDS_SKIP_DRAW | SANDS_DROP_COLOR)));
    /* Without the seed nothing is dropped. */
    sands_pass_lifetime(q, 4, order, plan, 1, NULL);
    for (unsigned i = 0; i < 4; ++i) assert(!plan[i]);
    /* A composite on the depth target keeps every store. */
    q[2].key.composite = 4;
    sands_pass_lifetime_seeded(q, 4, order, plan, 1, NULL, seed, 1);
    assert(!(plan[2] & SANDS_DROP_ZS));
}

static void test_lifetime(void)
{
    uint16_t order[64];
    uint8_t plan[64] = {0}, baseline[64] = {0};
    NgDraw q[64] = {0};
    for (unsigned i = 0; i < 64; ++i) order[i] = i;
    q[0].color = q[2].color = img(1); q[1].color = img(2);
    q[2].sands_full_overwrite = 1;
    sands_pass_lifetime(q, 3, order, plan, 1, NULL);
    assert(plan[0] == SANDS_SKIP_DRAW && !plan[1] && !plan[2]);
    const uint8_t counted[4] = {1, 0, 0, 0};
    sands_pass_lifetime(q, 3, order, plan, 1, counted);
    assert(plan[0] == SANDS_DROP_COLOR); /* drawn, as its pixels are counted */
    q[1].textures[7].texture = img(1);
    sands_pass_lifetime(q, 3, order, plan, 1, NULL);
    assert(!plan[0]); /* a live ping-pong source */
    q[1].textures[7].texture = NULL;
    q[0].depth = q[2].depth = img(6);
    q[2].sands_full_zs = 1;
    sands_pass_lifetime(q, 3, order, plan, 1, NULL);
    assert(plan[0] == (SANDS_DROP_COLOR | SANDS_DROP_ZS));
    q[2].sands_full_zs = 0;
    sands_pass_lifetime(q, 3, order, plan, 1, NULL);
    assert(plan[0] == SANDS_DROP_COLOR);
    q[2].sands_full_overwrite = 0;
    sands_pass_lifetime(q, 3, order, plan, 1, NULL);
    assert(!plan[0]); /* partial overwrite and unknown next batch */
    for (unsigned j = 0; j < 4; ++j) {
        assert(!sands_no_discard(4, 0, 0, 5u << (5*j)));
        assert(!sands_no_discard(0, 0, 0, 5u << (5*j)));
    }
    assert(!sands_no_discard(4, 0, 1, 0x421));
    assert(sands_no_discard(4, 0, 0, 0x421));
    assert(!sands_no_discard(7, 0, 0, 0x421));

    for (int round = 0; round < 20000; ++round) {
        uint32_t a[12][2] = {{0}}, b[12][2] = {{0}};
        unsigned n = 1 + rnd(64);
        memset(q, 0, sizeof q);
        for (unsigned i = 0; i < n; ++i) {
            q[i].color = img(1 + rnd(5));
            q[i].depth = rnd(3) ? NULL : img(6 + rnd(3));
            q[i].sands_full_overwrite = rnd(2);
            q[i].sands_full_zs = q[i].depth && !rnd(2);
            if (!rnd(3)) q[i].textures[rnd(8)].texture = img(1 + rnd(8));
            if (!rnd(10)) q[i].key.composite = 2;
        }
        sands_flush_order(q, n, NULL, 0, order);
        sands_pass_lifetime(q, n, order, plan, rnd(2), NULL);
        simulate(q, n, order, baseline, a);
        simulate(q, n, order, plan, b);
        assert(!memcmp(a,b,sizeof a));
    }
}

/* sands_flush_sink: dependent draws keep their order, each draw is counted or
 * not as before, and each report still follows the same counted draws. */
static void counted(const uint16_t *order, uint32_t n, const NgVisEvent *ev, uint32_t nev, int on, uint8_t *each, uint32_t *sums)
{
    uint32_t e = 0, sum = 0;
    for (uint32_t at = 0; at <= n; at++) {
        for (; e < nev && ev[e].draw == at; e++) {
            if (ev[e].method == 0x17CC) on = ev[e].value != 0;
            sums[e] = sum;
        }
        if (at == n) break;
        each[order[at]] = (uint8_t)on;
        if (on) sum += 1 + order[at] * 7919u;
    }
    assert(e == nev);
}
static uint32_t test_sink(int round)
{
    static uint16_t before[NG_DRAW_QUEUE], after[NG_DRAW_QUEUE];
    static uint32_t pos[NG_DRAW_QUEUE];
    static uint8_t was[NG_DRAW_QUEUE], is[NG_DRAW_QUEUE];
    static NgVisEvent ev[64];
    uint32_t sums[2][64] = {{0}}, n = s_ng.queued_count, nev = s_ng.vis_event_count, sunk;
    const int on = round % 5 == 0;
    for (uint32_t e = 0; e < nev; e++) { s_ng.vis_events[e].method = rnd(2) ? 0x17CC : 0x17D0; s_ng.vis_events[e].value = rnd(4) == 0; }
    memcpy(ev, s_ng.vis_events, sizeof ev);
    sands_flush_order(s_ng.queued, n, ev, nev, before);
    memcpy(after, before, n * 2);
    uint8_t *count = sands_flush_counted(ev, nev, n, on);
    sunk = sands_flush_sink(briefs(s_ng.queued, n), s_ng.queued, n, ev, nev, after, count);
    counted(before, n, s_ng.vis_events, nev, on, was, sums[0]);
    counted(after, n, ev, nev, on, is, sums[1]);
    assert(!memcmp(was, is, n) && !memcmp(sums[0], sums[1], sizeof sums[0]));
    for (uint32_t i = 0; count && i < n; i++) assert(count[i] == is[after[i]]);
    for (uint32_t i = 0; i < n; i++) pos[after[i]] = i;
    for (uint32_t a = 0; a < n; a++)
        for (uint32_t b = a + 1; b < n; b++)
            if (depends(&s_ng.queued[a], &s_ng.queued[b])) assert(pos[a] < pos[b]);
    assert(runs(after, n) + sunk <= runs(before, n));
    return sunk;
}

int main(void)
{
    test_coverage();
    test_pixel_centres();
    test_lifetime();
    test_seeded();
    static uint16_t order[NG_DRAW_QUEUE];

    // The first street (pass trace, 2026-12-16): the flush opens with shadow
    // draws, then main picture and shadow image alternate. Receivers sampling
    // the shadow, here at the end, join the main block.
    for (int first = 0; first < 2; first++) {
        memset(&s_ng, 0, sizeof s_ng);
        for (int k = 0; k < 9; k++) {
            for (int part = 0; part < 2; part++) {
                if ((part == 0) == (first == 0)) {
                    for (int j = 0; j < 2; j++) {
                        NgDraw *d = &s_ng.queued[s_ng.queued_count++];
                        d->color = img(3);
                    }
                } else {
                    for (int j = 0; j < 20; j++) {
                        NgDraw *d = &s_ng.queued[s_ng.queued_count++];
                        d->color = img(1); d->depth = img(2); d->textures[0].texture = img(10 + j % 3);
                    }
                }
            }
        }
        for (int j = 0; j < 30; j++) {
            NgDraw *d = &s_ng.queued[s_ng.queued_count++];
            d->color = img(1); d->depth = img(2); d->textures[0].texture = img(3);
        }
        uint64_t before = sands_pass_blocks;
        sands_flush_order(s_ng.queued, s_ng.queued_count, s_ng.vis_events, s_ng.vis_event_count, order);
        check(order);
        // One pass per target either way: the shadow draws read nothing of
        // the main picture, so they all go ahead of it, and the receivers
        // join the main pass.
        assert(runs(order, s_ng.queued_count) == 2u);
        assert(sands_pass_blocks - before == 2u);
        assert(s_ng.queued[order[0]].color == img(3));
    }

    // A receiver in between pins the shadow draws after it.
    memset(&s_ng, 0, sizeof s_ng);
    NgDraw *q = s_ng.queued;
    q[0].color = img(3);
    q[1].color = img(1); q[1].depth = img(2);
    q[2].color = img(1); q[2].depth = img(2); q[2].textures[3].texture = img(3);
    q[3].color = img(3);
    q[4].color = img(1); q[4].depth = img(2);
    s_ng.queued_count = 5;
    sands_flush_order(s_ng.queued, s_ng.queued_count, s_ng.vis_events, s_ng.vis_event_count, order);
    check(order);
    // The receiver keeps the later shadow draw after it; the last main draw
    // reads nothing and moves ahead of that shadow draw.
    assert(order[0] == 0 && order[1] == 1 && order[2] == 2 && order[3] == 4 && order[4] == 3);
    assert(runs(order, 5) == 3);

    // An event pins the stretch boundary.
    memset(&s_ng, 0, sizeof s_ng);
    for (int k = 0; k < 6; k++) {
        q[k].color = img(k & 1 ? 3 : 1);
        q[k].depth = k & 1 ? NULL : img(2);
    }
    s_ng.queued_count = 6;
    s_ng.vis_events[0].draw = 3; s_ng.vis_event_count = 1;
    sands_flush_order(s_ng.queued, s_ng.queued_count, s_ng.vis_events, s_ng.vis_event_count, order);
    check(order);
    assert(runs(order, 6) == 3); // main | shadow, shadow | main across the event

    // After an event, move the independent continuation to the front.
    memset(q, 0, 3 * sizeof *q);
    q[0].color = q[2].color = img(1); q[1].color = img(3);
    s_ng.queued_count = 3; s_ng.vis_events[0].draw = 1;
    sands_flush_order(q, 3, s_ng.vis_events, 1, order);
    check(order);
    assert(runs(order, 3) == 2);
    q[2].textures[0].texture = img(3);
    sands_flush_order(q, 3, s_ng.vis_events, 1, order);
    check(order);
    assert(runs(order, 3) == 3);

    // Random queues: few images so that conflicts are frequent, random events.
    for (int round = 0; round < 20000; round++) {
        memset(&s_ng, 0, sizeof s_ng);
        uint32_t n = 1 + rnd(round < 19000 ? 40 : NG_DRAW_QUEUE);
        int images = 2 + (int)rnd(6);
        for (uint32_t i = 0; i < n; i++) {
            NgDraw *d = &s_ng.queued[i];
            d->color = img(1 + (int)rnd(images));
            d->depth = rnd(3) ? img(20 + (int)rnd(3)) : NULL;
            if (rnd(4) == 0) d->depth = d->color == img(1) ? NULL : d->depth;
            for (int s = 0; s < 8; s++)
                if (rnd(5) == 0) d->textures[s].texture = rnd(2) ? img(1 + (int)rnd(images)) : img(100 + (int)rnd(5));
        }
        s_ng.queued_count = n;
        s_ng.vis_event_count = rnd(3) ? 0 : 1 + rnd(5);
        for (uint32_t e = 0, at = 0; e < s_ng.vis_event_count; e++) {
            at += rnd(n / 2 + 1);
            s_ng.vis_events[e].draw = at > n ? n : at;
        }
        sands_flush_order(s_ng.queued, s_ng.queued_count, s_ng.vis_events, s_ng.vis_event_count, order);
        check(order);
        // Never more passes than guest order, but for one at each boundary
        // between stretches: a stretch may end on another target than the
        // one the next stretch opens with.
        static uint16_t guest[NG_DRAW_QUEUE];
        uint32_t bounds = 0;
        for (uint32_t i = 0; i < n; i++) guest[i] = (uint16_t)i;
        for (uint32_t e = 0; e < s_ng.vis_event_count; e++)
            bounds += s_ng.vis_events[e].draw > 0 && s_ng.vis_events[e].draw < n &&
                      (e == 0 || s_ng.vis_events[e].draw != s_ng.vis_events[e - 1].draw);
        assert(runs(order, n) <= runs(guest, n) + bounds);
    }
    // The sword's shadow between two reports: main | shadow | main | bloom.
    memset(&s_ng, 0, sizeof s_ng);
    q[0].color = q[1].color = q[4].color = q[5].color = img(1);
    q[0].depth = q[1].depth = q[4].depth = q[5].depth = img(2); q[1].textures[0].texture = img(3);
    q[2].color = q[3].color = img(3); q[6].color = img(4); q[6].textures[0].texture = img(1);
    s_ng.queued_count = 7; s_ng.vis_event_count = 3;
    for (int k = 0; k < 3; k++) s_ng.vis_events[k] = (NgVisEvent){k == 0 ? 2 : k == 1 ? 4 : 5, 0x17D0, 0};
    sands_flush_order(q, 7, s_ng.vis_events, 3, order);
    assert(runs(order, 7) == 4);
    assert(sands_flush_sink(briefs(q, 7), q, 7, s_ng.vis_events, 3, order, sands_flush_counted(s_ng.vis_events, 3, 7, 0)) == 1);
    assert(runs(order, 7) == 3 && order[2] == 4 && order[3] == 5 && order[4] == 2 && order[5] == 3 && order[6] == 6);
    assert(s_ng.vis_events[0].draw == 2 && s_ng.vis_events[1].draw == 2 && s_ng.vis_events[2].draw == 3);
    // The same with the halos counted one by one, as map 1401 has it.
    for (int k = 0; k < 7; k++) order[k] = (uint16_t)k;
    const NgVisEvent halo[6] = {{4, 0x17C8, 1}, {4, 0x17CC, 1}, {5, 0x17CC, 0}, {5, 0x17D0, 0}, {6, 0x17C8, 1}, {6, 0x17D0, 0}};
    memcpy(s_ng.vis_events, halo, sizeof halo);
    uint8_t *count = sands_flush_counted(s_ng.vis_events, 6, 7, 0);
    assert(count[4] == 1 && !count[3] && !count[5]);
    assert(sands_flush_sink(briefs(q, 7), q, 7, s_ng.vis_events, 6, order, count) == 1 && runs(order, 7) == 3);
    assert(count[2] == 1 && !count[3] && !count[4] && s_ng.vis_events[1].draw == 2 && s_ng.vis_events[3].draw == 3 && s_ng.vis_events[4].draw == 4);
    // The last halo's count ends behind the picture's last draw.
    for (int k = 0; k < 7; k++) order[k] = (uint16_t)k;
    const NgVisEvent last[4] = {{4, 0x17CC, 1}, {5, 0x17D0, 0}, {6, 0x17CC, 0}, {6, 0x17D0, 0}};
    memcpy(s_ng.vis_events, last, sizeof last);
    count = sands_flush_counted(s_ng.vis_events, 4, 7, 0);
    assert(sands_flush_sink(briefs(q, 7), q, 7, s_ng.vis_events, 4, order, count) == 1 && runs(order, 7) == 3);
    assert(count[2] == 1 && count[3] == 1 && !count[4] && s_ng.vis_events[2].draw == 4 && s_ng.vis_events[3].draw == 4);
    uint32_t sunk = 0;
    for (int round = 0; round < 60000; round++) {
        memset(&s_ng, 0, sizeof s_ng);
        uint32_t n = 3 + rnd(24), i = 0;
        while (i < n) {                                         // runs, as in a frame
            const int color = 1 + (int)rnd(4), depth = color <= 2 && rnd(4) ? 20 + color : 0, reads = rnd(3) ? 0 : 1 + (int)rnd(5);
            for (uint32_t k = 1 + rnd(4); k && i < n; k--, i++) {
                s_ng.queued[i].color = img(color); s_ng.queued[i].depth = img(depth);
                if (reads != color) s_ng.queued[i].textures[rnd(8)].texture = img(reads);
                if (!rnd(40)) s_ng.queued[i].key.composite = 2;
            }
        }
        s_ng.queued_count = n; s_ng.vis_event_count = 1 + rnd(5);
        for (uint32_t e = 0, at = 0; e < s_ng.vis_event_count; e++) { at += rnd(n / 2 + 1); s_ng.vis_events[e].draw = at > n ? n : at; }
        sunk += test_sink(round);
    }
    assert(sunk > 1000);
    sands_pass_stats(0);
    printf("passes: %u runs moved behind a report; ordering and 20000 attachment lifetime comparisons OK\n", sunk);
    return 0;
}
