/* Test the actual SDL cache implementation with controlled Vulkan feedback
 * and a realistic cache size. Keep real SDL locks, atomics and file I/O. */
#include <SDL3/SDL.h>
#include <vulkan/vulkan.h>
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

typedef struct {
    SDL_Mutex *pcLock;
    SDL_AtomicInt pcReady, pcCheck;
    VkDevice logicalDevice;
    VkPipelineCache pc;
    struct { unsigned EXT_pipeline_creation_feedback; } supports;
    PFN_vkCreatePipelineCache vkCreatePipelineCache;
    PFN_vkGetPipelineCacheData vkGetPipelineCacheData;
} VulkanRenderer;
struct SDL_GPUDevice { VulkanRenderer *driverData; };
#include "../../toolchain/sdl-pipeline-cache.inc"

static VulkanRenderer r;
static Uint8 blob[(8u<<20)+37];
static unsigned snapshots, interrupt_read, concurrent;

static VkResult VKAPI_CALL create_cache(VkDevice dev, const VkPipelineCacheCreateInfo *ci,
                                       const VkAllocationCallbacks *alloc, VkPipelineCache *pc)
{
    (void)dev;
    assert(!alloc && ci->initialDataSize == sizeof blob);
    assert(!memcmp(blob, ci->pInitialData, sizeof blob));
    *pc = (VkPipelineCache)(uintptr_t)1;
    return VK_SUCCESS;
}

static VkResult VKAPI_CALL snapshot(VkDevice dev, VkPipelineCache pc, size_t *size, void *data)
{
    (void)dev;
    assert(pc == r.pc);
    if (!data) {
        ++snapshots;
        *size = sizeof blob;
        return VK_SUCCESS;
    }
    assert(*size == sizeof blob);
    if (interrupt_read) return VK_INCOMPLETE;
    memcpy(data, blob, sizeof blob);
    if (concurrent) SandsCacheCreated(&r, VK_PIPELINE_CREATION_FEEDBACK_VALID_BIT_EXT);
    return VK_SUCCESS;
}

int main(void)
{
    char dir[] = "/tmp/sands-blob-XXXXXX", name[128];
    struct stat old, now;
    assert(mkdtemp(dir));
    snprintf(name, sizeof name, "%s/cache.bin", dir);
    for (unsigned i=0; i<sizeof blob; ++i) blob[i] = (Uint8)(i*137);
    assert(SDL_SaveFile(name, blob, sizeof blob) && !stat(name, &old));
    RESOT_SetVulkanPipelineCachePath(name);
    SDL_GPUDevice dev = {&r};
    r.pcLock = SDL_CreateMutex();
    r.vkCreatePipelineCache = create_cache;
    r.vkGetPipelineCacheData = snapshot;
    assert(r.pcLock && resot_pipeline_cache(&r));
    assert(RESOT_SaveVulkanPipelineCache(&dev) && !snapshots);
    SandsCacheCreated(&r, VK_PIPELINE_CREATION_FEEDBACK_VALID_BIT_EXT |
                          VK_PIPELINE_CREATION_FEEDBACK_APPLICATION_PIPELINE_CACHE_HIT_BIT_EXT);
    assert(RESOT_SaveVulkanPipelineCache(&dev) && !snapshots);
    SandsCacheCreated(&r, 0); /* no feedback */
    assert(RESOT_SaveVulkanPipelineCache(&dev) && snapshots == 1);
    assert(!stat(name, &now) && now.st_ino == old.st_ino);
    blob[sizeof blob-1] ^= 0x80;
    interrupt_read = 1;
    SandsCacheCreated(&r, VK_PIPELINE_CREATION_FEEDBACK_VALID_BIT_EXT);
    assert(!RESOT_SaveVulkanPipelineCache(&dev) && snapshots == 2);
    assert(!stat(name, &now) && now.st_ino == old.st_ino);
    interrupt_read = 0;
    concurrent = 1;
    assert(RESOT_SaveVulkanPipelineCache(&dev) && snapshots == 3);
    assert(!stat(name, &now) && now.st_ino != old.st_ino && SandsCacheMatches(blob, sizeof blob));
    old = now;
    concurrent = 0;
    assert(RESOT_SaveVulkanPipelineCache(&dev) && snapshots == 4);
    assert(RESOT_SaveVulkanPipelineCache(&dev) && snapshots == 4);
    assert(!stat(name, &now) && now.st_ino == old.st_ino);
    SDL_DestroyMutex(r.pcLock);
    assert(!unlink(name) && !rmdir(dir));
    puts("8 MiB cache hits, equal-size changes, incomplete snapshot retry and overlapping publication OK");
}
