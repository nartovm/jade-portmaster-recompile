/* Bulk texture uploads for the Sands NV2A backend. Output is 0xAARRGGBB
 * (BGRA bytes on the little-endian hosts used by the port). */
#ifndef SANDS_TEX_NEON_H
#define SANDS_TEX_NEON_H

#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#ifndef D3D8_SWIZZLE_H
#include "d3d8_swizzle.h"
#endif
#if defined(__aarch64__)
#include <arm_neon.h>
#endif

/* Xbox texture bytes can start at any alignment. */
static inline uint16_t sands_tex_u16(const uint8_t *p)
{
    uint16_t v;
    memcpy(&v, p, sizeof v);
    return v;
}

static inline uint32_t sands_tex_u32(const uint8_t *p)
{
    uint32_t v;
    memcpy(&v, p, sizeof v);
    return v;
}

/* ceil(255 * 2048 / max). The error from rounding the multiplier up is
 * less than 31/2048 or 63/2048, respectively. The exact fractions are
 * spaced by 1/31 or 1/21, so truncation gives exactly v * 255 / max. */
enum { SANDS_TEX_SCALE5 = 16847, SANDS_TEX_SCALE6 = 8290 };

static inline uint32_t sands_tex_rgb565(uint32_t v)
{
    uint32_t r = ((v >> 11) * SANDS_TEX_SCALE5) >> 11;
    uint32_t g = (((v >> 5) & 63) * SANDS_TEX_SCALE6) >> 11;
    uint32_t b = ((v & 31) * SANDS_TEX_SCALE5) >> 11;
    return (r << 16) | (g << 8) | b;
}

static inline uint32_t sands_tex_argb1555(uint32_t v)
{
    uint32_t r = (((v >> 10) & 31) * SANDS_TEX_SCALE5) >> 11;
    uint32_t g = (((v >> 5) & 31) * SANDS_TEX_SCALE5) >> 11;
    uint32_t b = ((v & 31) * SANDS_TEX_SCALE5) >> 11;
    return (v & 0x8000 ? 0xff000000u : 0) | (r << 16) | (g << 8) | b;
}

static inline uint32_t sands_tex_argb4444(uint32_t v)
{
    uint32_t n = (v & 0x0f) | ((v & 0xf0) << 4)
               | ((v & 0xf00) << 8) | ((v & 0xf000) << 12);
    return n * 17u;
}

#if !defined(__aarch64__)
static inline void sands_tex_dxt_block(uint32_t *dst, size_t stride,
                                       const uint8_t *block, uint32_t fmt)
{
    const uint8_t *p = block + (fmt == 0x0c ? 0 : 8);
    uint32_t c0 = sands_tex_u16(p), c1 = sands_tex_u16(p + 2);
    uint32_t c[4] = {sands_tex_rgb565(c0), sands_tex_rgb565(c1), 0, 0};
    uint32_t a[8];
    uint64_t bits = 0;
    if (fmt == 0x0c && c0 <= c1) {
        /* Floor the channel means independently. Index 3 stays transparent. */
        c[2] = (c[0] & c[1]) + (((c[0] ^ c[1]) & 0xfefefeu) >> 1);
        c[0] |= 0xff000000u;
        c[1] |= 0xff000000u;
        c[2] |= 0xff000000u;
    } else {
        for (unsigned s = 0; s < 24; s += 8) {
            uint32_t x = (c[0] >> s) & 255, y = (c[1] >> s) & 255;
            c[2] |= ((2*x + y) / 3) << s;
            c[3] |= ((x + 2*y) / 3) << s;
        }
        if (fmt == 0x0c)
            for (unsigned i = 0; i < 4; ++i) c[i] |= 0xff000000u;
    }
    if (fmt == 0x0f) {
        a[0] = block[0];
        a[1] = block[1];
        unsigned d = a[0] > a[1] ? 7 : 5;
        a[6] = 0;
        a[7] = 255;
        for (unsigned i = 1; i < d; ++i)
            a[i+1] = ((d-i)*a[0] + i*a[1]) / d;
        memcpy(&bits, block, sizeof bits);
        bits >>= 16;
    }
    for (unsigned y = 0; y < 4; ++y) {
        uint32_t indices = p[4+y];
        uint32_t alpha = fmt == 0x0e ? sands_tex_u16(block + 2*y) : 0;
        for (unsigned x = 0; x < 4; ++x) {
            uint32_t pixel = c[(indices >> (2*x)) & 3];
            if (fmt == 0x0e)
                pixel |= (((alpha >> (4*x)) & 15) * 17u) << 24;
            if (fmt == 0x0f)
                pixel |= a[(bits >> (12*y + 3*x)) & 7] << 24;
            dst[y*stride + x] = pixel;
        }
    }
}

#else /* AArch64 NEON */
/* All operands are nonnegative. SQDMULH computes (x * k) >> 15 here.
 * With k = ceil(32768 / d), the error for 0 <= x <= 255*d is smaller
 * than 1/d for d in {3,5,7}, hence these are exact integer divisions. */
static inline uint16x8_t sands_tex_mul_q15(uint16x8_t x, int16x8_t k)
{
    return vreinterpretq_u16_s16(vqdmulhq_s16(vreinterpretq_s16_u16(x), k));
}

static inline uint8x16_t sands_tex_dxt5_alpha(const uint8_t *block)
{
    /* Each lane collects two consecutive 3-bit selectors. The very last
     * pair fits in byte 7, so no load extends past the eight alpha bytes. */
    const uint8x16_t offsets = {2,3, 2,3, 3,4, 4,5, 5,6, 5,6, 6,7, 7,255};
    const int16x8_t shifts = {0,-6,-4,-2, 0,-6,-4,-2};
    uint8x8_t raw = vld1_u8(block);
    uint8x16_t selectors = vqtbl1q_u8(vcombine_u8(raw, vdup_n_u8(0)), offsets);
    uint16x8_t pairs = vreinterpretq_u16_u8(selectors);
    pairs = vshlq_u16(pairs, shifts);
    uint8x16_t ids = vandq_u8(vreinterpretq_u8_u16(vsliq_n_u16(pairs, pairs, 5)),
                              vdupq_n_u8(7));

    uint8x8_t a = vdup_lane_u8(raw, 0), b = vdup_lane_u8(raw, 1);
    uint8x8_t mask = vcgt_u8(a, b);
    const uint8x8_t x7 = {7,0,6,5,4,3,2,1}, y7 = {0,7,1,2,3,4,5,6};
    const uint8x8_t x5 = {5,0,4,3,2,1,0,0}, y5 = {0,5,1,2,3,4,0,0};
    uint16x8_t sum = vmull_u8(a, vbsl_u8(mask, x7, x5));
    sum = vmlal_u8(sum, b, vbsl_u8(mask, y7, y5));
    int16x8_t k = vbslq_s16(vreinterpretq_u16_u8(vcombine_u8(mask, mask)),
                            vdupq_n_s16(4682), vdupq_n_s16(6554));
    uint8x8_t table = vmovn_u16(sands_tex_mul_q15(sum, k));
    const uint8x8_t last = {0,0,0,0,0,0,0,255};
    table = vorr_u8(table, vbic_u8(last, mask));
    return vqtbl1q_u8(vcombine_u8(table, vdup_n_u8(0)), ids);
}

static inline void sands_tex_dxt_block(uint32_t *dst, size_t stride,
                                       const uint8_t *block, uint32_t fmt)
{
    const uint8_t *p = block + (fmt == 0x0c ? 0 : 8);
    uint8x8_t bytes = vld1_u8(p);
    uint8x16_t raw = vcombine_u8(bytes, vdup_n_u8(0));
    /* Replicate each RGB565 endpoint into four lanes, then extract the
     * B,G,R fields shifted left four places for the Q15 multiply. */
    const uint8x16_t endpoints = {0,1,0,1,0,1,0,1, 2,3,2,3,2,3,2,3};
    const int16x8_t shift = {4,-1,-7,0, 4,-1,-7,0};
    const uint16x8_t mask = {496,1008,496,0, 496,1008,496,0};
    const int16x8_t scale = {SANDS_TEX_SCALE5,SANDS_TEX_SCALE6,SANDS_TEX_SCALE5,0,
                             SANDS_TEX_SCALE5,SANDS_TEX_SCALE6,SANDS_TEX_SCALE5,0};
    uint16x8_t ep = vreinterpretq_u16_u8(vqtbl1q_u8(raw, endpoints));
    ep = sands_tex_mul_q15(vandq_u16(vshlq_u16(ep, shift), mask), scale);
    if (fmt == 0x0c) {
        const uint16x8_t opaque = {0,0,0,255, 0,0,0,255};
        ep = vorrq_u16(ep, opaque);
    }
    uint16x8_t sum = vaddq_u16(vaddq_u16(ep, ep), vextq_u16(ep, ep, 4));
    uint16x8_t interp = sands_tex_mul_q15(sum, vdupq_n_s16(10923));
    if (fmt == 0x0c) {
        /* Select the DXT1 mode without branching on texture data. */
        uint16x4_t words = vreinterpret_u16_u8(bytes);
        uint16x8_t four = vcgtq_u16(vdupq_lane_u16(words, 0), vdupq_lane_u16(words, 1));
        uint16x4_t half = vhadd_u16(vget_low_u16(ep), vget_high_u16(ep));
        interp = vbslq_u16(four, interp, vcombine_u16(half, vdup_n_u16(0)));
    }
    uint8x16_t table = vmovn_high_u16(vmovn_u16(ep), interp);

    /* One lane per pixel. The two selector bits become a byte offset
     * into the four packed BGRA colours. */
    const uint8x16_t rows = {4,4,4,4, 5,5,5,5, 6,6,6,6, 7,7,7,7};
    const int8x16_t select = {2,0,-2,-4, 2,0,-2,-4, 2,0,-2,-4, 2,0,-2,-4};
    uint8x16_t ids = vandq_u8(vshlq_u8(vqtbl1q_u8(raw, rows), select), vdupq_n_u8(12));
    uint8x16_t b = vqtbl1q_u8(table, ids);
    uint8x16_t g = vqtbl1q_u8(table, vorrq_u8(ids, vdupq_n_u8(1)));
    uint8x16_t r = vqtbl1q_u8(table, vorrq_u8(ids, vdupq_n_u8(2)));
    uint8x16_t a;
    if (fmt == 0x0c) {
        a = vqtbl1q_u8(table, vorrq_u8(ids, vdupq_n_u8(3)));
    } else if (fmt == 0x0e) {
        uint8x8_t n = vld1_u8(block);
        uint8x8x2_t z = vzip_u8(vand_u8(n, vdup_n_u8(15)), vshr_n_u8(n, 4));
        a = vmulq_u8(vcombine_u8(z.val[0], z.val[1]), vdupq_n_u8(17));
    } else {
        a = sands_tex_dxt5_alpha(block);
    }
    uint8x16_t br0 = vzip1q_u8(b, r), br1 = vzip2q_u8(b, r);
    uint8x16_t ga0 = vzip1q_u8(g, a), ga1 = vzip2q_u8(g, a);
    vst1q_u32(dst,            vreinterpretq_u32_u8(vzip1q_u8(br0, ga0)));
    vst1q_u32(dst + stride,   vreinterpretq_u32_u8(vzip2q_u8(br0, ga0)));
    vst1q_u32(dst + 2*stride, vreinterpretq_u32_u8(vzip1q_u8(br1, ga1)));
    vst1q_u32(dst + 3*stride, vreinterpretq_u32_u8(vzip2q_u8(br1, ga1)));
}
#endif

/* Keep the format constant through the full-block loop. In particular
 * DXT1 needs neither the alpha tables nor the DXT5 selector unpacking. */
static inline void sands_tex_dxt_full(uint32_t *dst, const uint8_t *src,
                                      size_t w, size_t h, uint32_t fmt)
{
    size_t bytes = fmt == 0x0c ? 8 : 16;
    size_t block_pitch = ((w+3)/4)*bytes;
    for (size_t y = 0; y+4 <= h; y += 4) {
        const uint8_t *row = src + (y/4)*block_pitch;
#if defined(__clang__) && defined(__aarch64__)
#pragma clang loop unroll(disable)
#endif
        for (size_t x = 0; x+4 <= w; x += 4)
            sands_tex_dxt_block(dst + y*w + x, w, row + (x/4)*bytes, fmt);
    }
}

/* Even tiny mips store a full block. Decode the right and bottom edges
 * separately, copying just the visible rows and columns. */
static inline void sands_tex_dxt_edges(uint32_t *dst, const uint8_t *src,
                                       size_t w, size_t h, uint32_t fmt)
{
    size_t bytes = fmt == 0x0c ? 8 : 16;
    size_t block_pitch = ((w+3)/4)*bytes;
    for (size_t y = 0; y < h; y += 4) {
        const uint8_t *row = src + (y/4)*block_pitch;
        size_t first = y+4 <= h ? w - w%4 : 0;
        for (size_t x = first; x < w; x += 4) {
            uint32_t tile[16];
            size_t cols = w-x < 4 ? w-x : 4;
            sands_tex_dxt_block(tile, 4, row + (x/4)*bytes, fmt);
            for (size_t i = 0; i < 4 && y+i < h; ++i)
                memcpy(dst + (y+i)*w + x, tile + 4*i, cols * sizeof *dst);
        }
    }
}

static inline uint32_t sands_tex_yuv_channel(int v)
{
    return v < 0 ? 0u : v > 65535 ? 255u : (uint32_t)v >> 8;
}

static inline uint32_t sands_tex_yuv(uint8_t luma, int r, int g, int b)
{
    int y = 298 * ((int)luma - 16) + 128;
    return 0xff000000u | (sands_tex_yuv_channel(y + r) << 16)
                       | (sands_tex_yuv_channel(y + g) << 8)
                       |  sands_tex_yuv_channel(y + b);
}

/* Pitch is in bytes and applies only to linear formats. Caller supplies a
 * validated face, a separate w*h pixel buffer and, for P8, 256 colours.
 * A zero return leaves dst untouched for the sample_tex fallback. */
static inline int sands_decode_texture_fast(uint32_t *dst, const uint8_t *src,
    uint32_t w, uint32_t h, uint32_t pitch, uint32_t fmt, const uint32_t *palette)
{
    if (!dst || !src || !w || !h || (uint64_t)w*h > SIZE_MAX / sizeof *dst)
        return 0;
    if (d3d8_format_dxt_block_bytes(fmt)) {
        switch (fmt) {
        case 0x0c: sands_tex_dxt_full(dst, src, w, h, 0x0c); break;
        case 0x0e: sands_tex_dxt_full(dst, src, w, h, 0x0e); break;
        case 0x0f: sands_tex_dxt_full(dst, src, w, h, 0x0f); break;
        default: return 0;
        }
        if ((w | h) & 3) sands_tex_dxt_edges(dst, src, w, h, fmt);
        return 1;
    }

    uint32_t mx = 0, my = 0, sy = 0;
    int swizzled = d3d8_format_is_swizzled(fmt);
    if (swizzled) {
        if ((w & (w-1)) || (h & (h-1)) || (uint64_t)w*h > UINT32_MAX ||
            (fmt == 0x0b && !palette))
            return 0;
        xbox_swizzle_masks(w, h, &mx, &my);
        pitch = 0;
    } else {
        /* hw_tex_bytes bounds the guest face by pitch*h. Even a final
         * unpaired YUV pixel needs the chroma from the entire pair. */
        uint64_t row_bytes;
        switch (fmt) {
        case 0x13: case 0x1f: row_bytes = w; break;
        case 0x10: case 0x11: case 0x1c: case 0x1d: row_bytes = 2ull*w; break;
        case 0x24: case 0x25: row_bytes = 4ull*((w+1ull)/2); break;
        default: row_bytes = 4ull*w; break;
        }
        if (pitch < row_bytes || (uint64_t)pitch*h > SIZE_MAX) return 0;
    }

    /* Dispatch once per row. Masked increments walk just the X and Y
     * bits allocated to each coordinate, even when w and h differ. */
    for (uint32_t y = 0; y < h; ++y) {
        const uint8_t *row = src + (size_t)y*pitch;
#define SANDS_TEX_ROW(bytes, value) do {                                    \
            if (swizzled) {                                                 \
                uint32_t sx = 0;                                            \
                for (uint32_t x = 0; x < w; ++x) {                         \
                    const uint8_t *p = row + (size_t)(sx | sy) * (bytes);   \
                    dst[x] = (value);                                       \
                    sx = (sx - mx) & mx;                                    \
                }                                                           \
            } else {                                                        \
                for (size_t x = 0; x < w; ++x) {                           \
                    const uint8_t *p = row + x * (bytes);                   \
                    dst[x] = (value);                                       \
                }                                                           \
            }                                                               \
        } while (0)
        switch (fmt) {
        case 0x00: case 0x13: SANDS_TEX_ROW(1, 0xff000000u | *p * 0x010101u); break;
        case 0x19: case 0x1f: SANDS_TEX_ROW(1, 0x00ffffffu | ((uint32_t)*p << 24)); break;
        case 0x02: case 0x10: SANDS_TEX_ROW(2, sands_tex_argb1555(sands_tex_u16(p))); break;
        case 0x03: case 0x1c: SANDS_TEX_ROW(2, sands_tex_argb1555(sands_tex_u16(p) | 0x8000u)); break;
        case 0x04: case 0x1d: SANDS_TEX_ROW(2, sands_tex_argb4444(sands_tex_u16(p))); break;
        case 0x05: case 0x11: SANDS_TEX_ROW(2, 0xff000000u | sands_tex_rgb565(sands_tex_u16(p))); break;
        case 0x06: SANDS_TEX_ROW(4, sands_tex_u32(p)); break;
        case 0x07: case 0x1e: SANDS_TEX_ROW(4, 0xff000000u | sands_tex_u32(p)); break;
        case 0x0b: SANDS_TEX_ROW(1, sands_tex_u32((const uint8_t *)palette + 4u * *p)); break;
        case 0x12: memcpy(dst, row, (size_t)w * sizeof *dst); break;
        case 0x3f: /* A8B8G8R8 */
            for (size_t x = 0; x < w; ++x) {
                uint32_t v = sands_tex_u32(row + 4*x);
                dst[x] = (v & 0xff00ff00u) | ((v & 255) << 16) | ((v >> 16) & 255);
            }
            break;
        case 0x40: /* B8G8R8A8 */
            for (size_t x = 0; x < w; ++x) {
                uint32_t v = sands_tex_u32(row + 4*x);
                dst[x] = (v << 24) | ((v & 0xff00) << 8) | ((v >> 8) & 0xff00) | (v >> 24);
            }
            break;
        case 0x41: /* R8G8B8A8 */
            for (size_t x = 0; x < w; ++x) {
                uint32_t v = sands_tex_u32(row + 4*x);
                dst[x] = (v << 24) | (v >> 8);
            }
            break;
        case 0x24: case 0x25: { /* YUY2 / UYVY, shared chroma per pair */
            unsigned l = fmt == 0x25;
            for (size_t x = 0; x < w; x += 2) {
                const uint8_t *p = row + 2*x;
                int u = (int)p[1-l] - 128, v = (int)p[3-l] - 128;
                int r = 409*v, g = -100*u - 208*v, b = 516*u;
                dst[x] = sands_tex_yuv(p[l], r, g, b);
                if (x+1 < w) dst[x+1] = sands_tex_yuv(p[2+l], r, g, b);
            }
            break;
        }
        default: return 0;
        }
#undef SANDS_TEX_ROW
        sy = (sy - my) & my;
        dst += w;
    }
    return 1;
}

/* Filter in place. Each output starts at y*nw+x <= 2*y*w+2*x,
 * and both rows of each scalar or vector box are loaded before the store.
 * The queue owns this allocation until it copies the final level. */
static inline uint32_t *sands_downsample_fast(uint32_t *px, uint32_t *pw,
                                              uint32_t *ph, uint32_t max_dim)
{
    if (!px || !pw || !ph || !max_dim) return px;
    uint32_t w = *pw, h = *ph;
    if ((uint64_t)w*h > SIZE_MAX / sizeof *px) return px;
    while ((w > max_dim || h > max_dim) && w >= 16 && h >= 16) {
        uint32_t nw = w >> 1, nh = h >> 1;
        for (size_t y = 0; y < nh; ++y) {
            const uint32_t *top = px + 2*y*w, *bot = top + w;
            uint32_t *out = px + y*nw;
            size_t x = 0;
#if defined(__aarch64__)
            /* Even/odd columns of four boxes. Widen before adding and
             * round just once: (a+b+c+d+2)>>2, including alpha. */
            for (; x+4 <= nw; x += 4) {
                uint32x4x2_t t = vld2q_u32(top + 2*x), b = vld2q_u32(bot + 2*x);
                uint8x16_t a0 = vreinterpretq_u8_u32(t.val[0]);
                uint8x16_t a1 = vreinterpretq_u8_u32(t.val[1]);
                uint8x16_t b0 = vreinterpretq_u8_u32(b.val[0]);
                uint8x16_t b1 = vreinterpretq_u8_u32(b.val[1]);
                uint16x8_t lo = vaddq_u16(vaddl_u8(vget_low_u8(a0), vget_low_u8(a1)),
                                         vaddl_u8(vget_low_u8(b0), vget_low_u8(b1)));
                uint16x8_t hi = vaddq_u16(vaddl_high_u8(a0, a1), vaddl_high_u8(b0, b1));
                uint8x16_t avg = vrshrn_high_n_u16(vrshrn_n_u16(lo, 2), hi, 2);
                vst1q_u32(out+x, vreinterpretq_u32_u8(avg));
            }
#endif
            for (; x < nw; ++x) {
                uint32_t a = top[2*x], b = top[2*x+1], c = bot[2*x], d = bot[2*x+1];
                const uint32_t m = 0x00ff00ffu;
                uint32_t rb = (a&m) + (b&m) + (c&m) + (d&m) + 0x00020002u;
                uint32_t ag = ((a>>8)&m) + ((b>>8)&m) + ((c>>8)&m) + ((d>>8)&m) + 0x00020002u;
                out[x] = ((rb >> 2) & m) | (((ag >> 2) & m) << 8);
            }
        }
        w = nw;
        h = nh;
    }
    *pw = w;
    *ph = h;
    return px;
}

#endif /* SANDS_TEX_NEON_H */
