/* The depth offset survives the pipeline key (depth_offset.h). */
#include <assert.h>
#include <stdio.h>
#include "depth_offset.h"

int main(void)
{
    static const float slopes[] = {0, -1.125f, 1, -2, 0.5f, 31.5f, -32}, steps[] = {0, -20, 20, 1, -1, 2047, -2048};
    for (unsigned a = 0; a < sizeof slopes / 4; a++)
        for (unsigned b = 0; b < sizeof steps / 4; b++) {
            float s, n;
            uint32_t k = sands_offset_pack(slopes[a], steps[b]);
            assert(!(k & 0xFF));                       /* the test and the image keep their bits */
            sands_offset_unpack(k | 3, &s, &n);
            assert(s == slopes[a] && n == steps[b]);
            assert((k == 0) == (!slopes[a] && !steps[b]));
        }
    float s, n;
    sands_offset_unpack(sands_offset_pack(-1e9f, 1e9f), &s, &n);
    assert(s == -32 && n == 2047);
    assert(!sands_offset_pack(NAN, 1));
    puts("depth offset: the title's numbers come back from the key");
}
