/* Standalone differential tests. Include the port's actual DXT, Morton
 * and downsampling references so a change there also exercises this path. */
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "d3d8_swizzle.h"
#include "gfx_settings.h"
#include "sands_tex_neon.h"

#define COUNT(a) (sizeof(a) / sizeof((a)[0]))
#define CHECK(expr) do { if (!(expr)) { \
    fprintf(stderr, "line %d failed: %s\n", __LINE__, #expr); \
    exit(EXIT_FAILURE); \
} } while (0)

static uint32_t seed = 0xf0280d15u;
static uint64_t textures, pixels, filters, filtered;

static uint32_t random_word(void)
{
    seed ^= seed << 13;
    seed ^= seed >> 17;
    seed ^= seed << 5;
    return seed;
}

static void *allocate(size_t bytes)
{
    void *p = malloc(bytes);
    CHECK(p);
    return p;
}

static void random_bytes(uint8_t *p, size_t n)
{
    for (size_t i = 0; i < n; ++i) p[i] = (uint8_t)random_word();
}

/* linear_twin() from nv2a_pb_exec.c, plus the storage size. A zero
 * texel size denotes a block format. */
typedef struct { uint32_t fmt, twin, bytes; } Format;
static const Format formats[] = {
    {0x0c,0x0c,0}, {0x0e,0x0e,0}, {0x0f,0x0f,0},
    {0x00,0x13,1}, {0x02,0x10,2}, {0x03,0x1c,2}, {0x04,0x1d,2},
    {0x05,0x11,2}, {0x06,0x12,4}, {0x07,0x1e,4}, {0x0b,0x0b,1}, {0x19,0x1f,1},
    {0x10,0x10,2}, {0x11,0x11,2}, {0x12,0x12,4}, {0x13,0x13,1},
    {0x1c,0x1c,2}, {0x1d,0x1d,2}, {0x1e,0x1e,4}, {0x1f,0x1f,1},
    {0x24,0x24,2}, {0x25,0x25,2}, {0x3f,0x3f,4}, {0x40,0x40,4}, {0x41,0x41,4}
};

static uint32_t clamp_byte(int v)
{
    return v < 0 ? 0u : v > 255 ? 255u : (uint32_t)v;
}

/* sample_tex() for an in-bounds (x,y) on a valid face. Its DXT cache
 * fills each entry by calling d3d8_dxt_decode_texel for all 16 positions. */
static uint32_t reference_pixel(Format f, const uint8_t *src, uint32_t w, uint32_t h,
                                uint32_t pitch, const uint32_t *palette, uint32_t x, uint32_t y)
{
    if (d3d8_format_dxt_block_bytes(f.fmt)) {
        uint32_t pixel;
        CHECK(d3d8_dxt_decode_texel(src, f.fmt, x, y, w, &pixel));
        return pixel;
    }
    if (d3d8_format_is_swizzled(f.fmt))
        x = swizzle_offset(x, y, w, h);
    else
        src += (size_t)y * pitch;

    if (f.fmt == 0x24 || f.fmt == 0x25) {
        const uint8_t *g = src + (size_t)(x & ~1u)*2;
        unsigned off = f.fmt == 0x24 ? 0 : 1;
        int c = g[2*(x&1) + off] - 16, u = g[1-off] - 128, v = g[3-off] - 128;
        uint32_t r = clamp_byte((298*c + 409*v + 128) >> 8);
        uint32_t green = clamp_byte((298*c - 100*u - 208*v + 128) >> 8);
        uint32_t b = clamp_byte((298*c + 516*u + 128) >> 8);
        return 0xff000000u | (r << 16) | (green << 8) | b;
    }

    const uint8_t *p = src + (size_t)x * f.bytes;
    uint32_t v = p[0];
    if (f.bytes >= 2) v |= (uint32_t)p[1] << 8;
    if (f.bytes == 4) v |= ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
    switch (f.twin) {
    case 0x0b: return palette[v];
    case 0x12: return v;
    case 0x1e: return v | 0xff000000u;
    case 0x13: return 0xff000000u | (v << 16) | (v << 8) | v;
    case 0x1f: return (v << 24) | 0x00ffffffu;
    case 0x10: case 0x1c:
        return ((f.twin == 0x1c || (v & 0x8000)) ? 0xff000000u : 0u)
             | (d3d8_expand_channel((v >> 10) & 31, 5) << 16)
             | (d3d8_expand_channel((v >> 5) & 31, 5) << 8)
             | d3d8_expand_channel(v & 31, 5);
    case 0x11:
        return 0xff000000u | (d3d8_expand_channel((v >> 11) & 31, 5) << 16)
             | (d3d8_expand_channel((v >> 5) & 63, 6) << 8)
             | d3d8_expand_channel(v & 31, 5);
    case 0x1d:
        return (d3d8_expand_channel((v >> 12) & 15, 4) << 24)
             | (d3d8_expand_channel((v >> 8) & 15, 4) << 16)
             | (d3d8_expand_channel((v >> 4) & 15, 4) << 8)
             | d3d8_expand_channel(v & 15, 4);
    case 0x3f: return (v & 0xff00ff00u) | ((v & 255) << 16) | ((v >> 16) & 255);
    case 0x40: return (p[0] * 0x1000000u) | (p[1] << 16) | (p[2] << 8) | p[3];
    case 0x41: return ((v & 255) << 24) | (v >> 8);
    default: abort();
    }
}

/* One block for each 16-bit endpoint and each DXT5 alpha pair. Exercise
 * all selector codes in every block, with both orders of the endpoints. */
static void endpoint_blocks(uint8_t *src, uint32_t fmt)
{
    for (unsigned i = 0; i < 65536; ++i) {
        uint8_t *b = src + i*d3d8_format_dxt_block_bytes(fmt);
        if (fmt == 0x0e) {
            for (unsigned j = 0; j < 8; ++j) b[j] = (uint8_t)(0x10 + 0x22*j);
            b += 8;
        } else if (fmt == 0x0f) {
            b[0] = (uint8_t)i;
            b[1] = (uint8_t)(i >> 8);
            /* 0,1,...,7 twice in little-endian 3-bit fields. */
            b[2] = b[5] = 0x88;
            b[3] = b[6] = 0xc6;
            b[4] = b[7] = 0xfa;
            b += 8;
        }
        b[0] = (uint8_t)i;
        b[1] = (uint8_t)(i >> 8);
        b[2] = (uint8_t)~b[0];
        b[3] = (uint8_t)~b[1];
        memset(b+4, 0xe4, 4);
    }
}

enum Pattern { RANDOM, ZERO, ONES, EQUAL_ENDPOINTS, EXHAUSTIVE };

static void test_texture(Format f, uint32_t w, uint32_t h, enum Pattern pattern)
{
    uint32_t palette[256];
    const uint32_t *pal = NULL;
    if (f.fmt == 0x0b) {
        for (size_t i = 0; i < COUNT(palette); ++i) palette[i] = random_word();
        pal = palette;
    }
    uint32_t block = d3d8_format_dxt_block_bytes(f.fmt);
    uint32_t pitch = random_word() & 31; /* must be ignored for DXT and Morton */
    size_t size;
    if (block) {
        size = ((w+3)/4) * ((h+3)/4) * block;
    } else if (d3d8_format_is_swizzled(f.fmt)) {
        size = (size_t)w*h*f.bytes;
    } else {
        uint32_t row = (f.fmt == 0x24 || f.fmt == 0x25) ? ((w+1)/2)*4 : w*f.bytes;
        pitch = row + (pattern == EXHAUSTIVE ? 0 : random_word() % 9);
        size = (size_t)(h-1)*pitch + row;
    }
    size_t offset = random_word() & 7;
    uint8_t *mem = allocate(size + offset), *src = mem + offset;
    if (pattern == EXHAUSTIVE) {
        if (block) {
            CHECK(size == 65536u*block);
            endpoint_blocks(src, f.fmt);
        } else {
            CHECK(size == 65536u*2);
            for (unsigned i = 0; i < 65536; ++i) {
                src[2*i] = (uint8_t)i;
                src[2*i+1] = (uint8_t)(i >> 8);
            }
        }
    } else if (pattern == ZERO || pattern == ONES) {
        memset(src, pattern == ZERO ? 0 : 255, size);
    } else {
        random_bytes(src, size);
        if (pattern == EQUAL_ENDPOINTS) {
            CHECK(block);
            for (size_t i = 0; i < size; i += block) {
                uint8_t *p = src + i + block - 8;
                p[2] = p[0];
                p[3] = p[1];
                memset(p+4, 0xe4, 4);
                if (f.fmt == 0x0f) src[i+1] = src[i];
            }
        }
    }

    size_t n = (size_t)w*h;
    uint32_t *buf = allocate((n+2)*sizeof *buf), *dst = buf+1;
    uint32_t *ref = allocate(n*sizeof *ref);
    buf[0] = buf[n+1] = 0xdeadbeefu;
    for (uint32_t y = 0; y < h; ++y) {
        for (uint32_t x = 0; x < w; ++x) {
            size_t i = (size_t)y*w+x;
            ref[i] = reference_pixel(f, src, w, h, pitch, pal, x, y);
            dst[i] = ~ref[i]; /* detect skipped writes even for transparent black */
        }
    }
    CHECK(sands_decode_texture_fast(dst, src, w, h, pitch, f.fmt, pal) == 1);
    CHECK(buf[0] == 0xdeadbeefu && buf[n+1] == 0xdeadbeefu);
    for (size_t i = 0; i < n; ++i) {
        if (dst[i] != ref[i]) {
            fprintf(stderr, "fmt 0x%02x %ux%u pitch %u pattern %d at (%zu,%zu): "
                    "%08x expected %08x\n", f.fmt, w, h, pitch, pattern, i%w, i/w, dst[i], ref[i]);
            exit(EXIT_FAILURE);
        }
    }
    ++textures;
    pixels += n;
    free(ref);
    free(buf);
    free(mem);
}

static void test_formats(void)
{
    static const uint32_t dims[][2] = {
        {1,1}, {2,2}, {4,4}, {8,8}, {16,32}, {128,64}, {256,256},
        {1,256}, {256,1}, {2,128}, {64,2}, {32,16}, {64,128}, {128,128}
    };
    for (size_t j = 0; j < COUNT(formats); ++j) {
        Format f = formats[j];
        for (size_t i = 0; i < COUNT(dims); ++i)
            test_texture(f, dims[i][0], dims[i][1], RANDOM);
        test_texture(f, 8, 8, ZERO);
        test_texture(f, 8, 8, ONES);
        if (!f.bytes) {
            test_texture(f, 7, 9, EQUAL_ENDPOINTS);
            test_texture(f, 1024, 1024, EXHAUSTIVE);
        } else if (f.bytes == 2 && f.fmt != 0x24 && f.fmt != 0x25) {
            test_texture(f, 256, 256, EXHAUSTIVE);
        }
        for (unsigned i = 0; i < 2048; ++i) {
            int pot = d3d8_format_is_swizzled(f.fmt);
            uint32_t w = pot ? 1u << (random_word()%6) : 1 + random_word()%32;
            uint32_t h = pot ? 1u << (random_word()%6) : 1 + random_word()%32;
            test_texture(f, w, h, RANDOM);
        }
    }
    uint32_t dst[16] = {0}, palette[256] = {0};
    uint8_t src[64] = {0};
    CHECK(!sands_decode_texture_fast(dst, src, 4, 4, 0, 0x0b, NULL));
    CHECK(!sands_decode_texture_fast(dst, src, 4, 4, 8, 0x57, NULL));
    CHECK(!sands_decode_texture_fast(dst, src, 4, 4, 16, 0x14, NULL));
    CHECK(!sands_decode_texture_fast(NULL, src, 4, 4, 0, 0x0c, NULL));
    CHECK(!sands_decode_texture_fast(dst, NULL, 4, 4, 0, 0x0c, NULL));
    CHECK(!sands_decode_texture_fast(dst, src, 0, 4, 0, 0x0c, NULL));
    CHECK(!sands_decode_texture_fast(dst, src, 4, 0, 0, 0x06, NULL));
    for (size_t j = 0; j < COUNT(formats); ++j) {
        uint32_t f = formats[j].fmt;
        if (d3d8_format_is_swizzled(f)) {
            CHECK(!sands_decode_texture_fast(dst, src, 3, 4, 0, f, palette));
            CHECK(!sands_decode_texture_fast(dst, src, 4, 3, 0, f, palette));
        } else if (formats[j].bytes) {
            uint32_t short_pitch = 4*formats[j].bytes - 1;
            CHECK(!sands_decode_texture_fast(dst, src, 4, 4, short_pitch, f, NULL));
            if (f == 0x24 || f == 0x25)
                CHECK(!sands_decode_texture_fast(dst, src, 3, 4, 6, f, NULL));
        }
    }
    for (size_t i = 0; i < COUNT(dst); ++i) CHECK(dst[i] == 0);
    printf("%zu formats, %" PRIu64 " textures, %" PRIu64 " decoded pixels: 0 mismatches\n",
           COUNT(formats), textures, pixels);
}

static void test_filter(uint32_t w, uint32_t h, uint32_t limit, int ramp)
{
    size_t n = (size_t)w*h;
    uint32_t *ref = allocate(n*sizeof *ref), *out = allocate(n*sizeof *out);
    for (size_t i = 0; i < n; ++i) {
        /* In the ramp, every box has one varying pixel and three zeroes.
         * Exercise all four remainders, especially sums of 1 and 2. */
        uint32_t v = (uint32_t)((i/w/2)*(w/2) + (i%w)/2);
        ref[i] = ramp ? (((i/w | i%w) & 1) ? 0u : (v & 255)*0x01010101u) : random_word();
    }
    memcpy(out, ref, n*sizeof *ref);
    uint32_t rw = w, rh = h, ow = w, oh = h;
    ref = sands_gfx_downsample(ref, &rw, &rh, (int)limit);
    CHECK(out == sands_downsample_fast(out, &ow, &oh, limit));
    CHECK(out && ref && rw == ow && rh == oh);
    for (size_t i = 0; i < (size_t)rw*rh; ++i) {
        if (ref[i] != out[i]) {
            fprintf(stderr, "filter %ux%u limit %u at (%zu,%zu): %08x expected %08x\n",
                    w, h, limit, i%rw, i/rw, out[i], ref[i]);
            exit(EXIT_FAILURE);
        }
    }
    ++filters;
    filtered += (size_t)rw*rh;
    free(ref);
    free(out);
}

static void test_downsampling(void)
{
    static const uint32_t dims[][2] = {
        {1,1}, {2,2}, {4,4}, {8,8}, {15,64}, {16,16}, {16,32}, {17,19},
        {23,35}, {128,64}, {256,256}, {512,512}, {512,128}, {257,511}
    };
    static const uint32_t limits[] = {0, 1, 15, 64, 128, 256, 512};
    for (size_t i = 0; i < COUNT(dims); ++i)
        for (size_t j = 0; j < COUNT(limits); ++j)
            test_filter(dims[i][0], dims[i][1], limits[j], 0);
    test_filter(32, 32, 16, 1);
    for (unsigned i = 0; i < 2048; ++i) {
        uint32_t w = 16 + random_word()%80;
        uint32_t h = 16 + random_word()%80;
        test_filter(w, h, 1 + random_word()%64, 0);
    }
    uint32_t w = 512, h = 512;
    CHECK(!sands_downsample_fast(NULL, &w, &h, 64) && w == 512 && h == 512);
    printf("%" PRIu64 " filter cases, %" PRIu64 " output pixels: 0 mismatches\n",
           filters, filtered);
}

/* Time only decoding distinct inputs into distinct outputs. Consume the
 * entire result outside the timed section and exclude the warm-up batch. */
static void benchmark(const char *name, uint32_t fmt)
{
    enum { W = 128, H = 128, BATCH = 87, REPS = 12 };
    size_t bytes = W/4 * (H/4) * d3d8_format_dxt_block_bytes(fmt);
    size_t n = BATCH*W*H;
    uint8_t *src = allocate(BATCH*bytes);
    uint32_t *dst = allocate(n*sizeof *dst);
    random_bytes(src, BATCH*bytes);
    uint32_t checksum = 0;
    double seconds = 0;
    for (unsigned rep = 0; rep <= REPS; ++rep) {
        clock_t start = clock();
        for (size_t i = 0; i < BATCH; ++i)
            CHECK(sands_decode_texture_fast(dst + i*W*H, src + i*bytes, W, H, 0, fmt, NULL));
        clock_t end = clock();
        CHECK(start != (clock_t)-1 && end != (clock_t)-1);
        if (rep) seconds += (double)(end - start) / CLOCKS_PER_SEC;
        for (size_t i = 0; i < n; ++i) checksum += dst[i];
    }
    CHECK(seconds > 0);
    seconds /= REPS;
    printf("%s %d x %dx%d: %.3f ms/batch, %.1f MB/s decoded, checksum %08x\n",
           name, BATCH, W, H, seconds*1000, n*sizeof *dst / (1e6*seconds), checksum);
    free(dst);
    free(src);
}

int main(void)
{
#if defined(__aarch64__)
    puts("AArch64 NEON");
#else
    puts("Portable C");
#endif
    test_formats();
    test_downsampling();
    benchmark("DXT1", 0x0c);
    benchmark("DXT3", 0x0e);
    benchmark("DXT5", 0x0f);
    return 0;
}
