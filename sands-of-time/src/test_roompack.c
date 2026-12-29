#include <assert.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    void *image;
    uint32_t *pixels;
    uint32_t w, h, layers, bpp;
    int mips, cycle;
} SandsUpload;
#include "roompack.h"

static SandsPack pool = SANDS_PACK_INIT;
static uint8_t src[SANDS_PACK_BYTES];
static uint32_t palette[256], reference[512*512];
static unsigned seed = 7;

static uint32_t next_word(void)
{
    seed = seed * 1664525u + 1013904223u;
    return seed;
}

/* Compare with the actual decoder and the format decision on BGRA.
 * Change both guest ranges as soon as the producer returns. */
static void compare(unsigned color, unsigned w, unsigned h, unsigned supported)
{
    unsigned kind, n = w*h;
    unsigned bytes = color == 12 ? n/2 : color == 6 || color == 7 ? n*4 : n;
    assert(sands_pack_accept(w, h, color, 1));
    for (unsigned i = 0; i < bytes; i++) src[i] = next_word() >> 24;
    for (unsigned i = 0; i < 256; i++) palette[i] = next_word();
    if (color == 12 && (supported & 1))
        for (unsigned i = 0; i < bytes; i += 8) {
            src[i+1] = 255;
            src[i+3] = 0;
        }
    assert(sands_decode_texture_fast(reference, src, w, h, 0, color, palette));
    unsigned expected = sands_texture_kind(color, reference, n, supported);
    sands_pack_texture(reference, n, expected);
    uint32_t *px = sands_pack_post(&pool, src, bytes, palette, w, h, color, supported, &kind);
    memset(src, 0, bytes);
    memset(palette, 0, sizeof palette);
    assert(px && kind == expected);
    sands_pack_wait(&pool, px);
    assert(!memcmp(px, reference, n*(kind ? 2 : 4)));
    free(px);
}

static void burst(void)
{
    unsigned kind;
    uint32_t *out[SANDS_PACK_SLOTS];
    /* Queue before starting threads to make saturation deterministic. */
    for (unsigned i = 0; i < SANDS_PACK_SLOTS; i++) {
        memset(src, i, sizeof src);
        palette[i] = 17 + i;
        out[i] = sands_pack_post(&pool, src, sizeof src, palette, 512, 512, 11, 14, &kind);
        assert(out[i] && !kind);
        palette[i] = 0;
    }
    assert(!sands_pack_post(&pool, src, sizeof src, palette, 512, 512, 11, 14, &kind));
    assert(sands_pack_start(&pool));
    sands_pack_wait(&pool, out[2]);
    sands_pack_stop(&pool); /* unposted encoder batch at shutdown */
    for (unsigned i = 0; i < SANDS_PACK_SLOTS; i++) {
        for (unsigned j = 0; j < 512*512; j++) assert(out[i][j] == 17+i);
        free(out[i]);
    }
}

/* Completed slots go back to the executor before the encoder takes
 * the older uploads. Wait for those allocations in a different order. */
static void reuse(void)
{
    uint32_t *out[96];
    unsigned kind;
    for (unsigned i = 0; i < 96; i++) {
        memset(src, i, 4096);
        palette[i] = 1000+i;
        out[i] = sands_pack_post(&pool, src, 4096, palette, 64, 64, 11, 14, &kind);
        if (!out[i]) {
            assert(i >= SANDS_PACK_SLOTS);
            sands_pack_wait(&pool, out[i-1]);
            out[i] = sands_pack_post(&pool, src, 4096, palette, 64, 64, 11, 14, &kind);
        }
        assert(out[i]);
        palette[i] = 0;
    }
    for (unsigned i = 96; i-- > 0;) {
        sands_pack_wait(&pool, out[i]);
        for (unsigned j = 0; j < 4096; j++) assert(out[i][j] == 1000+i);
        free(out[i]);
    }
}

static void spans(void)
{
    SandsUpload u[8];
    uint32_t bytes, count;
    for (unsigned i = 0; i < 8; i++)
        u[i] = (SandsUpload){&u[i], reference, 3, 5, 1, 2, 1, 0};
    u[1].pixels = NULL; u[1].image = u[0].image; /* release after mip generation */
    u[5].image = u[3].image;
    assert(sands_pack_span(u, 8, &bytes, &count) == 5 && bytes == 128 && count == 4);
    u[5].image = &u[5];
    u[6].layers = 6;
    assert(sands_pack_span(u, 8, &bytes, &count) == 6 && bytes == 160);
    u[0].w = 512; u[0].h = 2048;
    assert(!sands_pack_span(u, 8, &bytes, &count));
    u[0].h--;
    assert(sands_pack_span(u, 8, &bytes, &count) == 6 && bytes <= SANDS_PACK_TRANSFER);
}

int main(void)
{
    assert(sizeof pool + SANDS_PACK_WORKERS*SANDS_PACK_STACK < (4u << 20));
    assert(!sands_pack_accept(256, 64, 12, 0));
    assert(!sands_pack_accept(63, 128, 12, 0));
    assert(!sands_pack_accept(512, 512, 11, 0));
    assert(!sands_pack_accept(128, 127, 6, 0));
    assert(!sands_pack_accept(1024, 1024, 15, 0));
    assert(!sands_pack_accept(128, 128, 1, 1));
    for (unsigned i = 0; i < 16; ++i) {
        uint32_t block[2] = {0, 3u << (2*i)};
        assert(sands_pack_dxt1_kind((uint8_t *)block, 8, 14) == SANDS_1555);
        block[0] = 1;
        assert(sands_pack_dxt1_kind((uint8_t *)block, 8, 14) == SANDS_565);
    }
    spans();
    burst();
    assert(sands_pack_start(&pool));
    reuse();
    for (unsigned mask = 0; mask < 16; mask++) compare(12, 128, 128, mask);
    compare(12, 4096, 64, 15);
    compare(11, 512, 512, 14);
    compare(14, 128, 256, 14);
    compare(15, 256, 128, 14);
    compare(6, 128, 64, 14);
    compare(7, 64, 128, 14);
    sands_pack_stop(&pool);
    return 0;
}
