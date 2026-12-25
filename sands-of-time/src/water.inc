/* Ripples: the two loops of sub_00051C00 over a row of the grid (water.py).
 * The same sums in the same order for every place, so the same bits. */
#ifdef WATER_TEST
#define WATER_AT(va) ((float *)(g_xbox_mem_offset + (uint32_t)(va)))
#else
#define WATER_AT(va) ((float *)sands_hook_ptr((uint32_t)(va)))
#endif
typedef float WaterF __attribute__((vector_size(16), aligned(4), may_alias));
typedef uint32_t WaterU __attribute__((vector_size(16), aligned(4), may_alias));
#define WATER4(p) (*(WaterF *)(p))

/* a, next, last: the sums of this row, the one after, the one before; h, under,
 * over: the heights of the same rows; n places; most: where the largest sum is. */
void sands_water_slopes(uint32_t a_, uint32_t next_, uint32_t last_, uint32_t h_, uint32_t under_, uint32_t over_, uint32_t n, uint32_t most_)
{
    float *a = WATER_AT(a_), *next = WATER_AT(next_), *last = WATER_AT(last_), *most = WATER_AT(most_);
    const float *h = WATER_AT(h_), *under = WATER_AT(under_), *over = WATER_AT(over_);
    const float before = *most;
    WaterF top = {before, before, before, before};
    float peak;
    uint32_t i = 0;
    while (i < n) {
        if (i && n - i >= 4) {
            const WaterF here = WATER4(h + i), right = WATER4(h + i + 1) - here, down = WATER4(under + i) - here;
            const WaterF aslant = WATER4(under + i + 1) - here, up = WATER4(over + i + 1) - here, none = {0, 0, 0, 0};
            WaterF sum = WATER4(a + i) - __builtin_shufflevector(none, right, 0, 4, 5, 6), size;
            WaterU larger;
            sum = sum + right; sum = sum + down; sum = sum + aslant; sum = sum + up;
            WATER4(a + i) = sum;
            a[i + 4] = a[i + 4] - right[3];
            WATER4(next + i) = __builtin_shufflevector((WaterF){next[i], 0, 0, 0}, none - aslant, 0, 4, 5, 6) - down;
            next[i + 4] = 0.0f - aslant[3];
            WATER4(last + i + 1) = WATER4(last + i + 1) - up;
            size = (WaterF)((WaterU)sum & 0x7FFFFFFFu);
            larger = (WaterU)(size > top);
            top = (WaterF)(((WaterU)size & larger) | ((WaterU)top & ~larger));
            i += 4;
        } else {
            const float here = h[i], right = h[i + 1] - here, down = under[i] - here, aslant = under[i + 1] - here, up = over[i + 1] - here;
            float sum = a[i] + right, size;
            a[i + 1] = a[i + 1] - right;
            sum = sum + down; next[i] = next[i] - down;
            sum = sum + aslant; next[i + 1] = 0.0f - aslant;
            sum = sum + up; a[i] = sum; last[i + 1] = last[i + 1] - up;
            size = __builtin_fabsf(sum);
            if (i && size > top[0]) top[0] = size;
            i++;
        }
    }
    peak = top[0];
    for (i = 1; i < 4; i++) if (top[i] > peak) peak = top[i];
    if (peak > before) *most = peak;
}

/* The sums push the speeds, the speeds the heights; both then fade. */
void sands_water_moves(uint32_t sums, uint32_t speeds, uint32_t heights, uint32_t n, float step, float fade, float sink, int sinks)
{
    const float *a = WATER_AT(sums);
    float *v = WATER_AT(speeds), *h = WATER_AT(heights);
    uint32_t i = 0;
    for (; i + 4 <= n; i += 4) {
        const WaterF speed = WATER4(a + i) * step + WATER4(v + i);
        WaterF height = speed * step + WATER4(h + i);
        if (sinks) height = sink * height;
        WATER4(v + i) = fade * speed;
        WATER4(h + i) = height;
    }
    for (; i < n; i++) {
        const float speed = a[i] * step + v[i];
        float height = speed * step + h[i];
        if (sinks) height = sink * height;
        v[i] = fade * speed;
        h[i] = height;
    }
}
