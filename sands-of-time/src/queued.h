/* The images that queued draws render to or read.
 *
 * Whether a target's waiting clear can wait longer, or a texture can be
 * written over, depends on the draws in the queue, and each such question
 * walked all of them: 500 bytes a draw, up to 900 draws, some thirty times a
 * frame. That was 7 % of the executor in a fight in the library (map 5102).
 *
 * A draw never changes its images once it is queued, and the queue only grows
 * until it is handed over. So each draw is looked at once, when the next
 * question comes, and the answer is in a small table. With more images than it
 * holds the queue is walked as before. */
#ifndef SANDS_QUEUED_H
#define SANDS_QUEUED_H
#include <stdint.h>
#include <string.h>

enum { SANDS_QUEUED_SLOTS = 1024, SANDS_QUEUED_MOST = 640, SANDS_QUEUED_COLOR = 1, SANDS_QUEUED_OTHER = 2 };
typedef struct {
    const void *image[SANDS_QUEUED_SLOTS];
    uint8_t use[SANDS_QUEUED_SLOTS];
    uint16_t taken[SANDS_QUEUED_MOST];
    uint32_t count;                     /* images, at taken[] */
    uint32_t draws;                     /* of the queue, already looked at */
    const void *last[10];               /* of the draw before: most repeat them */
} SandsQueued;

static inline uint32_t sands_queued_slot(const SandsQueued *q, const void *image)
{
    uint32_t i = (uint32_t)(((uint64_t)(uintptr_t)image * 0x9E3779B97F4A7C15ull) >> 54);
    while (q->image[i] && q->image[i] != image) i = (i + 1) % SANDS_QUEUED_SLOTS;
    return i;
}
/* 0: full. Then `count` stays at SANDS_QUEUED_MOST until the next reset. */
static inline int sands_queued_add(SandsQueued *q, const void *image, uint32_t use)
{
    const uint32_t i = sands_queued_slot(q, image);
    if (!q->image[i]) {
        if (q->count == SANDS_QUEUED_MOST) return 0;
        q->image[i] = image;
        q->taken[q->count++] = (uint16_t)i;
    }
    q->use[i] |= (uint8_t)use;
    return 1;
}
static inline uint32_t sands_queued_use(const SandsQueued *q, const void *image)
{
    return image ? q->use[sands_queued_slot(q, image)] : 0;
}
static inline void sands_queued_reset(SandsQueued *q)
{
    for (uint32_t k = 0; k < q->count; k++) { q->image[q->taken[k]] = NULL; q->use[q->taken[k]] = 0; }
    q->count = q->draws = 0;
    memset(q->last, 0, sizeof q->last);
}

/* Place k of a draw: 0 its colour image, 1 its depth image, then what it reads. */
static inline int sands_queued_image(SandsQueued *q, uint32_t k, const void *image)
{
    if (!image || q->last[k] == image) return 1;
    if (!sands_queued_add(q, image, k ? SANDS_QUEUED_OTHER : SANDS_QUEUED_COLOR)) return 0;
    q->last[k] = image;
    return 1;
}
#endif
