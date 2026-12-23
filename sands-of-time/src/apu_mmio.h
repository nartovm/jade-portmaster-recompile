/* DirectSound's accesses to APU registers at constant addresses call the APU
 * model directly (prepare.py rewrites them in the lifted DirectSound).
 *
 * Through guest memory each access is a fault: the page is inaccessible, the
 * kernel delivers SIGSEGV, the handler decodes the AArch64 instruction and
 * calls this same model, then returns through sigreturn. On the first street
 * that was ~105 accesses a frame, 3.2 ms in the handler alone (2026-12-16),
 * some of them a loop polling the free space of the command FIFO. Until the
 * model exists the access goes to guest memory as before, so it faults and
 * reports as before. */
#ifndef SANDS_APU_MMIO_H
#define SANDS_APU_MMIO_H
#include <stdint.h>

typedef struct MCPXAPUState MCPXAPUState;
extern MCPXAPUState *g_apu_state;
uint64_t mcpx_apu_mmio_read(MCPXAPUState *d, uint64_t addr, unsigned int size);
void mcpx_apu_mmio_write(MCPXAPUState *d, uint64_t addr, uint64_t val, unsigned int size);

#define SANDS_APU_BASE 0xFE800000u

static inline uint32_t sands_apu_r32(uint32_t addr)
{
    if (!g_apu_state) return MEM32(addr);
    return (uint32_t)mcpx_apu_mmio_read(g_apu_state, addr - SANDS_APU_BASE, 4);
}

static inline uint8_t sands_apu_r8(uint32_t addr)
{
    if (!g_apu_state) return MEM8(addr);
    return (uint8_t)mcpx_apu_mmio_read(g_apu_state, addr - SANDS_APU_BASE, 1);
}

static inline void sands_apu_w32(uint32_t addr, uint32_t value)
{
    if (!g_apu_state) { MEM32(addr) = value; return; }
    mcpx_apu_mmio_write(g_apu_state, addr - SANDS_APU_BASE, value, 4);
}

/* An address computed at run time. */
static inline void sands_apu_store32(uint32_t addr, uint32_t value)
{
    if (addr - SANDS_APU_BASE < 0x80000u) sands_apu_w32(addr, value);
    else MEM32(addr) = value;
}
#endif
