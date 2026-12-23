// Sands GPU pass timing and Vulkan wait accounting (toolchain/gpu-trace.py).
// Built into every library. Timestamps are written only when
// SANDS_GPU_PASS_TIME (or the older SANDS_GPU_TRACE) names a sampling
// interval: one query pool per sampled submission, read after its fence and
// two more retirements, without VK_QUERY_RESULT_WAIT_BIT.

static VulkanRenderer *sands_stats_renderer;

// Wait totals and GPU totals for the game's [SPIKE] lines and summaries.
// Layout of out[]: SANDS_WAIT_* totals in ns, then sampled submissions,
// GPU busy ns, span ns, present-pass ns, idle gap ns, gaps measured.
__attribute__((visibility("default")))
int SDLCALL RESOT_GetSandsVulkanStats(Uint64 *out, int count)
{
    VulkanRenderer *r = sands_stats_renderer;
    int i;
    if (!r || !out) return 0;
    for (i = 0; i < count && i < SANDS_STAT_COUNT; ++i)
        out[i] = __atomic_load_n(&r->sandsStat[i], __ATOMIC_RELAXED);
    return i;
}

static void sands_trace_begin(VulkanCommandBuffer *cb)
{
    VulkanRenderer *r = cb->renderer;
    if (!r->traceInterval) return;
    Uint32 id = (Uint32)SDL_AddAtomicInt(&r->traceNumber, 1);
    if (id % r->traceInterval) return;
    SandsTrace *t = SDL_calloc(1, sizeof(*t));
    if (!t) return;
    VkQueryPoolCreateInfo info = {0};
    info.sType = VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO;
    info.queryType = VK_QUERY_TYPE_TIMESTAMP;
    info.queryCount = SANDS_PASSES * 2 + 1;
    if (r->vkCreateQueryPool(r->logicalDevice, &info, NULL, &t->pool) != VK_SUCCESS) {
        SDL_free(t);
        return;
    }
    t->id = id;
    cb->trace = t;
    r->vkCmdResetQueryPool(cb->commandBuffer, t->pool, 0, info.queryCount);
    // When the GPU starts this command buffer: the idle gap before it is
    // the distance from the previous submission's last pass.
    r->vkCmdWriteTimestamp(cb->commandBuffer, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,
                           t->pool, SANDS_PASSES * 2);
}

static SandsPass *sands_pass_start(VulkanCommandBuffer *cb, const char *kind)
{
    SandsTrace *t = cb->trace;
    if (!t || t->count == SANDS_PASSES) return NULL;
    SandsPass *p = &t->pass[t->count];
    p->kind = kind;
    p->load = p->store = p->zload = p->zstore = -1;
    // Consecutive bottom-of-pipe markers. This measures progress on the
    // fragment timeline, including intervening stalls, not shader cycles.
    // A present pass also includes the wait for the swapchain image's
    // semaphore (the compositor), which blocks its colour output stage.
    cb->renderer->vkCmdWriteTimestamp(cb->commandBuffer, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT,
                                      t->pool, t->count * 2);
    return p;
}

static void sands_pass_end(VulkanCommandBuffer *cb)
{
    SandsTrace *t = cb->trace;
    if (!t || t->count == SANDS_PASSES) return;
    cb->renderer->vkCmdWriteTimestamp(cb->commandBuffer, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT,
                                      t->pool, t->count * 2 + 1);
    ++t->count;
}

static void sands_trace_report(VulkanRenderer *r, SandsTrace *t)
{
    if (!t) return;
    Uint64 ticks[SANDS_PASSES * 2], begin = 0;
    double ms = r->physicalDeviceProperties.properties.limits.timestampPeriod / 1e6;
    // Unwritten queries stay unavailable, so the passes and the start are
    // read separately.
    if (t->count && r->vkGetQueryPoolResults(r->logicalDevice, t->pool, 0, t->count * 2,
            sizeof(ticks), ticks, sizeof(*ticks), VK_QUERY_RESULT_64_BIT) == VK_SUCCESS &&
        r->vkGetQueryPoolResults(r->logicalDevice, t->pool, SANDS_PASSES * 2, 1,
            sizeof(begin), &begin, sizeof(begin), VK_QUERY_RESULT_64_BIT) == VK_SUCCESS) {
        Uint64 busy = 0, present = 0, end = ticks[2 * t->count - 1];
        double gap = -1;
        for (Uint32 i = 0; i < t->count; ++i) {
            Uint64 d = ticks[2 * i + 1] - ticks[2 * i];
            busy += d;
            if (t->pass[i].kind[0] == 'p') present += d;
        }
        // Retirement order can differ from submission order: keep a few
        // recent ends and measure the gap only behind the immediate predecessor.
        for (Uint32 k = 0; k < SANDS_TRACE_ENDS; ++k)
            if (r->traceEnd[k].id + 1 == t->id && r->traceEnd[k].ticks && begin >= r->traceEnd[k].ticks)
                gap = (double)(begin - r->traceEnd[k].ticks) * ms;
        r->traceEnd[r->traceEndNext].id = t->id;
        r->traceEnd[r->traceEndNext].ticks = end;
        r->traceEndNext = (r->traceEndNext + 1) % SANDS_TRACE_ENDS;

        double span = (double)(end - begin) * ms;
        __atomic_fetch_add(&r->sandsStat[SANDS_STAT_SAMPLES], 1, __ATOMIC_RELAXED);
        __atomic_fetch_add(&r->sandsStat[SANDS_STAT_BUSY], (Uint64)(busy * ms * 1e6), __ATOMIC_RELAXED);
        __atomic_fetch_add(&r->sandsStat[SANDS_STAT_SPAN], (Uint64)(span * 1e6), __ATOMIC_RELAXED);
        __atomic_fetch_add(&r->sandsStat[SANDS_STAT_PRESENT], (Uint64)(present * ms * 1e6), __ATOMIC_RELAXED);
        if (gap >= 0) {
            __atomic_fetch_add(&r->sandsStat[SANDS_STAT_GAP], (Uint64)(gap * 1e6), __ATOMIC_RELAXED);
            __atomic_fetch_add(&r->sandsStat[SANDS_STAT_GAPS], 1, __ATOMIC_RELAXED);
        }
        // Every sampled submission when sampling sparsely; with every
        // submission sampled, only the slow ones (SANDS_GPU_SLOW_MS).
        if (span >= r->traceSlowMs || present * ms >= r->traceSlowMs || gap >= r->traceSlowMs) {
            SDL_Log("[GPUtime] submission=%u passes=%u span=%.3f ms busy=%.3f present=%.3f gap=%.3f",
                    t->id, t->count, span, busy * ms, present * ms, gap);
            for (Uint32 i = 0; i < t->count; ++i) {
                SandsPass *p = &t->pass[i];
                SDL_Log("[GPUtime] %u.%u %s target=%x %ux%u draws=%u c=%d/%d z=%d/%d ms=%.3f",
                        t->id, i, p->kind, p->target, p->w, p->h, p->draws,
                        p->load, p->store, p->zload, p->zstore, (ticks[2*i+1]-ticks[2*i])*ms);
            }
        }
    }
    r->vkDestroyQueryPool(r->logicalDevice, t->pool, NULL);
    SDL_free(t);
}

// submitLock protects the retirement queue. A cancelled command buffer
// never reaches the device and has no results to collect.
static void sands_trace_retire(VulkanRenderer *r, VulkanCommandBuffer *cb, bool cancel)
{
    if (!cb->trace && !r->traceDone[0] && !r->traceDone[1]) return;
    SandsTrace *old = r->traceDone[0];
    r->traceDone[0] = r->traceDone[1];
    r->traceDone[1] = cb->trace;
    if (cancel && cb->trace) cb->trace->count = 0;
    cb->trace = NULL;
    sands_trace_report(r, old);
}
