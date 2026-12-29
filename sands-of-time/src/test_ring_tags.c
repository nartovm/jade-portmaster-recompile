/* Compare the tagged probe with the original one, including which image
 * gives up its place. No renderer or GPU needed. */
#include <assert.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

enum { HW_MAX_TEXTURES = 1024 };
typedef struct { uint32_t offset, color, width, height, pitch, palette, cube, levels; } Texture;
typedef struct { int image; Texture guest; uint32_t used; } NgTexture;
#include "ring_tags.h"

static NgTexture images[HW_MAX_TEXTURES];
static SandsTextureTag tags[HW_MAX_TEXTURES];

static void put(uint32_t slot, Texture t, uint32_t used)
{
    images[slot] = (NgTexture){1, t, used};
    tags[slot] = (SandsTextureTag){sands_texture_address(&t), used};
}

static NgTexture *check(uint32_t slot, Texture t)
{
    NgTexture *victim = NULL, *expected = NULL;
    NgTexture *hit = sands_tag_find(images, tags, slot, &t, &victim);
    for (uint32_t i = 0; i < 16; i++) {
        NgTexture *e = &images[(slot + i) & (HW_MAX_TEXTURES - 1)];
        if (e->image && !memcmp(&e->guest, &t, sizeof t)) {
            assert(hit == e);
            return e;
        }
        if (!expected || !e->image || (expected->image && e->used < expected->used)) expected = e;
    }
    assert(!hit && victim == expected);
    return victim;
}

int main(void)
{
    const uint32_t slot = HW_MAX_TEXTURES - 5;
    Texture t = {0};
    assert(check(slot, t) == &images[10]);
    put(10, t, 0);
    put(slot, (Texture){.offset = 1}, 0);          /* same tag as zero */
    assert(check(slot, t) == &images[10]);
    for (uint32_t i = 0; i < 16; i++) put((slot + i) % HW_MAX_TEXTURES, (Texture){.width = i}, UINT32_MAX);
    t.width = 16;
    assert(check(slot, t) == &images[slot]);
    put(1, t, 0);
    put(2, t, 0);
    assert(check(slot, t) == &images[1]);          /* first of two matches */
    t.palette++;
    assert(check(slot, t) == &images[1]);
    put(1, images[1].guest, 1);
    assert(check(slot, t) == &images[2]);

    for (uint32_t i = 0; i < 100000; i++) {
        const uint32_t start = rand() % HW_MAX_TEXTURES;
        t = images[(start + rand() % 16) % HW_MAX_TEXTURES].guest;
        switch (rand() % 10) {
        case 0: t.offset ^= 1; break;
        case 1: t.color++; break;
        case 2: t.width++; break;
        case 3: t.height++; break;
        case 4: t.pitch++; break;
        case 5: t.palette++; break;
        case 6: t.cube ^= 1; break;
        case 7: t.levels++; break;
        case 8: t.offset = (uint32_t)rand(); break;
        }
        put((uint32_t)(check(start, t) - images), t, i / 32);
    }
    return 0;
}
