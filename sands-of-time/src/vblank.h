#ifndef SANDS_VBLANK_H
#define SANDS_VBLANK_H

#include <stdint.h>

// RE-SoT: the NV2A PCRTC write acknowledges vblank immediately. Preserve
// unrelated PMC interrupt sources and leave ordinary memory stores alone.
static inline void sands_crtc_ack(uint32_t base, uint32_t bits)
{
    if (base != 0xfd000000u) {
        MEM32(base + 0x600100u) = bits;
        return;
    }
    if (bits & 1u) {
        MEM32(base + 0x600100u) &= ~1u;
        MEM32(base + 0x100u) &= ~(1u << 24);
    }
}
#endif
