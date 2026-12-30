/* Included in nv2a_direct.inc. Only the title can read D3D's current
 * state consistently. Ask it to send that state at its next flip. */
static uint32_t s_pb_replay;

void sands_pb_lost(void)
{
    s_gpu.prim = s_gpu.idx_count = s_gpu.inline_count = s_gpu.imm_count = 0;
    s_gpu.imm_used = s_gpu.inline_active = 0;
    s_gpu.idx = s_gpu_idx;
    __atomic_store_n(&s_pb_replay, 1, __ATOMIC_RELEASE);
}

/* A missed flip leaves the records ring a frame behind forever. Retire
 * the old marks only after draining even the title's unpublished words.
 * A loose slot may still belong to another thread preparing a token. */
static __attribute__((cold)) void sands_pb_recover(void)
{
    extern int sands_d3d_drain(void);
    extern void sands_d3d_replay(void);
    if (!sands_d3d_drain()) return;
    __atomic_store_n(&s_pb_replay, 0, __ATOMIC_RELEASE);
    InterlockedExchange(&s_direct_flips_done, s_direct_flips_issued);
    sands_d3d_replay();
}
