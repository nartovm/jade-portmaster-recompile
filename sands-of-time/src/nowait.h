/* A draw keeps its vertices, constants and samplers even when a different
 * pipeline draws it. The programs are interned, so compare them by identity. */
#ifndef SANDS_NOWAIT_H
#define SANDS_NOWAIT_H

/* The new shader 4 draws on 28 December wrote only alpha, with the same
 * combiner and different vertex programs. vs_uber can run all of them.
 * Keep the combiner: ps_simple cannot draw these and ps_main is expensive. */
static inline int sands_vs_reference(const NgPipelineKey *k, NgPipelineKey *ref)
{
    if (k->shader != 4 || !k->translated_vs || !k->specialized_ps || k->sands_fast ||
        k->composite || k->small_vsh || k->clear_stencil) return 0;
    *ref = *k;
    ref->translated_vs = NULL;
    return 1;
}

/* Zero is the requested pipeline. Prefer the same programs, then a general
 * fragment program or the vertex interpreter. Never exchange two different
 * specializations, even if they read the same number of textures. */
static inline int sands_pso_distance(const NgPipelineKey *k, const NgPipelineKey *p)
{
    if (k->shader != p->shader || k->vertex_stride != p->vertex_stride || k->format != p->format ||
        k->small_vsh || p->small_vsh || k->composite || p->composite || k->clear_stencil || p->clear_stencil ||
        k->mask != p->mask || k->depth != p->depth || ((k->depth & 1) && (k->write != p->write || k->cmp != p->cmp)) ||
        k->blend != p->blend || (k->blend && (k->src != p->src || k->dst != p->dst || k->op != p->op)) ||
        (p->translated_vs && p->translated_vs != k->translated_vs) ||
        (p->specialized_ps && p->specialized_ps != k->specialized_ps) ||
        (p->sands_fast && (!p->translated_vs || p->sands_fast != k->sands_fast))) return -1;

    /* Reversing both face and winding rejects the very same triangles.
     * Without culling the guest's last winding is immaterial. */
    int distance = 0;
    if (k->cull != p->cull) {
        if (!k->cull || !p->cull || k->ccw == p->ccw) return -1;
        distance = 1;
    } else if (k->cull && k->ccw != p->ccw) return -1;
    if (k->sands_fast != p->sands_fast || k->specialized_ps != p->specialized_ps) distance += 2;
    if (k->translated_vs != p->translated_vs) distance += 4;
    return distance;
}

/* Only an extra layer of colour can come late. Keep alpha masks, depth
 * writers and models with bones. Even an unmarked quad may fill a target
 * that a later pass samples. */
static inline int sands_pso_overlay(const NgDraw *d)
{
    const NgPipelineKey *k = &d->key;
    return !d->sands_host && !d->sands_full_overwrite && !d->sands_full_zs && !d->sands_post_chain &&
        !d->sands_level && !d->sands_hid && d->index_count > 6 && !k->composite && !k->clear_stencil &&
        k->translated_vs && k->translated_vs->cbytes != SANDS_VS_FULL && k->mask == 7 &&
        (k->depth & 3) == 3 && !k->write && k->cmp == 0x203 && k->blend && k->op == 0x8006 &&
        ((k->src == 0x302 && k->dst == 0x303) || ((k->src == 1 || k->src == 0x302) && k->dst == 1));
}
#endif
