// Included into rePOP's apu_core.c after the original translation, renamed
// sands_apu_phys_slow. The bus accessors in apu_shim.h look a page up here
// inline (sands_apu_ptr) and call mcpx_apu_phys only on a miss: the voice
// processor translates about a million addresses a second. A page is kept
// only when it translates as one block and is not the low-RAM fallback:
// contiguous memory only grows, so a page below it stays where it is,
// while a fallback page could later become contiguous. DMA tokens change
// with the table, which bumps the generation and empties every thread's
// cache. A reader racing a table change sees the old page, as it would
// have resolved it a moment earlier.
uint32_t s_sands_apu_gen = 1;
__thread SandsApuPage s_sands_apu_page[256];

static void sands_apu_pages_changed(void)
{
    __atomic_add_fetch(&s_sands_apu_gen, 1, __ATOMIC_RELEASE);
}

static int sands_apu_fallback(uint32_t a)
{
#if RESOT_RUNTIME_RETAIL
    if (a >= XBOX_APU_DMA_BASE && a < XBOX_APU_DMA_END) return 0;
#endif
    if (a >= XBOX_APU_HEAP_ALIAS && a < XBOX_APU_HEAP_ALIAS + 0x04000000u) return 0;
    if (a >= g_xbox_image_lo && a < g_xbox_image_hi) return 0;
    return a >= xbox_ContiguousAllocatedBytes();
}

uint8_t *mcpx_apu_phys(uint64_t addr)
{
    uint32_t a = (uint32_t)addr & 0x0FFFFFFFu, page = a >> 12, base = page << 12;
    uint32_t gen = __atomic_load_n(&s_sands_apu_gen, __ATOMIC_ACQUIRE);
    SandsApuPage *e = &s_sands_apu_page[page & 255u];
    uint8_t *first, *last;
    if (e->gen == gen && e->page == page)
        return e->host + (a & 4095u);
    first = sands_apu_phys_slow(base);
    last = sands_apu_phys_slow(base | 4095u);
    if (last == first + 4095 && !sands_apu_fallback(base) && !sands_apu_fallback(base | 4095u)) {
        e->page = page;
        e->host = first;
        e->gen = gen;
        return first + (a & 4095u);
    }
    return sands_apu_phys_slow(addr);
}
