#ifndef SANDS_PSO_POLICY_H
#define SANDS_PSO_POLICY_H
#include <string.h>
/* Called under the compiler queue lock. The reserved reference worker
 * never takes translations. Explicit live caps disable adaptive scheduling. */
static inline int sands_live_worker(int id, int reserved, int cap, int adaptive, int backlog)
{
    if (adaptive && backlog && cap < 2) cap = 2;
    return id >= reserved && id - reserved < cap;
}

/* A cached ps_main pipeline can interpret the complete 8-sampler snapshot
 * while its specialization compiles. Never start another cold compilation
 * for this fallback. The interpreter VS uses the same packed program. */
enum { SANDS_PSO_LOOKUP_ONLY = 2 };
static inline int sands_ps_reference(int mode, const NgPipelineKey *k)
{
    return mode == 2 && k->specialized_ps && !k->composite && !k->small_vsh &&
           (k->shader == 0 || k->shader == 4);
}

static inline NgPipelineKey sands_reference_key(const NgPipelineKey *k)
{
    NgPipelineKey ref = *k;
    ref.translated_vs = 0;
    ref.specialized_ps = 0;
    return ref;
}

/* Bound the expensive ps_main variants. Pick only recently used, depth-free
 * color states from the journal. Keep the exact stride, blend and mask. */
enum { SANDS_PS_WARM_LIMIT = 2 };
typedef struct {
    NgPipelineKey key[SANDS_PS_WARM_LIMIT];
    unsigned count;
} SandsReferenceKeys;

static inline void sands_collect_reference(SandsReferenceKeys *refs, const NgPipelineKey *k)
{
    if (refs->count == SANDS_PS_WARM_LIMIT || k->shader != 4 || k->depth || k->cull ||
        (k->mask != 7 && k->mask != 15) || !sands_ps_reference(2, k)) return;
    NgPipelineKey ref = sands_reference_key(k);
    for (unsigned i = 0; i < refs->count; ++i)
        if (!memcmp(&refs->key[i], &ref, sizeof ref)) return;
    refs->key[refs->count++] = ref;
}

/* A generic combiner cannot use ps_simple: it may need extra samplers,
 * a different alpha test or a different blend input. In that case wait
 * for its specialized PSO rather than compiling the giant generic PS. */
static inline int sands_can_interpret(int mode, const NgPipelineKey *k)
{
    if (!mode || !k->translated_vs || k->specialized_ps) return 0;
    return k->shader == 5 || k->shader == 7 || (mode == 2 && k->shader == 4 && k->composite);
}
#endif
