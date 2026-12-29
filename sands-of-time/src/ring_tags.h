/* ng_texture probes sixteen images. Most have a different address, so keep
 * just that and the replacement age together. The tags live and reset with
 * the images in s_ng. */
#ifndef SANDS_RING_TAGS_H
#define SANDS_RING_TAGS_H
#include <stddef.h>
#include <stdint.h>

typedef struct { uint32_t address, used; } SandsTextureTag;

/* Zero means empty, even when the guest puts a texture at offset zero.
 * The full comparison below still checks every bit of the offset. */
static inline uint32_t sands_texture_address(const Texture *t) { return t->offset | 1u; }

static inline NgTexture *sands_tag_find(NgTexture *images, const SandsTextureTag *tags, uint32_t slot,
                                         const Texture *t, NgTexture **victim)
{
    const uint32_t address = sands_texture_address(t);
    uint32_t pick = slot, oldest = UINT32_MAX;
    for (uint32_t i = 0; i < 16; i++) {
        const uint32_t k = (slot + i) & (HW_MAX_TEXTURES - 1);
        const SandsTextureTag tag = tags[k];
        if (tag.address == address) {
            const Texture *g = &images[k].guest;
            if (g->offset == t->offset && g->color == t->color && g->width == t->width && g->height == t->height &&
                g->pitch == t->pitch && g->palette == t->palette && g->cube == t->cube && g->levels == t->levels)
                return &images[k];
        }
        /* Last empty place, or the first of the oldest images. */
        if (!tag.address) { pick = k; oldest = 0; }
        else if (tag.used < oldest) { pick = k; oldest = tag.used; }
    }
    *victim = &images[pick];
    return NULL;
}
#endif
