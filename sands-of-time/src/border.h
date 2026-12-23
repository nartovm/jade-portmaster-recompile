/* Texture borders by the sampler instead of the fragment program.
 *
 * Light maps ask for CLAMP_TO_BORDER in white. SDL's sampler has no border
 * mode, so ps_simple sampled clamp-to-edge and mixed the border in by hand for
 * every pixel, and no draw with a border could take a one-stage program
 * (fast_ps.h): a third of them on map 3101. Vulkan has the three border
 * colours the game uses, and mixes them with the same weights. */
#ifndef SANDS_BORDER_H
#define SANDS_BORDER_H
#include <stdint.h>

enum { SANDS_BORDER_KINDS = 4, SANDS_BORDER_U = 1, SANDS_BORDER_V = 2 };

/* 0 keeps the shader. Otherwise 1 + VkBorderColor / 2: transparent black,
 * opaque black, opaque white. alpha_is_one: the texture's format has no alpha,
 * and the program puts 1 there before it mixes the border in; after the
 * sampler that would cover the border's alpha too. */
static inline uint32_t sands_border_kind(uint32_t argb, int alpha_is_one)
{
    if (argb == 0xFFFFFFFFu) return 3;
    if (argb == 0xFF000000u) return 2;
    return argb == 0 && !alpha_is_one ? 1 : 0;
}

/* "RESOT.sampler.border" (sdl-border.patch): axes, then the VkBorderColor. */
static inline int64_t sands_border_property(uint32_t kind, int u, int v)
{
    return kind ? (int64_t)((u ? SANDS_BORDER_U : 0) | (v ? SANDS_BORDER_V : 0) | (kind - 1) * 2 << 2) : 0;
}
#endif
