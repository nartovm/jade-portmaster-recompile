#include <assert.h>
typedef struct {
    int shader, translated_vs, specialized_ps, composite, small_vsh, depth, cull, mask, vertex_stride, blend;
} NgPipelineKey;
#include "pso_policy.h"
int main(void)
{
    for (int reserve=0; reserve<=1; ++reserve) {
        assert(sands_live_worker(reserve,reserve,1,1,0));
        assert(!sands_live_worker(reserve+1,reserve,1,1,0));
        assert(sands_live_worker(reserve+1,reserve,1,1,1));
        assert(!sands_live_worker(reserve+1,reserve,1,0,1));
        assert(sands_live_worker(reserve+1,reserve,2,0,0));
    }
    assert(!sands_live_worker(0,1,2,1,1));
    for (int i=0; i<=8; ++i) {
        NgPipelineKey k={.shader=i,.translated_vs=1};
        assert(!sands_can_interpret(0,&k));
        assert(sands_can_interpret(2,&k)==(i==5 || i==7));
        k.composite=4;
        assert(sands_can_interpret(2,&k)==(i==4 || i==5 || i==7));
        assert(!sands_ps_reference(2,&k));
        k.specialized_ps=1;
        assert(!sands_ps_reference(2,&k));
        k.composite=0;
        assert(!sands_ps_reference(0,&k) && !sands_ps_reference(1,&k));
        assert(sands_ps_reference(2,&k)==(i==0 || i==4));
        assert(!sands_can_interpret(2,&k));
        k.small_vsh=1;
        assert(!sands_ps_reference(2,&k));
    }
    SandsReferenceKeys refs = {0};
    NgPipelineKey k = {.shader=4, .translated_vs=7, .specialized_ps=8, .mask=15, .vertex_stride=64};
    k.depth=2;
    sands_collect_reference(&refs,&k);
    assert(!refs.count);
    k.depth=0;
    sands_collect_reference(&refs,&k);
    k.specialized_ps=9;
    sands_collect_reference(&refs,&k);
    assert(refs.count==1 && !refs.key[0].specialized_ps && !refs.key[0].translated_vs);
    assert(refs.key[0].vertex_stride==64 && refs.key[0].mask==15);
    k.blend=1;
    sands_collect_reference(&refs,&k);
    k.vertex_stride=32;
    sands_collect_reference(&refs,&k);
    assert(refs.count==2 && refs.key[1].blend && refs.key[1].vertex_stride==64);
}
