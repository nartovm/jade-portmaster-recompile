/* Vertices no wider than the title's own.
 *
 * Every input of a vertex program was widened to four floats and a vertex
 * padded to 1, 2, 4 or 8 of them: 64 or 128 bytes for the title's 24 to 44.
 * The executor wrote them, the encoder copied them, the GPU copied them and
 * then fetched them, all through one 32-bit memory bus and one small L2.
 *
 * Here an input keeps its component count and a colour its four bytes; the
 * GPU's fetch supplies the missing 0, 0, 1 and divides the bytes by 255, as
 * the wide form did. Shorts and packed normals are still converted here, to
 * as many floats as they have components: the GPU's rules for those differ.
 *
 * The layout is a pipeline's vertex_stride: three bits an input under the top
 * bit. Older values (0 for HwVertex, 16 to 128 for the wide form) keep their
 * meaning. SANDS_COMPACT_VERTICES=0 returns the wide form. */
#ifndef SANDS_COMPACT_H
#define SANDS_COMPACT_H
#include "sands_vfetch_neon.h"

#define SANDS_VL_MARK 0x80000000u
enum { SANDS_VL_F1 = 1, SANDS_VL_F2, SANDS_VL_F3, SANDS_VL_F4, SANDS_VL_UB4, SANDS_VL_INPUTS = 8 };

static inline uint32_t sands_vl_bytes(uint32_t kind)
{
    return kind == SANDS_VL_UB4 ? 4 : kind * 4;
}

static inline uint32_t sands_vl_kind(uint32_t layout, uint32_t input)
{
    return layout >> (3 * input) & 7;
}

/* The width an input needs, from its array's state alone, so that a stored
 * vertex and a later draw that reuses it always agree. No array: the current
 * value, whose four floats can be anything. */
static inline uint32_t sands_vl_input(uint32_t type, uint32_t size, int array)
{
    if (!array || !size) return SANDS_VL_F4;
    if (size > 4) size = 4;
    switch (type) {
    case 0: case 4: return SANDS_VL_UB4;
    case 6: return SANDS_VL_F3;
    case 1: case 2: case 5: return size;
    default: return SANDS_VL_F4;
    }
}

/* Bytes from one vertex to the next, for any vertex_stride but zero. */
static inline uint32_t sands_vl_stride(uint32_t layout)
{
    uint32_t bytes = 0;
    if (!(layout & SANDS_VL_MARK)) return layout;
    for (uint32_t i = 0; i < SANDS_VL_INPUTS; i++) bytes += sands_vl_bytes(sands_vl_kind(layout, i));
    return bytes;
}

/* Inputs are filled from the first, without a gap. */
static inline int sands_vl_valid(uint32_t layout)
{
    uint32_t i = 0;
    if ((layout & 0xFF000000u) != SANDS_VL_MARK) return 0;
    while (i < SANDS_VL_INPUTS && sands_vl_kind(layout, i)) if (sands_vl_kind(layout, i++) > SANDS_VL_UB4) return 0;
    return i && !(i < SANDS_VL_INPUTS && (layout & 0xFFFFFFu) >> (3 * i));
}

/* The next multiple of any stride. */
static inline uint32_t sands_vl_round(uint32_t at, uint32_t stride)
{
    uint32_t over = at % stride;
    return over ? at + stride - over : at;
}

/* Bytes B, G, R, A of a D3D colour in the order the GPU reads. */
static inline uint32_t sands_vl_color(uint32_t bgra)
{
    uint32_t v = __builtin_bswap32(bgra);
    return v >> 8 | v << 24;
}

static inline void sands_vl_convert(uint8_t *d, const uint8_t *s, const FetchPlan *p, uint32_t bytes)
{
    uint8_t wide[16];
    if (p->kind == FETCH_PACKED) sands_vfetch_packed(wide, s);
    else sands_vfetch_shorts(wide, s, p->kind == FETCH_SHORTN, p->size);
    memcpy(d, wide, bytes);
}

/* One input of a run of in-bounds vertices. The payload widths are literals
 * for the compiler: a fixed-size memcpy is one or two moves. */
static inline void sands_vl_run(uint8_t *restrict d, uint32_t pitch, const uint16_t *uniq, uint32_t first,
                                uint32_t count, const FetchPlan *p, uint32_t kind)
{
    const uint8_t *base = p->base + p->offset;
    const size_t stride = p->stride;
    if (uniq) uniq += first;
    else base += first * stride;
#if defined(__clang__) && defined(__aarch64__)
#define SANDS_VL_LOOP _Pragma("clang loop unroll(disable)")
#else
#define SANDS_VL_LOOP
#endif
#define SANDS_VL_EACH(store) do {                                          \
    if (uniq) {                                                            \
        SANDS_VL_LOOP                                                      \
        for (uint32_t i = 0; i < count; i++, d += pitch) {                 \
            const uint8_t *s = base + uniq[i] * stride;                    \
            store;                                                         \
        }                                                                  \
    } else {                                                               \
        const uint8_t *s = base;                                           \
        SANDS_VL_LOOP                                                      \
        for (uint32_t i = 0; ; s += stride, d += pitch) {                  \
            store;                                                         \
            if (++i == count) break;                                       \
        }                                                                  \
    }                                                                      \
    return;                                                                \
} while (0)
    switch (p->kind) {
    case FETCH_FLOAT:
        switch (kind) {
        case SANDS_VL_F1: SANDS_VL_EACH(memcpy(d, s, 4));
        case SANDS_VL_F2: SANDS_VL_EACH(memcpy(d, s, 8));
        case SANDS_VL_F3: SANDS_VL_EACH(memcpy(d, s, 8); memcpy(d + 8, s + 8, 4));
        case SANDS_VL_F4: SANDS_VL_EACH(memcpy(d, s, 16));
        }
        return;
    case FETCH_COLOR:
        SANDS_VL_EACH(uint32_t v; memcpy(&v, s, 4); v = sands_vl_color(v); memcpy(d, &v, 4));
    case FETCH_UBYTE:
        if (p->size == 4) SANDS_VL_EACH(memcpy(d, s, 4));
        SANDS_VL_EACH(uint32_t v = 0xFF000000u; memcpy(&v, s, p->size); memcpy(d, &v, 4));
    default:
        SANDS_VL_EACH(sands_vl_convert(d, s, p, sands_vl_bytes(kind)));
    }
#undef SANDS_VL_EACH
#undef SANDS_VL_LOOP
}

/* The same four components for a run of vertices. */
static inline void sands_vl_fill(uint8_t *restrict d, uint32_t pitch, uint32_t count, const float value[4], uint32_t kind)
{
    static const uint8_t none[4] = {0, 0, 0, 255};
    const void *from = kind == SANDS_VL_UB4 ? (const void *)none : value;
    uint32_t bytes = sands_vl_bytes(kind);
    if (bytes == 16) for (uint32_t i = 0; i < count; i++) memcpy(d + (size_t)i * pitch, value, 16);
    else for (uint32_t i = 0; i < count; i++) memcpy(d + (size_t)i * pitch, from, bytes);
}

/* nv vertices in the given layout; uniq holds their guest indices, or NULL
 * for the first nv in order. max_ix bounds them, for the inline payload's
 * end. The plans are those the layout was made from. */
static inline void sands_vl_bulk(uint8_t *restrict out, const uint16_t *uniq, uint32_t nv, uint32_t max_ix,
                                 uint32_t ninputs, const FetchPlan *plan, uint32_t layout)
{
    const uint32_t pitch = sands_vl_stride(layout);
    uint32_t partial = 0, at = 0, done = 0;
    if (!nv) return;
    for (uint32_t a = 0; a < ninputs; a++)
        if (plan[a].kind != FETCH_VALUE && plan[a].limit && !sands_vfetch_fits(plan + a, max_ix)) partial |= 1u << a;

    /* An inline payload is usually this layout already, but for the order of
     * a colour's bytes. */
    if (!uniq && !partial && plan[0].kind != FETCH_VALUE && plan[0].stride == pitch) {
        uint32_t a = 0;
        for (at = 0; a < ninputs; at += sands_vl_bytes(sands_vl_kind(layout, a++))) {
            const FetchPlan *p = plan + a;
            if (p->base != plan[0].base || p->stride != pitch || p->offset != plan[0].offset + at ||
                !(p->kind == FETCH_FLOAT || p->kind == FETCH_COLOR || (p->kind == FETCH_UBYTE && p->size == 4))) break;
        }
        done = a == ninputs;
        if (done) memcpy(out, plan[0].base + plan[0].offset, (size_t)nv * pitch);
    }

    /* 4 KiB of output at a time, all its inputs, so each line is written while
     * it is in the L1. */
    const uint32_t tile = 4096 / pitch;
    for (uint32_t first = 0; first < nv; first += tile) {
        uint32_t count = nv - first < tile ? nv - first : tile;
        uint8_t *row = out + (size_t)first * pitch;
        at = 0;
        for (uint32_t a = 0; a < ninputs; a++) {
            const FetchPlan *p = plan + a;
            uint32_t kind = sands_vl_kind(layout, a);
            uint8_t *d = row + at;
            at += sands_vl_bytes(kind);
            if (done) {
                if (p->kind == FETCH_COLOR) for (uint32_t i = 0; i < count; i++, d += pitch) {
                    uint32_t v;
                    memcpy(&v, d, 4); v = sands_vl_color(v); memcpy(d, &v, 4);
                }
            } else if (p->kind == FETCH_VALUE) sands_vl_fill(d, pitch, count, p->value, kind);
            else if (!(partial & 1u << a)) sands_vl_run(d, pitch, uniq, first, count, p, kind);
            else for (uint32_t i = 0; i < count; i++, d += pitch) {
                if (sands_vfetch_fits(p, uniq ? uniq[first + i] : first + i)) sands_vl_run(d, pitch, uniq, first + i, 1, p, kind);
                else sands_vl_fill(d, pitch, 1, sands_vfetch_default, kind);
            }
        }
    }
}
#endif /* SANDS_COMPACT_H */
