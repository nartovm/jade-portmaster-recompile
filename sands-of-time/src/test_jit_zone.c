/* jit_zone.h: the larger request, and the driver's own when the kernel refuses. */
#include <stdio.h>
#include "jit_zone.h"
static uint64_t asked[4], limit;
static int calls;
static int kernel(int fd, unsigned long request, void *arg)
{
    SandsJitInit *a = arg;
    if (fd != 7 || request != SANDS_JIT_INIT || a->max_allocations != 255 || a->phys_pages > a->va_pages) return errno = EINVAL, -1;
    asked[calls++] = a->va_pages;
    return a->va_pages > limit ? (errno = ENOMEM, -1) : 0;
}
int main(void)
{
    SandsJitInit a = {.va_pages = 1 << 18, .max_allocations = 255, .phys_pages = 1 << 18};
    uint64_t used;
    int bad = sizeof a != 24;
    limit = 1ull << 26;
    bad |= sands_jit_zone(kernel, 7, &a, SANDS_JIT_PAGES, &used) || calls != 1 || used != SANDS_JIT_PAGES || a.va_pages != 1 << 18;
    calls = 0; limit = 1 << 18;                                  /* the larger one is refused */
    bad |= sands_jit_zone(kernel, 7, &a, SANDS_JIT_PAGES, &used) || calls != 2 || used != 1 << 18 || asked[1] != 1 << 18;
    calls = 0; limit = 0;                                        /* both are */
    bad |= sands_jit_zone(kernel, 7, &a, SANDS_JIT_PAGES, &used) != -1 || calls != 2 || errno != ENOMEM;
    calls = 0; limit = 1ull << 26; a.phys_pages = 1000;          /* a driver with a limit of its own keeps it */
    bad |= sands_jit_zone(kernel, 7, &a, SANDS_JIT_PAGES, &used) || calls != 1 || used != 1 << 18;
    puts(bad ? "FAILED" : "jit zone: ok");
    return bad;
}
