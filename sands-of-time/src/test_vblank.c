#include <assert.h>
#include <stdint.h>

static uint32_t crtc, pmc, memory;
static uint32_t *reg(uint32_t addr)
{
    switch (addr) {
    case 0xfd600100: return &crtc;
    case 0xfd000100: return &pmc;
    case 0x00600100: return &memory;
    default: assert(0); return 0;
    }
}
#define MEM32(addr) (*reg(addr))
#include "vblank.h"

int main(void)
{
    crtc = 3;
    pmc = 0x01000010;
    sands_crtc_ack(0xfd000000, 0);
    assert(crtc == 3 && pmc == 0x01000010);
    sands_crtc_ack(0xfd000000, 1);
    assert(crtc == 2 && pmc == 0x10);
    sands_crtc_ack(0, 0x17);
    assert(memory == 0x17 && pmc == 0x10 && crtc == 2);
}
