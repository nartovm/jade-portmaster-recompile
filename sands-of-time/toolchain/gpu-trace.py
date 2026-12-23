"""Instrument the pinned, patched SDL Vulkan backend.

Applied to every build (toolchain/build-sdl.sh). Three parts:

* Wait accounting, always on: nanoseconds spent waiting for the in-flight
  fence and for vkAcquireNextImageKHR when acquiring a swapchain image, for
  the previous present to return, for submission room, in vkQueueSubmit, in
  submission cleanup and in vkQueuePresentKHR itself. A handful of clock
  reads per frame. RESOT_GetSandsVulkanStats exports the totals.
* GPU pass timestamps, off unless SANDS_GPU_PASS_TIME=N (or the older
  SANDS_GPU_TRACE=N) samples every Nth command buffer. [GPUtime] lines are
  printed for every sampled submission when N > 1, and only for submissions
  slower than SANDS_GPU_SLOW_MS (default 30) when N = 1.
* Presentation (wave J). The present thread first waits for the frame's
  rendering, then for the blit (which waits for the compositor's image
  semaphore), then calls vkQueuePresentKHR, and accounts the three apart:
  before, all of it was one "vkQueuePresentKHR" time. SANDS_PRESENT_SPLIT=0
  keeps the single wait. SANDS_SWAPCHAIN_IMAGES=N asks for more swapchain
  images than frames in flight (SDL asks for exactly that many). The present
  mode and image count the surface actually gave are logged.
* Descriptor binding, off unless SANDS_BIND_CHANGED=1. SDL rebinds all four
  graphics sets with every dynamic offset when any of them changed; a guest
  draw usually changes only its vertex constants (set 1). With the option only
  the range of sets that differ from what is bound is bound. Desktop drivers
  gain nothing from it (46 ns a draw against 43); Mali is not measured.

These are edits to this port's private copy of SDL. SDL does not take
AI-written contributions (its CLAUDE.md): do not send any of it upstream.
"""
from pathlib import Path
import sys

file = Path(sys.argv[1])
text = file.read_text()


def inject(marker, body, after=False):
    global text
    if text.count(marker) != 1:
        raise ValueError(f'Unexpected SDL layout at {marker!r}')
    text = text.replace(marker, marker+body if after else body+marker)


def swap(old, new):
    global text
    if text.count(old) != 1:
        raise ValueError(f'Unexpected SDL layout at {old!r}')
    text = text.replace(old, new)


# Descriptor sets: bind only what changed since the last bind.
inject('    VulkanGraphicsPipelineResourceLayout *resotGraphicsLayout;\n', '''    // Sands: what the last graphics vkCmdBindDescriptorSets left bound.
    VkPipelineLayout sandsBoundLayout; // VK_NULL_HANDLE: nothing in this recording
    VkDescriptorSet sandsBoundSets[4];
    Uint32 sandsBoundOffsets[MAX_UNIFORM_BUFFERS_PER_STAGE * 2];
''', after=True)
inject('    commandBuffer->resotGraphicsLayout = NULL; /* RE-SoT: fresh recording, no bound sets. */\n',
       '    commandBuffer->sandsBoundLayout = VK_NULL_HANDLE;\n', after=True)
swap('''    renderer->vkCmdBindDescriptorSets(
        commandBuffer->commandBuffer,
        VK_PIPELINE_BIND_POINT_GRAPHICS,
        resourceLayout->pipelineLayout,
        0,
        4,
        sets,
        dynamicOffsetCount,
        dynamicOffsets);
''', '''    // Sands: the dynamic offsets belong to sets 1 (vertex) and 3 (fragment).
    static SDL_AtomicInt sandsBindMode; // 0 unread, 1 changed sets, 2 all
    int bindMode = SDL_GetAtomicInt(&sandsBindMode);
    if (!bindMode) {
        const char *value = SDL_getenv("SANDS_BIND_CHANGED");
        bindMode = value && *value == '1' ? 1 : 2;
        SDL_SetAtomicInt(&sandsBindMode, bindMode);
    }
    Uint32 vertexOffsets = resourceLayout->vertexUniformBufferCount;
    Uint32 offsetStart[5] = { 0, 0, vertexOffsets, vertexOffsets, dynamicOffsetCount };
    Uint32 firstSet = 0, endSet = 4;
    if (bindMode == 1 && commandBuffer->sandsBoundLayout == resourceLayout->pipelineLayout) {
#define SANDS_SET_BOUND(n) (sets[n] == commandBuffer->sandsBoundSets[n] && \\
    !SDL_memcmp(dynamicOffsets + offsetStart[n], commandBuffer->sandsBoundOffsets + offsetStart[n], \\
                (offsetStart[(n) + 1] - offsetStart[n]) * sizeof(Uint32)))
        while (firstSet < 4 && SANDS_SET_BOUND(firstSet)) firstSet += 1;
        while (endSet > firstSet && SANDS_SET_BOUND(endSet - 1)) endSet -= 1;
#undef SANDS_SET_BOUND
    }
    if (firstSet < endSet) {
        renderer->vkCmdBindDescriptorSets(
            commandBuffer->commandBuffer,
            VK_PIPELINE_BIND_POINT_GRAPHICS,
            resourceLayout->pipelineLayout,
            firstSet,
            endSet - firstSet,
            sets + firstSet,
            offsetStart[endSet] - offsetStart[firstSet],
            dynamicOffsets + offsetStart[firstSet]);
        commandBuffer->sandsBoundLayout = resourceLayout->pipelineLayout;
        SDL_memcpy(commandBuffer->sandsBoundSets, sets, sizeof(sets));
        SDL_memcpy(commandBuffer->sandsBoundOffsets, dynamicOffsets, dynamicOffsetCount * sizeof(Uint32));
    }
''')

inject('typedef struct VulkanCommandBuffer\n', '''// Sands GPU timing and wait accounting (toolchain/gpu-trace.py)
enum { SANDS_PASSES = 128, SANDS_TRACE_ENDS = 8 };
enum {
    SANDS_WAIT_FENCE, SANDS_WAIT_IMAGE, SANDS_WAIT_PRESENT, SANDS_WAIT_ROOM,
    SANDS_WAIT_QSUBMIT, SANDS_WAIT_CLEANUP, SANDS_WAIT_QPRESENT,
    SANDS_STAT_SAMPLES, SANDS_STAT_BUSY, SANDS_STAT_SPAN, SANDS_STAT_PRESENT,
    SANDS_STAT_GAP, SANDS_STAT_GAPS, SANDS_WAIT_PGPU, SANDS_WAIT_PIMG, SANDS_STAT_COUNT
};
#define SANDS_WAIT_ADD(r, slot, t0) \\
    __atomic_fetch_add(&(r)->sandsStat[slot], SDL_GetTicksNS() - (t0), __ATOMIC_RELAXED)
typedef struct {
    const char *kind;
    Uint32 target, w, h, draws;
    int load, store, zload, zstore;
} SandsPass;
typedef struct {
    VkQueryPool pool;
    Uint32 id, count;
    SandsPass pass[SANDS_PASSES];
} SandsTrace;

''')
inject('    VulkanPresentData *presentDatas;', '    SandsTrace *trace;\n')
inject('    VkQueue unifiedQueue;', '''    SDL_AtomicInt traceNumber;
    Uint32 traceInterval;
    double traceSlowMs;
    SandsTrace *traceDone[2];
    struct { Uint32 id; Uint64 ticks; } traceEnd[SANDS_TRACE_ENDS];
    Uint32 traceEndNext;
    Uint64 sandsStat[SANDS_STAT_COUNT];
    bool sandsPresentSplit;
    VulkanFenceHandle *sandsRenderFence;      // the last submission without a present
    VulkanFenceHandle *sandsPresentFences[2]; // rendering, blit: held for the present thread
''')
inject('    commandBuffer->commandBuffer = commandBufferHandle;',
       '    commandBuffer->trace = NULL;\n')
inject('    renderer->submitLock = SDL_CreateMutex();', '''    sands_stats_renderer = renderer;
    const char *sample = SDL_GetHint("SANDS_GPU_PASS_TIME");
    if (!sample || SDL_atoi(sample) <= 0) sample = SDL_GetHint("SANDS_GPU_TRACE");
    if (sample && SDL_atoi(sample) > 0) {
        Uint32 n = 0;
        const char *slow = SDL_GetHint("SANDS_GPU_SLOW_MS");
        renderer->vkGetPhysicalDeviceQueueFamilyProperties(renderer->physicalDevice, &n, NULL);
        VkQueueFamilyProperties *qp = SDL_stack_alloc(VkQueueFamilyProperties, n);
        renderer->vkGetPhysicalDeviceQueueFamilyProperties(renderer->physicalDevice, &n, qp);
        const VkPhysicalDeviceLimits *lim = &renderer->physicalDeviceProperties.properties.limits;
        if (renderer->queueFamilyIndex < n && qp[renderer->queueFamilyIndex].timestampValidBits == 64 &&
            lim->timestampComputeAndGraphics)
            renderer->traceInterval = SDL_atoi(sample);
        renderer->traceSlowMs = slow ? SDL_atof(slow) : renderer->traceInterval == 1 ? 30.0 : 0.0;
        SDL_Log("[GPUtime] pass timing %s: every %u submissions, period %.4f ns, slow %.1f ms",
                renderer->traceInterval ? "on" : "unsupported (needs 64-bit graphics timestamps)",
                renderer->traceInterval, lim->timestampPeriod, renderer->traceSlowMs);
        SDL_stack_free(qp);
    }
''')
inject('static bool VULKAN_INTERNAL_BeginCommandBuffer(\n',
       Path(__file__).with_suffix('.inc').read_text() + '\n')
inject('    CHECK_VULKAN_ERROR_AND_RETURN(result, vkBeginCommandBuffer, false);',
       '\n    sands_trace_begin(commandBuffer);', True)
inject('    renderer->vkCmdBeginRenderPass(', '''    SandsPass *sp = sands_pass_start(vulkanCommandBuffer, "render");
    if (sp) {
        sp->w = framebufferWidth;
        sp->h = framebufferHeight;
        if (numColorTargets) {
            sp->target = (Uint32)(uintptr_t)colorTargetInfos[0].texture;
            sp->load = colorTargetInfos[0].load_op;
            sp->store = colorTargetInfos[0].store_op;
            for (Uint32 k = 0; k < vulkanCommandBuffer->presentDataCount; ++k) {
                VulkanPresentData *pd = &vulkanCommandBuffer->presentDatas[k];
                if ((VulkanTextureContainer *)colorTargetInfos[0].texture ==
                    &pd->windowData->textureContainers[pd->swapchainImageIndex])
                    sp->kind = "present";
            }
        }
        if (depthStencilTargetInfo) {
            sp->zload = depthStencilTargetInfo->load_op;
            sp->zstore = depthStencilTargetInfo->store_op;
        }
    }
''')
inject('    renderer->vkCmdEndRenderPass(\n        vulkanCommandBuffer->commandBuffer);',
       '\n    sands_pass_end(vulkanCommandBuffer);', True)
for draw in ('Draw', 'DrawIndexed'):
    inject('    renderer->vkCmd'+draw+'(', '''    SandsTrace *trace = vulkanCommandBuffer->trace;
    if (trace && trace->count < SANDS_PASSES) ++trace->pass[trace->count].draws;
''')
for op, call in [('Begin', 'sands_pass_start((VulkanCommandBuffer *)commandBuffer, "copy");'),
                 ('End', 'sands_pass_end((VulkanCommandBuffer *)commandBuffer);')]:
    inject(f'static void VULKAN_{op}CopyPass(\n    SDL_GPUCommandBuffer *commandBuffer)\n{{\n',
           '    '+call+'\n', True)
inject('    imageCopy.extent.width = w;', '''    SandsTrace *trace = vulkanCommandBuffer->trace;
    if (trace && trace->count < SANDS_PASSES) {
        SandsPass *sp = &trace->pass[trace->count];
        sp->w = w; sp->h = h;
        sp->target = (Uint32)(uintptr_t)destination->texture;
    }
''')
inject('    bool cancel)\n{\n', '    sands_trace_retire(renderer, commandBuffer, cancel);\n', True)
inject('    SDL_DestroyMutex(renderer->submitLock);', '''    sands_trace_report(renderer, renderer->traceDone[0]);
    sands_trace_report(renderer, renderer->traceDone[1]);
    renderer->traceDone[0] = renderer->traceDone[1] = NULL;
    if (sands_stats_renderer == renderer) sands_stats_renderer = NULL;
''')

# Wait accounting.
swap('''            // If we are blocking, just wait for the fence!
            if (!VULKAN_WaitForFences(
                (SDL_GPURenderer *)renderer,
                true,
                &windowData->inFlightFences[windowData->frameCounter],
                1)) {
                return false;
            }''', '''            // If we are blocking, just wait for the fence!
            Uint64 sandsFence = SDL_GetTicksNS();
            bool sandsFenceOk = VULKAN_WaitForFences(
                (SDL_GPURenderer *)renderer,
                true,
                &windowData->inFlightFences[windowData->frameCounter],
                1);
            SANDS_WAIT_ADD(renderer, SANDS_WAIT_FENCE, sandsFence);
            if (!sandsFenceOk) {
                return false;
            }''')
swap('''        acquireResult = renderer->vkAcquireNextImageKHR(''', '''        Uint64 sandsImage = SDL_GetTicksNS();
        acquireResult = renderer->vkAcquireNextImageKHR(''')
inject('            &swapchainImageIndex);\n', '        SANDS_WAIT_ADD(renderer, SANDS_WAIT_IMAGE, sandsImage);\n', True)
swap('    SDL_WaitSemaphore(renderer->presentDone);\n', '''    Uint64 sandsPresent = SDL_GetTicksNS();
    SDL_WaitSemaphore(renderer->presentDone);
    SANDS_WAIT_ADD(renderer, SANDS_WAIT_PRESENT, sandsPresent);
''')
swap('        renderer->presentStatus = renderer->vkQueuePresentKHR(renderer->presentQueue, &info);\n', '''        Uint64 sandsQueuePresent = SDL_GetTicksNS();
        renderer->presentStatus = renderer->vkQueuePresentKHR(renderer->presentQueue, &info);
        SANDS_WAIT_ADD(renderer, SANDS_WAIT_QPRESENT, sandsQueuePresent);
''')
swap('    if (!SandsSubmissionRoom(renderer)) {', '''    Uint64 sandsRoom = SDL_GetTicksNS();
    bool sandsRoomOk = SandsSubmissionRoom(renderer);
    SANDS_WAIT_ADD(renderer, SANDS_WAIT_ROOM, sandsRoom);
    if (!sandsRoomOk) {''')
swap('''    vulkanResult = renderer->vkQueueSubmit(
        renderer->unifiedQueue,
        1,
        &submitInfo,
        vulkanCommandBuffer->inFlightFence->fence);
''', '''    Uint64 sandsSubmit = SDL_GetTicksNS();
    vulkanResult = renderer->vkQueueSubmit(
        renderer->unifiedQueue,
        1,
        &submitInfo,
        vulkanCommandBuffer->inFlightFence->fence);
    SANDS_WAIT_ADD(renderer, SANDS_WAIT_QSUBMIT, sandsSubmit);
''')
swap('''    if (performCleanups || renderer->submittedCommandBufferCount >= SANDS_MAX_SUBMITTED) {
        for (Sint32 i = renderer->submittedCommandBufferCount - 1; i >= 0; i -= 1) {''',
     '''    Uint64 sandsCleanup = SDL_GetTicksNS();
    if (performCleanups || renderer->submittedCommandBufferCount >= SANDS_MAX_SUBMITTED) {
        for (Sint32 i = renderer->submittedCommandBufferCount - 1; i >= 0; i -= 1) {''')
swap('''        VULKAN_INTERNAL_PerformPendingDestroys(renderer);
    }

    if (outFence) {''', '''        VULKAN_INTERNAL_PerformPendingDestroys(renderer);
    }
    SANDS_WAIT_ADD(renderer, SANDS_WAIT_CLEANUP, sandsCleanup);

    if (outFence) {''')

funcs = file.with_name('SDL_gpu_vulkan_vkfuncs.h')
functions = funcs.read_text()
marker = 'VULKAN_DEVICE_FUNCTION(vkCmdDraw)'
assert functions.count(marker) == 1
extra = ['CreateQueryPool', 'DestroyQueryPool', 'GetQueryPoolResults', 'CmdResetQueryPool', 'CmdWriteTimestamp']
funcs.write_text(functions.replace(marker, marker + ''.join('\nVULKAN_DEVICE_FUNCTION(vk'+f+')' for f in extra)))

# ---- presentation (wave J) ----
inject('static int SDLCALL SandsPresentThread(void *arg)\n',
       'static void VULKAN_ReleaseFence(SDL_GPURenderer *driverData, SDL_GPUFence *fence);\n\n')
# The present thread: rendering, then blit and compositor, then the WSI call.
swap('''        Uint64 sandsQueuePresent = SDL_GetTicksNS();''', '''        for (int i = 0; i < 2; i++) {
            VulkanFenceHandle *fence = renderer->sandsPresentFences[i];
            if (!fence) continue;
            Uint64 sandsRendered = SDL_GetTicksNS();
            renderer->vkWaitForFences(renderer->logicalDevice, 1, &fence->fence, VK_TRUE, SDL_MAX_UINT64);
            SANDS_WAIT_ADD(renderer, i ? SANDS_WAIT_PIMG : SANDS_WAIT_PGPU, sandsRendered);
        }
        Uint64 sandsQueuePresent = SDL_GetTicksNS();''')
# Both fences are released once the present is over.
swap('''    SANDS_WAIT_ADD(renderer, SANDS_WAIT_PRESENT, sandsPresent);
''', '''    SANDS_WAIT_ADD(renderer, SANDS_WAIT_PRESENT, sandsPresent);
    for (int i = 0; i < 2; i++) {
        if (renderer->sandsPresentFences[i]) {
            VULKAN_ReleaseFence((SDL_GPURenderer *)renderer, (SDL_GPUFence *)renderer->sandsPresentFences[i]);
            renderer->sandsPresentFences[i] = NULL;
        }
    }
''')
swap('''            renderer->presentPending = true;
''', '''            if (renderer->sandsPresentSplit) {
                renderer->sandsPresentFences[0] = renderer->sandsRenderFence;
                renderer->sandsRenderFence = NULL;
                (void)SDL_AtomicIncRef(&vulkanCommandBuffer->inFlightFence->referenceCount);
                renderer->sandsPresentFences[1] = vulkanCommandBuffer->inFlightFence;
            }
            renderer->presentPending = true;
''')
inject('''    // Present, if applicable
''', '''    if (renderer->sandsPresentSplit && renderer->presentThread && vulkanCommandBuffer->presentDataCount == 0) {
        if (renderer->sandsRenderFence) {
            VULKAN_ReleaseFence((SDL_GPURenderer *)renderer, (SDL_GPUFence *)renderer->sandsRenderFence);
        }
        (void)SDL_AtomicIncRef(&vulkanCommandBuffer->inFlightFence->referenceCount);
        renderer->sandsRenderFence = vulkanCommandBuffer->inFlightFence;
    }

''')
swap('''    VULKAN_Wait(device->driverData);

    for (Sint32 i = renderer->claimedWindowCount - 1; i >= 0; i -= 1) {''', '''    VULKAN_Wait(device->driverData);
    if (renderer->sandsRenderFence) {
        VULKAN_ReleaseFence(device->driverData, (SDL_GPUFence *)renderer->sandsRenderFence);
        renderer->sandsRenderFence = NULL;
    }

    for (Sint32 i = renderer->claimedWindowCount - 1; i >= 0; i -= 1) {''')
inject('    SandsStartPresent(renderer);\n',
       '    renderer->sandsPresentSplit = SDL_GetHintBoolean("SANDS_PRESENT_SPLIT", true);\n')
# More images than frames in flight, and what the surface gave.
inject('    Uint32 requestedImageCount = renderer->allowedFramesInFlight;\n', '''    const char *sandsImages = SDL_GetHint("SANDS_SWAPCHAIN_IMAGES");
    if (sandsImages && SDL_atoi(sandsImages) > (int)requestedImageCount) {
        requestedImageCount = SDL_min((Uint32)SDL_atoi(sandsImages), 4);
    }
''', True)
swap('''        &windowData->swapchain);

    if (swapchainCreateInfo.oldSwapchain != VK_NULL_HANDLE) {''', '''        &windowData->swapchain);

    static const char *const sandsModeName[] = { "IMMEDIATE", "MAILBOX", "FIFO", "FIFO_RELAXED" };
    char sandsModes[96] = "";
    for (Uint32 m = 0; m < swapchainSupportDetails.presentModesLength; m++) {
        Uint32 mode = (Uint32)swapchainSupportDetails.presentModes[m];
        SDL_strlcat(sandsModes, " ", sizeof(sandsModes));
        SDL_strlcat(sandsModes, mode < SDL_arraysize(sandsModeName) ? sandsModeName[mode] : "other", sizeof(sandsModes));
    }

    if (swapchainCreateInfo.oldSwapchain != VK_NULL_HANDLE) {''')
inject('''    swapchainImages = SDL_stack_alloc(VkImage, windowData->imageCount);
''', '''    SDL_Log("[SANDS] swapchain %ux%u: present mode %s (offered:%s), %u images (asked %u, surface %u..%u)",
            windowData->width, windowData->height,
            (Uint32)swapchainCreateInfo.presentMode < SDL_arraysize(sandsModeName) ?
                sandsModeName[swapchainCreateInfo.presentMode] : "other",
            sandsModes, windowData->imageCount, requestedImageCount,
            swapchainSupportDetails.capabilities.minImageCount, swapchainSupportDetails.capabilities.maxImageCount);

''')

# Export the statistics reader next to the RE-SoT symbols.
sym = file.parents[3] / 'src/dynapi/SDL_dynapi.sym'
symbols = sym.read_text()
anchor = '    RESOT_GetVulkanQueryAPI;\n'
if symbols.count(anchor) != 1:
    raise ValueError('Unexpected SDL_dynapi.sym layout')
sym.write_text(symbols.replace(anchor, anchor + '    RESOT_GetSandsVulkanStats;\n'))
file.write_text(text)
