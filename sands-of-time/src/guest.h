/* Linux reserves the Xbox address space separately from host globals and
 * TLS (xbox_MemoryLayoutInit). Tell Clang just these two disjointness facts.
 * Otherwise every guest store can invalidate the base and the whole register
 * file, and every guest load can observe intermediate register values.
 *
 * Keep integer translation including the original 32-bit wrap. There is NO
 * assumption between two Xbox pointers (RAM mirrors!), nor across calls.
 * All MEM/SMEM lvalues, including the stack and device windows, retain their
 * original volatile qualifiers, widths and order. */
static inline __attribute__((always_inline)) void *sands_guest_ptr(uintptr_t base, uint32_t addr)
{
    void *p = (void *)(base + addr);
    __builtin_assume_separate_storage(p, &g_regs);
    __builtin_assume_separate_storage(p, &g_xbox_mem_offset);
    return p;
}

/* Same word accesses as XMM_STORE and recomp_xmm_store_half in the
 * pinned lift. Keep wrapping each lane address separately at 32 bits. */
static inline __attribute__((always_inline)) void sands_store(
        uintptr_t base, unsigned first, unsigned count, uint32_t addr, RecompXmm value)
{
    for (unsigned i = 0; i < count; ++i)
        *(volatile uint32_t *)sands_guest_ptr(base, addr + 4 * i) = value.u[first + i];
}
