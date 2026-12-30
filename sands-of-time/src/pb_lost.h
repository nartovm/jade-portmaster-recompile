#ifndef SANDS_PB_LOST_H
#define SANDS_PB_LOST_H
#include <stdint.h>

/* D3D asks for its visibility pages below 16 MB. The host allocator has
 * 64 MB and ignores that ceiling. Masking e.g. 810F7160 to 24 bits
 * sends the GPU's four result words to 800F7160, inside the command ring.
 * The end of a test now passes the slot itself. Only a slot on one of
 * D3D's 64 report pages (0036AED0, 003714CF) is a write destination. */
static inline uint32_t sands_pb_report(uint32_t param, const uint32_t *pages)
{
    if (param & 15u) return 0;
    for (unsigned i = 0; i < 64; i++) {
        uint32_t page = pages[i];
        if (page && page == (param & ~4095u)) return param;
    }
    return 0;
}
#endif
