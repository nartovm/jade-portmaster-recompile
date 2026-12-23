/* Only the executor advances these cursors. The submitted batch already
 * owns its offsets. Never invalidate a generation while it has queued draws.
 * Track peak requested end, since index expansion and vertex dedup can make
 * the reservation much larger than the actual upload. */
typedef struct {
    uint32_t start, peak, previous;
} SandsRingUsage;
static SandsRingUsage sands_vb_usage, sands_ib_usage;

static void sands_ring_request(SandsRingUsage *u, uint32_t end)
{
    if (end > u->start && end - u->start > u->peak) u->peak = end - u->start;
}

static int sands_ring_short(SandsRingUsage *u, uint32_t offset, uint32_t size, uint32_t pad)
{
    sands_ring_request(u, offset);
    u->previous -= u->previous / 8;
    if (u->peak > u->previous) u->previous = u->peak;
    u->start = offset;
    u->peak = 0;
    uint32_t reserve = u->previous + u->previous / 2 + pad;
    if (reserve > size / 2) reserve = size / 2;
    return offset > size - reserve;
}

static void sands_ring_reset(void)
{
    s_ng.vertex_offset = s_ng.index_offset = 0;
    sands_vb_usage.start = sands_ib_usage.start = 0;
    if (++s_ng.geometry_generation == 0) {
        resot_geometry_destroy(&s_ng.geometry);
        s_ng.geometry_generation = 1;
    }
}

static void sands_ring_finish(void)
{
    if (s_ng.queued_count) return;
    int vb = sands_ring_short(&sands_vb_usage, s_ng.vertex_offset, HW_VB_BYTES, 262144);
    int ib = sands_ring_short(&sands_ib_usage, s_ng.index_offset, HW_IB_BYTES, 65536);
    if (vb || ib) sands_ring_reset();
}
