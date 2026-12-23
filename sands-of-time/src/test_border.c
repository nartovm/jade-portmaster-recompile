/* The sampler's border against guest_border's arithmetic, on one axis: a
 * bilinear tap at u of a row of n texels whose neighbours are the border. */
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include "border.h"

static float clamp01(float x) { return x < 0 ? 0 : x > 1 ? 1 : x; }
static float edge(const float *row, int n, int i) { return row[i < 0 ? 0 : i >= n ? n - 1 : i]; }
static float bordered(const float *row, int n, int i, float border) { return i < 0 || i >= n ? border : row[i]; }

int main(void)
{
    static const float row[8] = {.2f, .9f, .1f, .5f, .7f, .3f, 1.f, .4f};
    float worst = 0;
    for (int n = 2; n <= 8; n *= 2) for (int k = -400; k <= 1400; k++) {
        float u = k / 1000.f, x = u * n - .5f, border = 1;
        int i = (int)floorf(x);
        float f = x - i;
        float hand = edge(row, n, i) * (1 - f) + edge(row, n, i + 1) * f;
        float w = clamp01(fminf(u * n + .5f, (1 - u) * n + .5f));
        hand = border + (hand - border) * w;
        float sampler = bordered(row, n, i, border) * (1 - f) + bordered(row, n, i + 1, border) * f;
        worst = fmaxf(worst, fabsf(hand - sampler));
    }
    assert(worst < 1e-5f);

    assert(sands_border_kind(0xFFFFFFFFu, 0) == 3 && sands_border_kind(0xFFFFFFFFu, 1) == 3);
    assert(sands_border_kind(0xFF000000u, 1) == 2);
    assert(sands_border_kind(0, 0) == 1 && !sands_border_kind(0, 1));
    assert(!sands_border_kind(0xFF808080u, 0) && !sands_border_kind(0x00FFFFFFu, 0));
    /* VK_BORDER_COLOR_FLOAT_TRANSPARENT_BLACK 0, _OPAQUE_BLACK 2, _OPAQUE_WHITE 4 */
    assert(sands_border_property(3, 1, 1) == (3 | 4 << 2));
    assert(sands_border_property(2, 0, 1) == (2 | 2 << 2));
    assert(sands_border_property(1, 1, 0) == 1);
    assert(!sands_border_property(0, 1, 1));
    printf("borders: largest difference %.1e\n", worst);
}
