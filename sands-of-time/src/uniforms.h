#ifndef SANDS_UNIFORMS_H
#define SANDS_UNIFORMS_H
#include <stddef.h>
#include <stdint.h>
#include <string.h>

/* The translator emits a, b and cc before the paired writes. Both mux 0
 * and mux 3 select c. Keep one vec4 even for a constant-free program so
 * SDL always has a binding. Invalid absolute indices alias c[0]. */
enum { SANDS_VS_FULL = 192 * 16 };
static inline uint32_t sands_vs_prefix(uint32_t bytes, const uint32_t w[4])
{
    if (w[0] & 0x2000000u) return SANDS_VS_FULL;
    unsigned ci = (w[1] >> 8) & 255;
    unsigned a = w[2] & 3, b = (w[2] >> 16) & 3, c = w[3] & 3;
    if (ci < 192 && (a == 0 || a == 3 || b == 0 || b == 3 || c == 0 || c == 3)) {
        uint32_t end = (ci + 1) * 16;
        if (end > bytes) return end;
    }
    return bytes;
}

/* Vulkan PSC has 16-byte vectors. Both simple entries read the whole
 * border_info[0], including .w. The three following stages are unused. */
enum { SANDS_PS_SIMPLE = 624, SANDS_PS_FULL = 672 };
static inline uint32_t sands_ps_bytes(uint32_t shader)
{
    return shader >= 5 ? SANDS_PS_SIMPLE : SANDS_PS_FULL;
}

static inline int sands_ps_changed(const void *prev, uint32_t pushed,
                                   const void *next, uint32_t bytes)
{
    return !prev || pushed < bytes || memcmp(prev, next, bytes);
}

/* Different programs can share one constant generation. A larger prefix
 * needs a fresh snapshot, even if the guest hasn't changed any constants. */
static inline int sands_need_snapshot(uint32_t count, uint32_t previous_gen,
                                      uint32_t gen, uint32_t saved, uint32_t bytes)
{
    return !count || gen != previous_gen || saved < bytes;
}
#endif
