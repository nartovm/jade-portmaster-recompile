/* The depth offset in the pipeline key's `depth` (depth_offset.py). */
#ifndef SANDS_DEPTH_OFFSET_H
#define SANDS_DEPTH_OFFSET_H
#include <math.h>
#include <stdint.h>

static inline int sands_offset_clamp(float v)
{
    return !(v > -2048.0f) ? -2048 : v > 2047.0f ? 2047 : (int)lrintf(v);
}

/* `steps` in the smallest step of the depth buffer, `slope` times the slope. */
static inline uint32_t sands_offset_pack(float slope, float steps)
{
    if (slope != slope || steps != steps) return 0;
    return (uint32_t)(sands_offset_clamp(steps) & 0xFFF) << 8 | (uint32_t)(sands_offset_clamp(slope * 64.0f) & 0xFFF) << 20;
}

static inline void sands_offset_unpack(uint32_t depth, float *slope, float *steps)
{
    *slope = (float)((int32_t)depth >> 20) / 64.0f;
    *steps = (float)((int32_t)(depth << 12) >> 20);
}
#endif
