/* Only the encoder (or the owner after ng_join) walks the pipeline list.
 * The workers publish gpu with READY. Never put a borrowed pointer in the
 * requested entry: the next batch must ask for the real one again. */
static __attribute__((noinline)) int sands_try_draw(const NgBatch *B, uint32_t i, SDL_GPUGraphicsPipeline **ready, uint8_t *reference)
{
    const NgDraw *d = &B->queued[i];
    const NgPipelineKey *k = &d->key;
    NgPipeline *best = NULL;
    int least = 8;
    uint64_t pending = 0;
    if (!sands_warm.nowait || sands_compact_wait_mode() != 2 || d->sands_host || k->composite ||
        k->small_vsh || k->clear_stencil || (k->shader != 4 && k->shader != 5 && k->shader != 7)) return 0;

    /* Only after the usual indexed lookups missed. The real program or
     * its reference may have finished while an earlier draw waited. */
    for (NgPipeline *p = s_ng.pipelines; p; p = p->next) {
        int distance = sands_pso_distance(k, &p->key);
        if (distance < 0 || distance >= least) continue;
        int state = SDL_GetAtomicInt(&p->state);
        if (!distance && state == NG_PSO_PENDING) pending = p->enqueued_ns;
        if (state != NG_PSO_READY || !p->gpu) continue;
        best = p;
        least = distance;
        if (!least) break;
    }
    if (best) {
        *ready = best->gpu;
        /* The miss already left reads[i] at zero (all fragment constants).
         * The interpreter also needs the packed vertex program. */
        *reference = !best->key.translated_vs;
        return 1;
    }
    /* Leave ready NULL for a short time only. A failed build still takes
     * the normal retry path. Keep every draw in a visibility query. */
    return pending && sands_pso_overlay(d) && !s_ng_visibility.enabled && !B->vis_event_count &&
        !(B->hid_frame && B->hid_draw == i) && sands_mono_ns() - pending < 500000000ull;
}
