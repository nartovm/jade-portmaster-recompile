/* Included by SDL_gpu_vulkan.c. Keep the two RE-SoT exports. The path is
 * configured at startup before workers start creating graphics pipelines. */
static char resot_pc_path[1024];

__attribute__((visibility("default")))
void SDLCALL RESOT_SetVulkanPipelineCachePath(const char *path)
{
    SDL_strlcpy(resot_pc_path, path ? path : "", sizeof resot_pc_path);
}

static VkPipelineCache resot_pipeline_cache(VulkanRenderer *r)
{
    if (!r->pcLock || !resot_pc_path[0]) return VK_NULL_HANDLE;
    if (SDL_GetAtomicInt(&r->pcReady)) return r->pc;
    SDL_LockMutex(r->pcLock);
    if (!SDL_GetAtomicInt(&r->pcReady)) {
        size_t size = 0;
        void *data = SDL_LoadFile(resot_pc_path, &size);
        VkPipelineCacheCreateInfo ci = { .sType = VK_STRUCTURE_TYPE_PIPELINE_CACHE_CREATE_INFO,
            .initialDataSize = data ? size : 0, .pInitialData = data };
        if (r->vkCreatePipelineCache(r->logicalDevice, &ci, NULL, &r->pc) != VK_SUCCESS) {
            ci.initialDataSize = size = 0;
            ci.pInitialData = NULL;
            if (r->vkCreatePipelineCache(r->logicalDevice, &ci, NULL, &r->pc) != VK_SUCCESS)
                r->pc = VK_NULL_HANDLE;
        }
        SDL_free(data);
        SDL_SetAtomicInt(&r->pcReady, 1);
        SDL_Log("RE-SoT pipeline cache: %u bytes loaded from %s, feedback=%u",
                (unsigned)size, resot_pc_path, r->supports.EXT_pipeline_creation_feedback);
    }
    SDL_UnlockMutex(r->pcLock);
    return r->pc;
}

/* Called only after successful creation. A confirmed application cache
 * hit needs no snapshot, even for drivers that reorder serialized data. */
static void SandsCacheCreated(VulkanRenderer *r, VkPipelineCreationFeedbackFlagsEXT flags)
{
    const unsigned hit = VK_PIPELINE_CREATION_FEEDBACK_VALID_BIT_EXT |
                         VK_PIPELINE_CREATION_FEEDBACK_APPLICATION_PIPELINE_CACHE_HIT_BIT_EXT;
    if ((flags & hit) != hit) SDL_SetAtomicInt(&r->pcCheck, 1);
}

/* Feedback is optional and a missing hit bit alone doesn't prove growth.
 * On drivers without feedback also handle same-size changes. Never write
 * an identical blob. Compare in chunks to avoid a second cache-sized copy. */
static bool SandsCacheMatches(const Uint8 *data, size_t size)
{
    Uint8 buf[16384];
    SDL_IOStream *file = SDL_IOFromFile(resot_pc_path, "rb");
    if (!file) return false;
    bool same = SDL_GetIOSize(file) == (Sint64)size;
    while (same && size) {
        size_t n = SDL_min(size, sizeof buf);
        same = SDL_ReadIO(file, buf, n) == n && !SDL_memcmp(data, buf, n);
        data += n;
        size -= n;
    }
    SDL_CloseIO(file);
    return same;
}

__attribute__((visibility("default")))
bool SDLCALL RESOT_SaveVulkanPipelineCache(SDL_GPUDevice *device)
{
    VulkanRenderer *r = (VulkanRenderer *)device->driverData;
    char tmp[1040];
    size_t size = 0;
    void *data = NULL;
    bool ok = true;
    if (!r->pcLock || !SDL_GetAtomicInt(&r->pcReady) || !r->pc) return true;
    SDL_LockMutex(r->pcLock);
    /* Claim before taking the snapshot. Concurrent completions schedule
     * another check. VK_INCOMPLETE and I/O failures are retried. */
    if (SDL_SetAtomicInt(&r->pcCheck, 0)) {
        ok = r->vkGetPipelineCacheData(r->logicalDevice, r->pc, &size, NULL) == VK_SUCCESS && size;
        if (ok) data = SDL_malloc(size);
        ok = data && r->vkGetPipelineCacheData(r->logicalDevice, r->pc, &size, data) == VK_SUCCESS && size;
        if (ok && !SandsCacheMatches(data, size)) {
            SDL_snprintf(tmp, sizeof tmp, "%s.tmp", resot_pc_path);
            ok = SDL_SaveFile(tmp, data, size) && SDL_RenamePath(tmp, resot_pc_path);
        }
        SDL_free(data);
        if (!ok) SDL_SetAtomicInt(&r->pcCheck, 1);
    }
    SDL_UnlockMutex(r->pcLock);
    return ok;
}
