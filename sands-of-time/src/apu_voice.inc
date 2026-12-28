/* Only use translations the bus cache has proved stable, and never hold
 * a revocable DMA mapping. The MMIO lock keeps VPVADDR fixed throughout
 * voice_process (the wait that can release it is outside this scope).
 * Read/write the original words, including when notifiers alias them. */
#include "kernel/xbox_apu_dma.h"

static inline uint8_t *sands_stable(uint32_t a, unsigned size, bool fill)
{
    a &= 0x0fffffffu;
    if ((a & 4095) + size > 4096 ||
        (a >= XBOX_APU_DMA_BASE && a < XBOX_APU_DMA_END)) return NULL;
    const SandsApuPage *e = &s_sands_apu_page[(a >> 12) & 255];
    if (e->page != a >> 12 ||
        e->gen != __atomic_load_n(&s_sands_apu_gen, __ATOMIC_RELAXED)) {
        if (!fill) return NULL;
        mcpx_apu_phys(a);  /* Only a whole, stable page will enter the cache. */
        if (e->page != a >> 12 ||
            e->gen != __atomic_load_n(&s_sands_apu_gen, __ATOMIC_RELAXED)) return NULL;
    }
    return e->host + (a & 4095);
}

static inline uint8_t *sands_descriptor(MCPXAPUState *d, uint16_t v)
{
    return sands_stable(d->regs[NV_PAPU_VPVADDR] + v * NV_PAVS_SIZE, NV_PAVS_SIZE, false);
}

static inline uint32_t sands_get(uint8_t *desc, MCPXAPUState *d, uint16_t v,
                                 hwaddr offset, uint32_t mask)
{
    if (__builtin_expect(!desc, 0)) return voice_get_mask(d, v, offset, mask);
    return (*(uint32_t *)(desc + offset) & mask) >> ctz32(mask);
}

static inline void sands_set(uint8_t *desc, MCPXAPUState *d, uint16_t v,
                             hwaddr offset, uint32_t mask, uint32_t value)
{
    if (__builtin_expect(!desc, 0)) {
        voice_set_mask(d, v, offset, mask, value);
        return;
    }
    uint32_t *p = (uint32_t *)(desc + offset);
    *p = (*p & ~mask) | ((value << ctz32(mask)) & mask);
}

/* Packed PCM on the already translated page. The caller limits the span
 * to this page, the inclusive EBO and the resampler's exact request. */
static inline void sands_pcm(float (*restrict dst)[2], const uint8_t *src,
                             unsigned n, bool stereo, bool wide)
{
    const int16_t *s = (const int16_t *)src;
    if (wide && stereo) {
        for (unsigned i = 0; i < n; ++i) {
            dst[i][0] = int16_to_float(s[2*i]);
            dst[i][1] = int16_to_float(s[2*i+1]);
        }
    } else if (wide) {
        for (unsigned i = 0; i < n; ++i)
            dst[i][0] = dst[i][1] = int16_to_float(s[i]);
    } else if (stereo) {
        for (unsigned i = 0; i < n; ++i) {
            dst[i][0] = uint8_to_float(src[2*i]);
            dst[i][1] = uint8_to_float(src[2*i+1]);
        }
    } else {
        for (unsigned i = 0; i < n; ++i)
            dst[i][0] = dst[i][1] = uint8_to_float(src[i]);
    }
}

/* Per-voice last decoded ADPCM block. Compare every source byte, never
 * addresses or cursors: a looping or streaming buffer may be rewritten.
 * The decoder has no history outside the block. */
static const int16_t *sands_decode(unsigned v, const uint8_t *src, size_t size,
                                   unsigned channels, int16_t *fallback)
{
    static struct {
        unsigned channels;
        uint8_t data[72];
        int16_t pcm[130];
    } cache[MCPX_HW_MAX_VOICES];
    if (size != 36 * channels) {
        adpcm_decode_block(fallback, src, size, channels);
        return fallback;
    }
    if (cache[v].channels != channels || memcmp(cache[v].data, src, size)) {
        cache[v].channels = channels;
        memcpy(cache[v].data, src, size);
        /* Decode the saved bytes even if the guest starts another refill. */
        adpcm_decode_block(cache[v].pcm, cache[v].data, size, channels);
    }
    return cache[v].pcm;
}
