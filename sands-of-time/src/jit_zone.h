/* Room for the GPU driver's temporary memory.
 *
 * The Mali driver takes memory for the vertices of every render pass from one
 * zone of GPU addresses, 1 GiB, made when the device opens. It reserves for the
 * worst case: 8 MiB for a small pass, 80 to 368 MiB for the main picture, while
 * a few megabytes are really used. In a fight two frames filled the zone to the
 * last page. When a new map asked for bigger pieces and small ones lay between
 * them, some passes no longer fitted until others had finished, for as long as
 * the game ran: "mali: Failed to map memory on GPU" some 370 times a second and
 * 28 frames a second instead of 43 (22 December, 3 of about 30 runs).
 *
 * Only pages that are written take memory, so the driver gets 4 GiB of
 * addresses. On map 2201 the GPU held 143 MB with 1 GiB and 154 MB with 4 (a
 * run each; two loads of one map can differ by as much). The kernel takes the
 * request once, before anything is allocated; if it does not like the larger
 * one, the driver's own goes through as before. SANDS_JIT_PAGES=0x30000 (768
 * MiB) brings the failure back every time: 27.7 frames a second in the fight on
 * 3401, 42.1 without it. */
#ifndef SANDS_JIT_ZONE_H
#define SANDS_JIT_ZONE_H
#include <errno.h>
#include <stdint.h>
#include <string.h>

typedef struct {                        /* struct kbase_ioctl_mem_jit_init, UAPI 11.x */
    uint64_t va_pages;
    uint8_t max_allocations, trim_level, group_id, padding[5];
    uint64_t phys_pages;                /* equal to va_pages: no limit of its own */
} SandsJitInit;
#define SANDS_JIT_INIT 0x4018800Eul     /* _IOW(0x80, 14, struct kbase_ioctl_mem_jit_init) */
enum { SANDS_JIT_PAGES = 1 << 20 };     /* of 4 KiB */

typedef int (*SandsIoctl)(int fd, unsigned long request, void *arg);

/* Returns what the driver should see; *used: the pages asked for in the end. */
static inline int sands_jit_zone(SandsIoctl call, int fd, void *arg, uint64_t pages, uint64_t *used)
{
    SandsJitInit own, more;
    memcpy(&own, arg, sizeof own);
    *used = own.va_pages;
    if (pages && own.phys_pages == own.va_pages) {
        more = own;
        more.va_pages = more.phys_pages = pages;
        if (call(fd, SANDS_JIT_INIT, &more) == 0) { *used = pages; return 0; }
    }
    return call(fd, SANDS_JIT_INIT, arg);
}
#endif
