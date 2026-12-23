#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#define HW_VB_BYTES (16u << 20)
#define HW_IB_BYTES (2u << 20)
#define NG_DRAW_QUEUE 1024
static struct {
    uint32_t vertex_offset, index_offset, geometry_generation;
    uint32_t queued_bytes, queued_index_bytes, queued_count;
    int geometry;
} s_ng;
static unsigned wraps;
#define sands_spike_inc(x) (++wraps)
static void resot_geometry_destroy(int *g) { *g=0; }
static void ng_flush_draws_async(void)
{
    s_ng.vertex_offset=((s_ng.vertex_offset+127u)&~127u)+s_ng.queued_bytes;
    s_ng.index_offset+=s_ng.queued_index_bytes;
    s_ng.queued_bytes=s_ng.queued_index_bytes=s_ng.queued_count=0;
}
#include "ring.inc"
#include "reserve.inc"
int main(void)
{
    for (unsigned mode=0; mode<2; ++mode) {
        memset(&s_ng, 0, sizeof s_ng);
        sands_vb_usage=sands_ib_usage=(SandsRingUsage){0};
        unsigned vb=mode ? 512 : 9600, ib=mode ? 1200 : 64;
        for (int f=0; f<512; ++f) {
            for (int i=0; i<194; ++i) {
                ng_queue_reserve(vb*2,ib*3+4);
                s_ng.queued_bytes+=vb;
                s_ng.queued_index_bytes+=ib;
                ++s_ng.queued_count;
            }
            ng_flush_draws_async();
            assert(s_ng.vertex_offset<=HW_VB_BYTES && s_ng.index_offset<=HW_IB_BYTES);
            sands_ring_finish();
        }
        assert(!wraps && s_ng.geometry_generation>40);
    }
    s_ng.vertex_offset=HW_VB_BYTES;
    s_ng.queued_count=1;
    s_ng.geometry_generation=UINT32_MAX;
    s_ng.geometry=42;
    sands_ring_finish();
    assert(s_ng.vertex_offset && s_ng.geometry);
    ng_queue_reserve(128,4);
    assert(wraps==1 && !s_ng.vertex_offset && !s_ng.geometry && s_ng.geometry_generation==1);
    puts("1024 menu frames, VB and IB pressure, generation rollover OK");
}
