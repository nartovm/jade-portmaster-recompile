#include <assert.h>
#include <stdio.h>
#include "texture16.h"
#include "sands_tex_neon.h"

static void check_dxt(const uint8_t *blocks, unsigned width, unsigned height, unsigned kind)
{
    uint32_t px[32];
    assert(sands_decode_texture_fast(px, blocks, width, height, 0, 0x0c, NULL));
    unsigned n = width * height;
    assert(sands_texture_kind(0x0c, px, n, 14) == kind);
    assert(sands_texture_kind(0x0c, px, n, 14 ^ (1u << kind)) == SANDS_BGRA8);
    sands_pack_texture(px, n, kind);
    if (kind == SANDS_1555) {
        assert(sands_tex_u16((uint8_t *)px) == 0x801f);
        assert(sands_tex_u16((uint8_t *)px + 2*(n-1)) == 0);
    }
}

int main(void)
{
    const unsigned formats[] = {0, 0x11, 0x10, 0x1d};
    const unsigned swizzled[] = {0, 5, 2, 4};
    static uint16_t src[65536];
    static uint32_t px[65536];
    for (unsigned i = 0; i < 65536; ++i) src[i] = i;
    for (unsigned k = 1; k < SANDS_FORMAT_COUNT; ++k) {
        assert(sands_decode_texture_fast(px, (uint8_t *)src, 256, 256, 512, formats[k], NULL));
        assert(sands_texture_kind(formats[k], px, 65536, 14) == k);
        assert(sands_texture_kind(swizzled[k], px, 65536, 14) == k);
        assert(!sands_texture_kind(formats[k], px, 65536, 0));
        sands_pack_texture(px, 65536, k);
        assert(!memcmp(px, src, sizeof src));
    }
    assert(sands_pack_texel(0xffff0000, SANDS_565) == 0xf800);
    assert(sands_pack_texel(0xff0000ff, SANDS_565) == 0x001f);
    assert(sands_pack_texel(0xff00ff00, SANDS_1555) == 0x83e0);
    assert(sands_pack_texel(0x00ff0000, SANDS_1555) == 0x7c00);
    assert(sands_pack_texel(0x11335577, SANDS_4444) == 0x1357);
    assert(!sands_texture_kind(0x0e, px, 1, 14) && !sands_texture_kind(0x0f, px, 1, 14));
    assert(!sands_texture_kind(6, px, 1, 14) && !sands_texture_kind(0x12, px, 1, 14));

    /* First block has three colours and no selector 3. Second block uses
     * selector 3 in four-colour mode, then punch-through at its last pixel. */
    uint8_t blocks[] = {31,0,0,248,0x24,0x24,0x24,0x24, 0,248,31,0,255,255,255,255};
    check_dxt(blocks, 8, 4, SANDS_565);
    memset(blocks+8, 0, 8);
    blocks[15] = 0xc0;
    check_dxt(blocks, 8, 4, SANDS_1555);
    check_dxt(blocks, 7, 4, SANDS_565); /* padding selector */
    check_dxt(blocks, 8, 3, SANDS_565);
    assert(sands_decode_texture_fast(px, blocks, 4, 4, 0, 0x0c, NULL));
    sands_pack_texture(px, 16, SANDS_565);
    assert(sands_tex_u16((uint8_t *)px) == 0x001f);
    assert(sands_tex_u16((uint8_t *)px + 2) == 0xf800);
    assert(sands_tex_u16((uint8_t *)px + 4) == 0x780f);
    puts("3 x 65536 packed texels, DXT1 opacity, endpoints, interpolation and cropped selectors OK");
}
