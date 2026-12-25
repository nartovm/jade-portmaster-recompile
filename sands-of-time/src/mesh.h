/* A mesh of the title drawn by reference.
 *
 * A mesh whose vertices move (leaves, water, cloth) has no strips of its own:
 * the title writes it out in full in every frame, 36 bytes for each corner of
 * each triangle, a corner that six triangles share six times. In the aviary
 * (map 2201) that is 5,700 triangles and 617 KB a frame: written by the
 * title, copied by the executor, packed, copied by the encoder, and each
 * thread's share of the 256 KB of L2 goes with it.
 *
 * The lists of triangles hardly ever change, though. Tables made from one the
 * first time it is drawn name its distinct corners and the places of each
 * triangle's three among them; a sum of the list, taken at every draw, tells
 * whether they still hold. A draw then travels as a pointer to the tables and
 * a copy of the arrays as they are now; the executor packs the distinct
 * corners from there. The graphics chip works out each of them once, and the
 * picture is the same.
 *
 * Every array is copied, not only the title's scratch memory: it draws the
 * sand tanks one after another from the same positions, written anew for each.
 * By pointer they all came out as the last one. */
#ifndef SANDS_MESH_H
#define SANDS_MESH_H
#include <stdint.h>
#include <string.h>
#if defined(__ARM_FEATURE_CRC32)
#include <arm_acle.h>
#endif

#define SANDS_MESH_PRIM 0x4D455348u     /* the kind of primitive of a record that is a SandsMeshDraw */
enum { SANDS_MESH_VERTEX = 36, SANDS_MESH_AHEAD = 12, SANDS_MESH_MOST = 21845 };

/* How a mesh fared against the depth map (cull.h). */
#ifndef SANDS_CULL_PAST
#define SANDS_CULL_PAST
typedef struct { uint32_t hidden, seen, run; } SandsCullPast;
#endif
typedef struct {
    uint32_t tris;
    SandsCullPast past;                 /* the executor's */
    uint32_t lo, count;                 /* the first position used and how many from there */
    uint32_t unique;
    uint64_t sum;                       /* sands_mesh_sum of the list */
    uint32_t uv_lo, uv_count;           /* the same of the texture coordinates */
    uint16_t at[];                      /* unique positions less lo, texture coordinates less uv_lo, 3 * tris places */
} SandsMesh;

typedef struct {
    const SandsMesh *mesh;
    const uint8_t *position, *normal, *colour; /* from vertex `lo` on; the last two may be NULL */
    const uint8_t *uv;                  /* from uv_lo on; NULL: none */
    uint32_t mask, alpha, plain;        /* colour = (its word | alpha) ^ mask; plain without an array */
} SandsMeshDraw;

static inline const uint16_t *sands_mesh_places(const SandsMesh *m) { return m->at + 2 * (size_t)m->unique; }
static inline uint32_t sands_mesh_colour(const SandsMeshDraw *m, uint32_t place)
{
    uint32_t c;
    if (!m->colour) return m->plain;
    memcpy(&c, m->colour + (size_t)place * 4, 4);
    return (c | m->alpha) ^ m->mask;
}

/* -- The title's side: tables from a list of triangles, 16 bytes each: three
 * positions, three texture coordinates, two words of its own -- */
typedef struct { uint32_t stamp[65536], now; uint16_t head[65536], next[65536]; } SandsMeshWork;
static inline size_t sands_mesh_room(uint32_t tris) { return sizeof(SandsMesh) + (size_t)tris * 18 + 2 * SANDS_MESH_AHEAD; }

/* Room for sands_mesh_room(tris) bytes at m; returns how many are kept. */
static inline size_t sands_mesh_make(SandsMesh *m, const uint16_t *list, uint32_t tris, SandsMeshWork *w)
{
    const uint32_t n = tris * 3;
    uint16_t *place = m->at, *where = place + n, *index = where + n;
    uint32_t unique = 0, lo = 65535, hi = 0, uv_lo = 65535, uv_hi = 0;
    if (!++w->now) { memset(w->stamp, 0, sizeof w->stamp); w->now = 1; }
    for (uint32_t t = 0; t < tris; t++, list += 8)
        for (uint32_t v = 0; v < 3; v++) {
            const uint16_t p = list[v], c = list[v + 3];
            uint32_t k = w->stamp[p] == w->now ? w->head[p] : 0xFFFFu;
            while (k != 0xFFFFu && where[k] != c) k = w->next[k];
            if (k == 0xFFFFu) {
                k = unique++;
                place[k] = p; where[k] = c;
                w->next[k] = w->stamp[p] == w->now ? w->head[p] : 0xFFFFu;
                w->stamp[p] = w->now; w->head[p] = (uint16_t)k;
                if (p < lo) lo = p;
                if (p > hi) hi = p;
                if (c < uv_lo) uv_lo = c;
                if (c > uv_hi) uv_hi = c;
            }
            *index++ = (uint16_t)k;
        }
    for (uint32_t k = 0; k < unique; k++) { place[k] = (uint16_t)(place[k] - lo); where[k] = (uint16_t)(where[k] - uv_lo); }
    memmove(m->at + unique, where, unique * 2);
    memmove(m->at + 2 * (size_t)unique, where + n, n * 2);
    memset(&m->past, 0, sizeof m->past);
    m->tris = tris; m->lo = lo; m->count = hi - lo + 1; m->unique = unique; m->uv_lo = uv_lo; m->uv_count = uv_hi - uv_lo + 1;
    return sizeof(SandsMesh) + ((size_t)unique * 2 + n) * 2 + 2 * SANDS_MESH_AHEAD;
}
/* A draw with its arrays behind it: how many words, and the copies. The title
 * may write the arrays again as soon as its call returns. */
static inline uint32_t sands_mesh_words(const SandsMesh *m, int normals, int colours)
{
    return (uint32_t)sizeof(SandsMeshDraw) / 4 + m->count * (3u + (normals ? 3 : 0) + (colours ? 1 : 0)) + m->uv_count * 2;
}
static inline void sands_mesh_take(SandsMeshDraw *d, const SandsMesh *m, const uint8_t *position, const uint8_t *normal,
                                   const uint8_t *colour, const uint8_t *uv)
{
    uint8_t *own = (uint8_t *)(d + 1);
#define SANDS_MESH_TAKE(from, first, count, size) (!(from) ? NULL : \
        (memcpy(own, (from) + (size_t)(first) * (size), (size_t)(count) * (size)), own += (size_t)(count) * (size), (const uint8_t *)own - (size_t)(count) * (size)))
    d->mesh = m;
    d->position = SANDS_MESH_TAKE(position, m->lo, m->count, 12);
    d->normal = SANDS_MESH_TAKE(normal, m->lo, m->count, 12);
    d->colour = SANDS_MESH_TAKE(colour, m->lo, m->count, 4);
    d->uv = SANDS_MESH_TAKE(uv, m->uv_lo, m->uv_count, 8);
#undef SANDS_MESH_TAKE
}
/* Of what the tables are made from: twelve bytes of a triangle's sixteen. */
static inline uint64_t sands_mesh_sum(const uint16_t *list, uint32_t tris)
{
#if defined(__ARM_FEATURE_CRC32)
    uint32_t a = ~tris, b = tris;
    for (uint32_t t = 0; t < tris; t++, list += 8) {
        uint64_t x;
        uint32_t y;
        memcpy(&x, list, 8);
        memcpy(&y, list + 4, 4);
        a = __crc32cd(a, x);
        b = __crc32cw(b, y);
    }
    return (uint64_t)a << 32 | b;
#else
    uint64_t h = tris;
    for (uint32_t t = 0; t < tris; t++, list += 8) {
        uint64_t x;
        uint32_t y;
        memcpy(&x, list, 8);
        memcpy(&y, list + 4, 4);
        h = (h ^ x) * 0x9E3779B97F4A7C15ull; h ^= h >> 29;
        h = (h ^ y) * 0xBF58476D1CE4E5B9ull; h ^= h >> 32;
    }
    return h;
#endif
}

/* -- Strips: the title draws a patch of water a row at a time, corners a, b,
 * a + 1, b + 1 ... of the same two arrays. All its rows make one list. -- */
typedef struct { uint32_t count; uint16_t a, b; } SandsStrip;
enum { SANDS_STRIPS_MOST = 256 };
static inline uint32_t sands_strips_tris(const SandsStrip *s, uint32_t n)
{
    uint32_t tris = 0;
    for (uint32_t i = 0; i < n; i++) tris += s[i].count > 2 ? s[i].count - 2 : 0;
    return tris;
}
static inline uint64_t sands_strips_sum(const SandsStrip *s, uint32_t n)
{
    uint64_t h = n;
    for (uint32_t i = 0; i < n; i++) {
        h = (h ^ ((uint64_t)s[i].count << 32 | (uint32_t)s[i].a << 16 | s[i].b)) * 0x9E3779B97F4A7C15ull;
        h ^= h >> 29;
    }
    return h;
}
/* The list sands_mesh_make takes, 8 numbers for each triangle; every second
 * one the other way round, as the graphics chip turns them. */
static inline void sands_strips_list(const SandsStrip *s, uint32_t n, uint16_t *out)
{
    for (; n--; s++)
        for (uint32_t i = 0; i + 2 < s->count; i++, out += 8) {
            const uint32_t at[3] = {i + (i & 1), i + !(i & 1), i + 2};
            for (uint32_t v = 0; v < 3; v++) out[v] = (uint16_t)((at[v] & 1 ? s->b : s->a) + at[v] / 2);
            memset(out + 3, 0, 5 * sizeof *out);
        }
}

/* -- The executor's side -- */
/* The first `n` corners written out as the title does. */
static inline void sands_mesh_flat(const SandsMeshDraw *m, uint32_t n, uint8_t *out)
{
    const uint16_t *place = m->mesh->at, *where = place + m->mesh->unique, *index = sands_mesh_places(m->mesh);
    for (uint32_t i = 0; i < n; i++, out += SANDS_MESH_VERTEX) {
        const uint32_t p = place[index[i]], c = sands_mesh_colour(m, p);
        const uint32_t bgra = (c & 0xFF00FF00u) | (c & 0xFFu) << 16 | (c >> 16 & 0xFFu);
        memcpy(out, m->position + (size_t)p * 12, 12);
        if (m->normal) memcpy(out + 12, m->normal + (size_t)p * 12, 12);
        else memset(out + 12, 0, 12);
        memcpy(out + 24, &bgra, 4);
        if (m->uv) memcpy(out + 28, m->uv + (size_t)where[index[i]] * 8, 8);
        else memset(out + 28, 0, 8);
    }
}
#ifdef SANDS_COMPACT_H
/* Can a program with these inputs be fed from the arrays? The plans are of the
 * 36 bytes above. */
static inline int sands_mesh_fits(uint32_t layout, uint32_t ninputs, const FetchPlan *plan)
{
    if (!layout) return 0;
    for (uint32_t a = 0; a < ninputs; a++) {
        const uint32_t kind = sands_vl_kind(layout, a), at = (uint32_t)plan[a].offset;
        if (plan[a].kind == FETCH_VALUE) continue;
        if (at == 24 ? plan[a].kind != FETCH_COLOR || kind != SANDS_VL_UB4 :
            plan[a].kind != FETCH_FLOAT || !(at == 28 ? kind <= SANDS_VL_F2 : (at == 0 || at == 12) && kind <= SANDS_VL_F3)) return 0;
    }
    return 1;
}
/* The distinct corners in the given layout. */
static inline void sands_mesh_fill(uint8_t *restrict out, const SandsMeshDraw *m, uint32_t layout, uint32_t ninputs, const FetchPlan *plan)
{
    static const float none[4];
    const uint32_t pitch = sands_vl_stride(layout), tile = 4096 / pitch, all = m->mesh->unique;
    for (uint32_t first = 0; first < all; first += tile, out += (size_t)tile * pitch) {
        const uint32_t count = all - first < tile ? all - first : tile;
        const uint16_t *place = m->mesh->at + first, *where = place + all;
        uint32_t at = 0;
        for (uint32_t a = 0; a < ninputs; a++) {
            const uint32_t kind = sands_vl_kind(layout, a), from = (uint32_t)plan[a].offset;
            const uint8_t *base = from == 0 ? m->position : from == 12 ? m->normal : m->uv;
            uint8_t *d = out + at;
            at += sands_vl_bytes(kind);
            if (plan[a].kind == FETCH_VALUE) sands_vl_fill(d, pitch, count, plan[a].value, kind);
            else if (from == 24) {
                for (uint32_t i = 0; i < count; i++, d += pitch) {
                    const uint32_t c = sands_mesh_colour(m, place[i]);
                    if (m->colour) __builtin_prefetch(m->colour + (size_t)place[i + SANDS_MESH_AHEAD] * 4);
                    memcpy(d, &c, 4);
                }
            } else if (!base) sands_vl_fill(d, pitch, count, none, kind);
            else {
                const uint16_t *which = from == 28 ? where : place;
                const size_t step = from == 28 ? 8 : 12;
#define SANDS_MESH_EACH(store) for (uint32_t i = 0; i < count; i++, d += pitch) { \
                    const uint8_t *s = base + which[i] * step;                         \
                    __builtin_prefetch(base + which[i + SANDS_MESH_AHEAD] * step);     \
                    store; }
                if (kind == SANDS_VL_F3) SANDS_MESH_EACH(memcpy(d, s, 8); memcpy(d + 8, s + 8, 4))
                else if (kind == SANDS_VL_F2) SANDS_MESH_EACH(memcpy(d, s, 8))
                else SANDS_MESH_EACH(memcpy(d, s, 4))
#undef SANDS_MESH_EACH
            }
        }
    }
}
#endif
#endif
