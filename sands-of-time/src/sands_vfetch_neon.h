/* Bulk conversion of NV2A vertex program inputs. Define SANDS_VFETCH_HAS_PLAN
 * when including this after FetchPlan in nv2a_pb_exec.c. */
#ifndef SANDS_VFETCH_NEON_H
#define SANDS_VFETCH_NEON_H

#include <stddef.h>
#include <stdint.h>
#include <string.h>
#if defined(__aarch64__) && defined(__ARM_NEON)
#include <arm_neon.h>
#endif

#ifndef SANDS_VFETCH_HAS_PLAN
enum { FETCH_VALUE, FETCH_COLOR, FETCH_FLOAT, FETCH_UBYTE, FETCH_SHORTN, FETCH_SHORT, FETCH_PACKED };
typedef struct {
    const uint8_t *base;
    size_t offset, limit;
    uint32_t stride, kind, size;
    float value[4];
} FetchPlan;
#endif

/* INLINE_ARRAY fields are byte-packed, as are odd-stride vertex streams. */
static inline int16_t sands_vfetch_i16(const uint8_t *p)
{
    int16_t v;
    memcpy(&v, p, sizeof v);
    return v;
}

static const float sands_vfetch_default[4] = {0, 0, 0, 1};

static inline void sands_vfetch_float(uint8_t *d, const uint8_t *s, unsigned n)
{
    /* Copy the bits of even signalling NaNs without any FP operations. */
    memcpy(d, s, 4 * n);
    if (n < 4)
        memcpy(d + 4 * n, sands_vfetch_default + n, 4 * (4 - n));
}

static inline void sands_vfetch_color(uint8_t *d, const uint8_t *s, const float *unit)
{
    const float rgba[4] = {unit[s[2]], unit[s[1]], unit[s[0]], unit[s[3]]};
    memcpy(d, rgba, 16);
}

static inline void sands_vfetch_bytes(uint8_t *d, const uint8_t *s, const float *unit, unsigned n)
{
    const float v[4] = {
        unit[s[0]], n >= 2 ? unit[s[1]] : 0, n >= 3 ? unit[s[2]] : 0, n == 4 ? unit[s[3]] : 1
    };
    memcpy(d, v, 16);
}

static inline void sands_vfetch_shorts(uint8_t *d, const uint8_t *s, int normalized, unsigned n)
{
#if defined(__aarch64__) && defined(__ARM_NEON)
    int16x4_t h = vdup_n_s16(0);
    memcpy(&h, s, 2 * n);
    float32x4_t f = vcvtq_f32_s32(vmovl_s16(h));
    if (normalized)
        f = vdivq_f32(f, vdupq_n_f32(32767.0f));
    if (n < 4)
        f = vsetq_lane_f32(1.0f, f, 3);
    vst1q_u8(d, vreinterpretq_u8_f32(f));
#else
    int16_t h[4];
    float f[4] = {0, 0, 0, 1};
    memcpy(h, s, 2 * n);
    for (unsigned i = 0; i < n; ++i)
        f[i] = normalized ? (float)h[i] / 32767.0f : (float)h[i];
    memcpy(d, f, 16);
#endif
}

static inline void sands_vfetch_packed(uint8_t *d, const uint8_t *s)
{
    uint32_t v;
    memcpy(&v, s, 4);
    /* fetch_planned divides here. Multiplying by rounded reciprocals
     * instead changes the low bit for some signed 11:11:10 components. */
#if defined(__aarch64__) && defined(__ARM_NEON)
    /* Broadcast one word and sign-extend x, y and z in parallel. */
    const int32x4_t left = {21, 10, 0, 0}, right = {-21, -21, -22, 0};
    const float32x4_t divisor = {1023.0f, 1023.0f, 511.0f, 1.0f};
    uint32x4_t bits = vshlq_u32(vdupq_n_u32(v), left);
    int32x4_t xyz = vshlq_s32(vreinterpretq_s32_u32(bits), right);
    float32x4_t f = vcvtq_f32_s32(vsetq_lane_s32(1, xyz, 3));
    vst1q_u8(d, vreinterpretq_u8_f32(vdivq_f32(f, divisor)));
#else
    const float f[4] = {
        (float)((int32_t)(v << 21) >> 21) / 1023.0f,
        (float)((int32_t)(v << 10) >> 21) / 1023.0f,
        (float)((int32_t)v >> 22) / 511.0f, 1.0f
    };
    memcpy(d, f, 16);
#endif
}

/* Fill one column, including the all-zero columns after the last input.
 * Byte stores allow unaligned output as well as unaligned guest data. */
static inline void sands_vfetch_fill(uint8_t *restrict dst, size_t pitch, uint32_t count,
                                     const float value[4])
{
#if defined(__aarch64__) && defined(__ARM_NEON)
    uint8x16_t v = vreinterpretq_u8_f32(vld1q_f32(value));
    for (uint32_t i = 0; i < count; ++i)
        vst1q_u8(dst + i * pitch, v);
#else
    for (uint32_t i = 0; i < count; ++i)
        memcpy(dst + i * pitch, value, 16);
#endif
}

/* A nonempty run of in-bounds indices. Instantiate the two addressing
 * modes outside the loop, with literal component counts for each store.
 * Only advance s if there's another vertex, since the last attribute may
 * end exactly at the end of the allocation. */
static inline void sands_vfetch_run(uint8_t *restrict dst, size_t pitch, const uint16_t *uniq,
                                    uint32_t first, uint32_t end, const FetchPlan *p,
                                    const float *unit)
{
    const uint8_t *base = p->base + p->offset;
    const size_t stride = p->stride;
    const size_t count = end - first;
    dst += first * pitch;
    if (uniq)
        uniq += first;
    else
        base += first * stride;

    /* Avoid a separate unrolled loop and remainder for each of the 36
     * format/addressing combinations on Cortex-A35. */
#if defined(__clang__) && defined(__aarch64__)
#define SANDS_VFETCH_LOOP _Pragma("clang loop unroll(disable)")
#else
#define SANDS_VFETCH_LOOP
#endif
#define SANDS_VFETCH_EACH(store) do {                                      \
    if (uniq) {                                                            \
        SANDS_VFETCH_LOOP                                                  \
        for (size_t i = 0; i < count; ++i) {                               \
            const uint8_t *s = base + uniq[i] * stride;                    \
            uint8_t *d = dst + i * pitch;                                  \
            store;                                                         \
        }                                                                  \
    } else {                                                               \
        const uint8_t *s = base;                                           \
        SANDS_VFETCH_LOOP                                                  \
        for (size_t i = 0; ; s += stride) {                                \
            uint8_t *d = dst + i * pitch;                                  \
            store;                                                         \
            if (++i == count) break;                                       \
        }                                                                  \
    }                                                                      \
    return;                                                                \
} while (0)
#define SANDS_VFETCH_SIZED(fn, ...) do {                                   \
    switch (p->size) {                                                     \
    case 1: SANDS_VFETCH_EACH(fn(__VA_ARGS__, 1));                         \
    case 2: SANDS_VFETCH_EACH(fn(__VA_ARGS__, 2));                         \
    case 3: SANDS_VFETCH_EACH(fn(__VA_ARGS__, 3));                         \
    case 4: SANDS_VFETCH_EACH(fn(__VA_ARGS__, 4));                         \
    }                                                                      \
    return;                                                                \
} while (0)
    switch (p->kind) {
    case FETCH_FLOAT:  SANDS_VFETCH_SIZED(sands_vfetch_float, d, s);
    case FETCH_COLOR:  SANDS_VFETCH_EACH(sands_vfetch_color(d, s, unit));
    case FETCH_UBYTE:  SANDS_VFETCH_SIZED(sands_vfetch_bytes, d, s, unit);
    case FETCH_SHORTN: SANDS_VFETCH_SIZED(sands_vfetch_shorts, d, s, 1);
    case FETCH_SHORT:  SANDS_VFETCH_SIZED(sands_vfetch_shorts, d, s, 0);
    case FETCH_PACKED: SANDS_VFETCH_EACH(sands_vfetch_packed(d, s));
    }
#undef SANDS_VFETCH_SIZED
#undef SANDS_VFETCH_EACH
#undef SANDS_VFETCH_LOOP
}

/* NV097_SET_VERTEX_DATA_ARRAY_FORMAT uses different units by type.
 * INLINE_ARRAY aligns each field to a DWORD after computing its byte size. */
static inline unsigned sands_attr_bytes(unsigned type, unsigned n)
{
    switch (type) {
    case 0: case 6: return 4;       /* color, packed 11:11:10 */
    case 1: case 5: return 2 * n;   /* normalized and plain signed shorts */
    case 4: return n;
    default: return 4 * n;
    }
}

static inline int sands_vfetch_fits(const FetchPlan *p, uint32_t ix)
{
    size_t bytes;
    switch (p->kind) {
    case FETCH_FLOAT: bytes = 4 * p->size; break;
    case FETCH_SHORT: case FETCH_SHORTN: bytes = 2 * p->size; break;
    case FETCH_UBYTE: bytes = p->size; break;
    default: bytes = 4; break;
    }
    return p->limit >= bytes && p->offset <= p->limit - bytes &&
           (uint64_t)ix * p->stride <= p->limit - bytes - p->offset;
}

/* Only an attribute with a short payload needs per-index checks. Do not
 * form pointers for rejected indices or use p->value for missing data. */
static inline void sands_vfetch_partial(uint8_t *dst, size_t pitch, const uint16_t *uniq,
                                        uint32_t first, uint32_t end, const FetchPlan *p,
                                        const float *unit)
{
    while (first < end) {
        uint32_t start = first;
        while (first < end && sands_vfetch_fits(p, uniq ? uniq[first] : first))
            ++first;
        if (start < first)
            sands_vfetch_run(dst, pitch, uniq, start, first, p, unit);
        if (first < end) {
            memcpy(dst + first * pitch, sands_vfetch_default, 16);
            ++first;
        }
    }
}

/* ng_draw_program_batch supplies 0 <= ninputs <= slots <= 8, valid plans
 * from fetch_plan, and a separate output buffer of nv * slots * 16 bytes.
 * A NULL index list means sequential vertices. */
static inline void sands_vfetch_bulk(uint8_t *restrict vout, const uint16_t *uniq,
                                     uint32_t nv, uint32_t max_ix, uint32_t slots,
                                     uint32_t ninputs, const FetchPlan *plan, const float *unit)
{
    if (!nv) return;
    const size_t pitch = (size_t)slots * 16;
    const uint32_t tile = slots <= 4 ? 64 : 32;
    uint32_t partial = 0;
    for (uint32_t a = 0; a < ninputs; ++a) {
        const FetchPlan *p = plan + a;
        /* fetch_plan leaves the source fields uninitialized for constants. */
        if (p->kind != FETCH_VALUE && p->limit && !sands_vfetch_fits(p, max_ix))
            partial |= 1u << a;
    }

    /* Revisit at most 4 KiB of output across all columns of a tile. */
    for (uint32_t first = 0; first < nv; ) {
        uint32_t count = nv - first < tile ? nv - first : tile;
        uint32_t end = first + count;
        uint8_t *row = vout + first * pitch;
        for (uint32_t a = 0; a < ninputs; ++a) {
            const FetchPlan *p = plan + a;
            if (p->kind == FETCH_VALUE)
                sands_vfetch_fill(row + 16 * a, pitch, count, p->value);
            else if (partial & (1u << a))
                sands_vfetch_partial(vout + 16 * a, pitch, uniq, first, end, p, unit);
            else
                sands_vfetch_run(vout + 16 * a, pitch, uniq, first, end, p, unit);
        }
        /* Five and six inputs round up to eight slots. Group their
         * trailing stores in one pass with fixed-size, inlined clears. */
        uint8_t *tail = row + 16 * ninputs;
        if (slots - ninputs == 3) {
            for (uint32_t i = 0; i < count; ++i)
                memset(tail + i * pitch, 0, 48);
        } else if (slots - ninputs == 2) {
            for (uint32_t i = 0; i < count; ++i)
                memset(tail + i * pitch, 0, 32);
        } else {
            static const float zero[4] = {0};
            for (uint32_t a = ninputs; a < slots; ++a)
                sands_vfetch_fill(row + 16 * a, pitch, count, zero);
        }
        first = end;
    }
}

static inline void sands_vfetch_inline_bulk(uint8_t *vout, uint32_t nv, uint32_t slots,
                                            uint32_t ninputs, const FetchPlan *plan,
                                            const float *u8_unit)
{
    sands_vfetch_bulk(vout, NULL, nv, nv ? nv - 1 : 0, slots, ninputs, plan, u8_unit);
}

/* uniq contains the guest indices in remap order, each <= max_ix. */
static inline void sands_vfetch_indexed_bulk(uint8_t *vout, const uint16_t *uniq, uint32_t nv,
                                             uint32_t max_ix, uint32_t slots, uint32_t ninputs,
                                             const FetchPlan *plan, const float *u8_unit)
{
    sands_vfetch_bulk(vout, uniq, nv, max_ix, slots, ninputs, plan, u8_unit);
}

#endif /* SANDS_VFETCH_NEON_H */
