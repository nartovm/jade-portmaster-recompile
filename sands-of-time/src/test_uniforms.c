#include <assert.h>
#include <stdio.h>
#include "uniforms.h"
#ifdef SANDS_STAGED
#include "resot_native_translate.h"
#endif

static uint32_t translate(uint32_t *words, unsigned count)
{
    uint32_t prefix = 16;
    for (unsigned i = 0; i < count; ++i) {
        prefix = sands_vs_prefix(prefix, words + 4*i);
        if (words[4*i] & (1u << 26)) break;
    }
#ifdef SANDS_STAGED
    uint32_t actual = 0;
    char *source = sands_translate_vertex("", words, count, 0, &actual);
    assert(source && actual == prefix);
    free(source);
#endif
    return prefix;
}

int main(void)
{
    uint32_t w[] = {1, 142 << 8, 1 | (2 << 16), 1,
                    1 | (1 << 26), 5 << 8, 3, 1,
                    1 | (1 << 25), 191 << 8, 3, 1};
    assert(translate(w, 3) == 96); /* ignores nonconstant muxes and post-END */
    w[2] = 3 | (2 << 16);
    assert(translate(w, 3) == 143 * 16);
    w[2] = 1 | (3 << 16);
    assert(translate(w, 3) == 143 * 16);
    w[2] = 1 | (2 << 16);
    w[3] = 0;
    assert(translate(w, 3) == 143 * 16);
    w[3] = 3;
    w[1] = 191 << 8;
    assert(translate(w, 3) == 3072);
    w[1] = 192 << 8;
    w[5] = 255 << 8;
    assert(translate(w, 3) == 16);
    w[0] |= 1u << 25;
    assert(translate(w, 3) == 3072);
    assert(sands_need_snapshot(0, 7, 7, 3072, 64));
    assert(sands_need_snapshot(1, 7, 8, 3072, 64));
    assert(sands_need_snapshot(1, 7, 7, 64, 3072));
    assert(!sands_need_snapshot(1, 7, 7, 3072, 64));

    uint8_t prev[672] = {0}, next[672] = {0};
    for (unsigned i = 0; i <= 8; ++i)
        assert(sands_ps_bytes(i) == (i >= 5 ? 624 : 672));
    assert(sands_ps_changed(NULL, 0, next, 624));
    assert(sands_ps_changed(prev, 624, next, 672)); /* switching to full */
    for (unsigned i = 0; i < 672; ++i) {
        next[i] = 1;
        assert(!!sands_ps_changed(prev, 672, next, 624) == (i < 624));
        assert(sands_ps_changed(prev, 672, next, 672));
        next[i] = 0;
    }
    puts("VS register bounds, PS prefix and snapshot growth OK");
}
