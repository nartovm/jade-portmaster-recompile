/* Draws of one queue flush in render pass order (included by the native
 * renderer, before ng_flush_draws).
 *
 * rePOP encodes the queue in guest order and opens a render pass whenever the
 * target changes. On the first street the game draws each character into the
 * main picture and then into one 256x256 shadow image, so a flush of ~390
 * draws opened ~18 passes. A pass costs the Mali driver ~0.17 ms of CPU, and
 * the GPU stores and reloads the whole target each time.
 *
 * A draw may move ahead of draws on other targets when it reads none of their
 * targets, they read none of its targets, and they share no colour or depth
 * image: then no pixel either of them writes depends on the other. Draws on
 * the same targets keep their guest order. Visibility events stay where they
 * are: draws move only within the stretch between two events, where counting
 * is either on or off for all of them, so every report keeps the same draws. */

/* What the ordering reads of a draw. A queued draw is 1 KiB and a flush holds
 * hundreds, so each walk over the queue itself missed the shared cache again;
 * this table (32 bytes a draw) is filled in the first walk. `reads` holds one
 * bit for each sampled texture, found by its address: draws whose bits do not
 * meet an image's bit do not sample that image, the others are looked at. */
typedef struct {
    SDL_GPUTexture *color, *depth;
    uint64_t reads;
    uint8_t composite, full_overwrite, full_zs;
} SandsBrief;

static inline uint64_t sands_image_bit(const SDL_GPUTexture *image)
{
    return 1ull << ((uint64_t)(uintptr_t)image * 0x9E3779B97F4A7C15ull >> 58);
}

static inline void sands_brief(SandsBrief *v, const NgDraw *d)
{
    v->color = d->color; v->depth = d->depth;
    v->reads = 0;
    for (int s = 0; s < 8; s++)
        if (d->textures[s].texture) v->reads |= sands_image_bit(d->textures[s].texture);
    v->composite = d->key.composite && d->key.composite < 8;   /* the sums; level.h's are plain full draws */
    v->full_overwrite = d->sands_full_overwrite != 0; v->full_zs = d->sands_full_zs != 0;
}

enum { SANDS_PASS_BLOCKS = 128, SANDS_PASS_IMAGES = 32, SANDS_PASS_WORDS = SANDS_PASS_BLOCKS / 64 };

static uint64_t sands_pass_runs, sands_pass_blocks; /* passes in guest order, after ordering */

/* Order q[0..n), v[0..n) in short, by blocks; order[] gets base + index. `open` is the draw
 * encoded just before the stretch, if any. Returns the number of passes the
 * stretch opens, or -1 when it has too many targets or blocks to order.
 *
 * Draws first gather into blocks: a draw joins the last block on its targets
 * unless a later block conflicts with it. In creation order the blocks are a
 * valid order. A block must follow each earlier block it conflicts with; any
 * order that keeps those pairs keeps every conflicting pair of draws, so the
 * blocks are then scheduled: the next block on the open pass's targets when
 * one is ready, else the ready block whose targets have the fewest draws left
 * (creation order when that opens more passes).
 * Small targets (the shadow image) then come before the main picture rather
 * than splitting it: the game draws the shadow casters between the main
 * picture's draws and samples the shadow image later in the frame. */
static int sands_pass_order(const SandsBrief *v, const NgDraw *q, uint32_t n, uint16_t *order, uint32_t base,
                            const SandsBrief *open)
{
    static uint16_t next[NG_DRAW_QUEUE];
    static struct {
        SDL_GPUTexture *color, *depth;
        uint32_t reads, writes, draws, pair;
        uint16_t head, tail;
        uint64_t after[SANDS_PASS_WORDS];
    } b[SANDS_PASS_BLOCKS];
    static uint32_t left[SANDS_PASS_BLOCKS];
    SDL_GPUTexture *image[SANDS_PASS_IMAGES];
    uint64_t bit[SANDS_PASS_IMAGES], targets = 0;
    uint64_t done[SANDS_PASS_WORDS] = {0};
    uint32_t images = 0, nb = 0, i, k, j, w, out = 0, runs = 0, cur = UINT32_MAX, first;
    for (i = 0; i < n; i++) {
        SDL_GPUTexture *t[2] = {v[i].color, v[i].depth};
        if (i && t[0] == v[i - 1].color && t[1] == v[i - 1].depth) continue;
        for (k = 0; k < 2; k++) {
            uint32_t r = 0;
            if (!t[k]) continue;
            while (r < images && image[r] != t[k]) r++;
            if (r == images) {
                if (images == SANDS_PASS_IMAGES) return -1;
                targets |= bit[images] = sands_image_bit(t[k]);
                image[images++] = t[k];
            }
        }
    }
    for (i = 0; i < n; i++) {
        const SandsBrief *d = &v[i];
        uint32_t reads = 0, writes = 0, r, s;
        int at = -1;
        for (r = 0; r < images; r++)
            if (image[r] == d->color || image[r] == d->depth) writes |= 1u << r;
        if (d->reads & targets)
            for (r = 0; r < images; r++)
                for (s = 0; s < 8 && (d->reads & bit[r]); s++)
                    if (q[i].textures[s].texture == image[r]) { reads |= 1u << r; break; }
        /* The last block on the same targets, unless a later block conflicts. */
        for (s = nb; s-- > 0;) {
            if (b[s].color == d->color && b[s].depth == d->depth) { at = (int)s; break; }
            if ((reads & b[s].writes) || (writes & (b[s].reads | b[s].writes))) break;
        }
        if (at < 0) {
            if (nb == SANDS_PASS_BLOCKS) return -1;
            at = (int)nb++;
            b[at].color = d->color; b[at].depth = d->depth;
            b[at].reads = b[at].writes = b[at].draws = 0;
            b[at].head = (uint16_t)i;
        } else
            next[b[at].tail] = (uint16_t)i;
        b[at].tail = (uint16_t)i;
        b[at].reads |= reads; b[at].writes |= writes; b[at].draws++;
    }
    /* Conflicts between blocks, and the draws left on each pair of targets
     * (counted on the pair's first block). */
    for (k = 0; k < nb; k++) {
        memset(b[k].after, 0, sizeof b[k].after);
        b[k].pair = k;
        for (j = 0; j < k; j++) {
            if ((b[k].reads & b[j].writes) || (b[k].writes & (b[j].reads | b[j].writes)))
                b[k].after[j / 64] |= 1ull << (j % 64);
            if (b[k].pair == k && b[j].color == b[k].color && b[j].depth == b[k].depth) b[k].pair = j;
        }
        left[k] = 0;
        left[b[k].pair] += b[k].draws;
        if (open && cur == UINT32_MAX && b[k].color == open->color && b[k].depth == open->depth) cur = b[k].pair;
    }
    first = cur;
    for (w = 0; w < nb; w++) {
        uint32_t pick = UINT32_MAX;
        for (k = 0; k < nb; k++) {
            int ready = !(done[k / 64] >> (k % 64) & 1);
            for (j = 0; ready && j < SANDS_PASS_WORDS; j++) ready = !(b[k].after[j] & ~done[j]);
            if (!ready) continue;
            if (b[k].pair == cur) { pick = k; break; }
            if (pick == UINT32_MAX || left[b[k].pair] < left[b[pick].pair]) pick = k;
        }
        if (b[pick].pair != cur) { cur = b[pick].pair; runs++; }
        done[pick / 64] |= 1ull << (pick % 64);
        left[cur] -= b[pick].draws;
        for (i = b[pick].head;; i = next[i]) {
            order[out++] = (uint16_t)(base + i);
            if (i == b[pick].tail) break;
        }
    }
    if (runs > nb - (first == 0)) { /* the heuristic lost to creation order: take that */
        for (out = 0, k = 0; k < nb; k++)
            for (i = b[k].head;; i = next[i]) {
                order[out++] = (uint16_t)(base + i);
                if (i == b[k].tail) break;
            }
        runs = nb - (first == 0);
    }
    return (int)runs;
}

/* The encode order of a queue, stretch by stretch between visibility events.
 * A stretch that cannot be ordered keeps guest order. */
static void sands_flush_order(const SandsBrief *v, const NgDraw *q, uint32_t n, const NgVisEvent *ev, uint32_t nev,
                              uint16_t *order)
{
    uint32_t start = 0, e = 0, i;
    while (start < n) {
        uint32_t end = n, blocks = 0;
        int got = -1;
        while (e < nev && ev[e].draw <= start) e++;
        if (e < nev && ev[e].draw < n) end = ev[e].draw;
        for (i = start + 1, sands_pass_runs++; i < end; i++)
            sands_pass_runs += v[i].color != v[i - 1].color || v[i].depth != v[i - 1].depth;
        if (end - start > 2 || (start && end - start == 2))
            got = sands_pass_order(v + start, q + start, end - start, order + start, start,
                                   start ? &v[order[start - 1]] : NULL);
        if (got >= 0) blocks = (uint32_t)got;
        else {
            for (i = start, blocks = 1; i < end; i++) {
                order[i] = (uint16_t)i;
                if (i > start) blocks += v[i].color != v[i - 1].color || v[i].depth != v[i - 1].depth;
            }
        }
        sands_pass_blocks += blocks;
        start = end;
    }
}

/* For each place in the encode order, 0 to n: whether visibility counts the
 * draw there, after the events at that place. `counting`: at the start. NULL
 * when it never does. */
static uint8_t *sands_flush_counted(const NgVisEvent *ev, uint32_t nev, uint32_t n, int counting)
{
    static uint8_t counted[NG_DRAW_QUEUE + 1];
    if (!nev && !counting) return NULL;
    for (uint32_t at = 0, e = 0; at <= n; at++) {
        for (; e < nev && ev[e].draw <= at; e++)
            if (ev[e].method == 0x17CC) counting = ev[e].value != 0;
        counted[at] = counting != 0;
    }
    return counted;
}
static int sands_sink_enabled(void)
{
    static int on = -1;
    if (on < 0) { const char *e = getenv("SANDS_SINK"); on = !e || *e != '0'; }
    return on;
}

/* Between two visibility events the order above is free, across them it is not:
 * with a lamp's halo in view the title draws the sword's shadow, then asks
 * about the halo and draws it into the main picture, and the shadow image
 * splits the picture's pass in two: 640x480 of colour and depth stored and
 * loaded again. A run of draws without depth between two runs on the same
 * targets goes behind the second one when neither has to do with the other's
 * images and nothing counts it, neither where it is nor where it goes to. The
 * events between keep their place among the draws that stay and move with them,
 * as does counted[]. Returns the runs moved. */
static uint32_t sands_flush_sink(const SandsBrief *v, const NgDraw *q, uint32_t n, NgVisEvent *ev, uint32_t nev,
                                 uint16_t *order, uint8_t *counted)
{
    static uint16_t moved[64];
    uint32_t e, sunk = 0, at, b0, b1, y1;
    if (!nev || n < 3 || !sands_sink_enabled()) return 0;
#define SINK_SAME(a, b) (v[order[a]].color == v[order[b]].color && v[order[a]].depth == v[order[b]].depth)
    for (b0 = 1; b0 < n; b0++) {
        const SandsBrief *d = &v[order[b0]];
        SDL_GPUTexture *front, *zs;
        uint64_t reads = 0, bit;
        int fits;
        uint32_t with;
        if (SINK_SAME(b0 - 1, b0) || d->depth || d->composite) continue;
        for (b1 = b0; b1 < n && SINK_SAME(b0, b1); b1++) reads |= v[order[b1]].reads;
        if (b1 == n || b1 - b0 > 64 || !SINK_SAME(b0 - 1, b1)) { b0 = b1 - 1; continue; }
        for (y1 = b1; y1 < n && SINK_SAME(b1, y1); y1++) {}
        front = v[order[b1]].color; zs = v[order[b1]].depth;
        /* What moves reads neither image of the pass, and the pass not what moves writes. */
        fits = front != d->color && zs != d->color;
        if (reads & (sands_image_bit(front) | (zs ? sands_image_bit(zs) : 0)))
            for (at = b0; fits && at < b1; at++)
                for (int s = 0; s < 8; s++) {
                    const SDL_GPUTexture *read = q[order[at]].textures[s].texture;
                    fits &= !read || (read != front && read != zs);
                }
        bit = sands_image_bit(d->color);
        for (at = b0; fits && at < b1; at++) fits = !counted[at];
        /* Where they go to: behind the events at y1 too, which end the count
         * of the last halo, or else before them. */
        with = !counted[y1];
        fits = fits && (with || !counted[y1 - 1]);
        for (at = b0; fits && at < b1; at++) fits = !v[order[at]].composite;
        for (at = b1; fits && at < y1; at++) {
            const uint32_t i = order[at];
            if (v[i].reads & bit)
                for (int s = 0; s < 8; s++) fits &= q[i].textures[s].texture != d->color;
            fits &= !v[i].composite;
        }
        for (e = 0; fits && e < nev; e++) fits = !(ev[e].draw > b0 && ev[e].draw < b1);
        if (!fits) { b0 = b1 - 1; continue; }
        at = b1 - b0;
        memcpy(moved, order + b0, at * sizeof *order);
        memmove(order + b0, order + b1, (y1 - b1) * sizeof *order);
        memcpy(order + y1 - at, moved, at * sizeof *order);
        memmove(counted + b0, counted + b1, y1 - b1);
        memset(counted + y1 - at, 0, at);
        for (e = 0; e < nev; e++) if (ev[e].draw >= b1 && ev[e].draw < y1 + with) ev[e].draw -= at;
        sunk++;
        b0 = y1 - at - 1;                           /* the moved run may go on behind the next one */
    }
#undef SINK_SAME
    return sunk;
}

static uint64_t sands_pass_sunk;
static void sands_pass_stats(uint32_t frames)
{
    static uint64_t runs, blocks, sunk;
    if (frames)
        fprintf(stderr, "[SANDS] draw runs per frame: %.1f in guest order, %.1f after ordering, %.2f moved behind a report\n",
                (double)(sands_pass_runs - runs) / frames, (double)(sands_pass_blocks - blocks) / frames, (double)(sands_pass_sunk - sunk) / frames);
    runs = sands_pass_runs; blocks = sands_pass_blocks; sunk = sands_pass_sunk;
}

/* Only a guaranteed future overwrite kills an image. Absence of a reader
 * before the batch ends proves nothing: the executor can still sample the
 * surface in a later flush or frame. Keep the table small. Overflow merely
 * loses a discard opportunity. Work backwards in final encode order. */
enum { SANDS_SKIP_DRAW = 1, SANDS_DROP_COLOR = 2, SANDS_DROP_ZS = 4 };
typedef struct {
    SDL_GPUTexture *image[SANDS_PASS_IMAGES];
    unsigned n;
} SandsOverwrites;

static int sands_overwrite_known(const SandsOverwrites *set, SDL_GPUTexture *image)
{
    for (unsigned i = 0; i < set->n; ++i)
        if (set->image[i] == image) return 1;
    return 0;
}

/* seed: images known to be fully overwritten after this batch before anyone
 * reads them (frame-scratch depth at the frame's last batch, discard.h).
 * counted: sands_flush_counted, or NULL.
 * Seeding only drops their final store; only colour images let a draw be
 * skipped, so seed depth/stencil images only. */
static void sands_pass_lifetime_seeded(const SandsBrief *v, const NgDraw *q, uint32_t n, const uint16_t *order,
                                       uint8_t *flags, int eliminate, const uint8_t *counted,
                                       SDL_GPUTexture *const *seed, unsigned nseed)
{
    SandsOverwrites set = {0};
    for (unsigned i = 0; i < nseed && set.n < SANDS_PASS_IMAGES; ++i)
        if (seed[i] && !sands_overwrite_known(&set, seed[i])) set.image[set.n++] = seed[i];
    const SandsBrief *next = NULL;
    unsigned stores = 0;
    for (uint32_t i = n; i-- > 0;) {
        const SandsBrief *d = v + order[i];
        int color_dead = sands_overwrite_known(&set, d->color);
        if (eliminate && color_dead && !d->depth && !d->composite && !(counted && counted[i])) {
            /* No depth/stencil, queries or other side effects. Keep the
             * handoff clear for the surviving overwrite. */
            flags[i] = SANDS_SKIP_DRAW;
            continue;
        }
        /* A pass stores the value after its LAST surviving draw. Removing
         * a whole intervening pass can join two runs on the same pair. */
        if (!next || d->color != next->color || d->depth != next->depth)
            stores = (color_dead ? SANDS_DROP_COLOR : 0) |
                     (sands_overwrite_known(&set, d->depth) ? SANDS_DROP_ZS : 0);
        /* Redirected composites can insert a load/add pass here. Neither
         * the frame nor the temporary sum may be discarded ahead of it. */
        if (d->composite) stores = 0;
        flags[i] = (uint8_t)stores;
        next = d;

        SDL_GPUTexture *t[2] = {d->color, d->depth};
        int overwrite[2] = {d->full_overwrite, d->full_zs};
        for (unsigned k = 0; k < 2; ++k) {
            if (!t[k]) continue;
            /* Even a partial attachment operation can need old pixels.
             * Only propagate the proof past it if it was eliminated. */
            for (unsigned j = 0; j < set.n; ++j)
                if (set.image[j] == t[k]) { set.image[j] = set.image[--set.n]; break; }
            if (overwrite[k] && !d->composite && set.n < SANDS_PASS_IMAGES)
                set.image[set.n++] = t[k];
        }
        uint64_t kept = 0;
        for (unsigned j = 0; j < set.n; ++j) kept |= sands_image_bit(set.image[j]);
        if (!(d->reads & kept)) continue;
        for (unsigned k = 0; k < 8 && set.n; ++k) {
            SDL_GPUTexture *sample = q[order[i]].textures[k].texture;
            if (!sample) continue;
            for (unsigned j = 0; j < set.n; ++j)
                if (set.image[j] == sample) { set.image[j] = set.image[--set.n]; break; }
        }
    }
}

static void sands_pass_lifetime(const SandsBrief *v, const NgDraw *q, uint32_t n, const uint16_t *order,
                                uint8_t *flags, int eliminate, const uint8_t *counted)
{
    sands_pass_lifetime_seeded(v, q, n, order, flags, eliminate, counted, NULL, 0);
}
