#ifndef SANDS_TEXTURE16_H
#define SANDS_TEXTURE16_H

#include <stdint.h>
#include <stddef.h>
#include <string.h>

enum { SANDS_BGRA8, SANDS_565, SANDS_1555, SANDS_4444, SANDS_FORMAT_COUNT };

/* Work on decoded pixels, after UI recognition and cropping edge blocks.
 * DXT1 mode alone doesn't imply transparency. Only selector 3 in a
 * three-colour block produces a decoded alpha of zero. */
static inline unsigned sands_texture_kind(uint32_t color, const uint32_t *pixels,
                                          size_t n, unsigned supported)
{
    unsigned kind;
    switch (color) {
    case 0x05: case 0x11: kind = SANDS_565; break;
    case 0x02: case 0x10: kind = SANDS_1555; break;
    case 0x04: case 0x1d: kind = SANDS_4444; break;
    case 0x0c: {
        uint32_t opaque = ~0u;
        for (size_t i = 0; i < n; ++i) opaque &= pixels[i];
        kind = (opaque >> 24) == 255 ? SANDS_565 : SANDS_1555;
        break;
    }
    default: return SANDS_BGRA8;
    }
    return supported & (1u << kind) ? kind : SANDS_BGRA8;
}

/* SDL Vulkan uses R5G6B5 and A1R5G5B5 PACK16. Its B4G4R4A4 view
 * swizzles G,R,A,B, so the upload word is A4R4G4B4. Round the DXT
 * interpolants to nearest UNORM. Every native endpoint round-trips. */
static inline unsigned sands_unorm(unsigned x, unsigned peak)
{
    return ((x & 255) * peak + 127) / 255;
}

static inline uint16_t sands_pack_texel(uint32_t p, unsigned kind)
{
    if (kind == SANDS_4444)
        return ((p >> 16) & 0xf000) | ((p >> 12) & 0xf00) | ((p >> 8) & 0xf0) | ((p >> 4) & 15);
    unsigned r = sands_unorm(p >> 16, 31), b = sands_unorm(p, 31);
    if (kind == SANDS_565)
        return (r << 11) | (sands_unorm(p >> 8, 63) << 5) | b;
    return ((p >> 16) & 0x8000) | (r << 10) | (sands_unorm(p >> 8, 31) << 5) | b;
}

/* Compact forwards. Byte stores via memcpy can alias the input safely. */
static inline void sands_pack_texture(uint32_t *px, size_t n, unsigned kind)
{
    if (kind == SANDS_BGRA8) return;
    for (size_t i = 0; i < n; ++i) {
        uint16_t v = sands_pack_texel(px[i], kind);
        memcpy((uint8_t *)px + i * 2, &v, 2);
    }
}
#endif
