/* compact.h against the wide form it replaces: a narrow vertex, widened by
 * the GPU's rules, is the same sixteen floats of every kind of input. */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include "compact.h"

static float unit[256];
static uint32_t rnd(void)
{
    static uint64_t s = 0x9E3779B97F4A7C15ull;
    s ^= s << 13; s ^= s >> 7; s ^= s << 17;
    return (uint32_t)(s >> 16);
}

/* VK_FORMAT_R32*_SFLOAT and R8G8B8A8_UNORM: missing components are 0, 0, 1. */
static void gpu_fetch(uint32_t out[4], const uint8_t *s, uint32_t kind)
{
    float v[4] = {0, 0, 0, 1};
    if (kind == SANDS_VL_UB4) for (int i = 0; i < 4; i++) v[i] = (float)s[i] / 255.0f;
    else memcpy(v, s, kind * 4);
    memcpy(out, v, 16);
}

static const uint32_t TYPE[] = {[FETCH_COLOR] = 0, [FETCH_FLOAT] = 2, [FETCH_UBYTE] = 4,
                                [FETCH_SHORTN] = 1, [FETCH_SHORT] = 5, [FETCH_PACKED] = 6};

static void one(int packed_payload)
{
    enum { MAX = 700 };
    static uint8_t guest[8][MAX * 64 + 64], wide[MAX * 128], narrow[MAX * 128 + 64], inline_buf[MAX * 128 + 64];
    uint32_t n = 1 + rnd() % 8, nv = 1 + rnd() % (MAX - 1), layout = SANDS_VL_MARK, bytes = 0;
    uint32_t slots = n <= 1 ? 1 : n <= 2 ? 2 : n <= 4 ? 4 : 8;
    FetchPlan plan[8];
    uint16_t uniq[MAX];
    int indexed = !packed_payload && rnd() % 2;
    for (size_t i = 0; i < sizeof guest; i++) guest[i / sizeof guest[0]][i % sizeof guest[0]] = (uint8_t)rnd();
    for (size_t i = 0; i < sizeof inline_buf; i++) inline_buf[i] = (uint8_t)rnd();
    for (uint32_t i = 0; i < nv; i++) uniq[i] = (uint16_t)(rnd() % MAX);
    memset(plan, 0, sizeof plan);
    for (uint32_t a = 0; a < n; a++) {
        FetchPlan *p = plan + a;
        p->kind = packed_payload && rnd() % 8 ? (rnd() % 3 ? FETCH_FLOAT : FETCH_COLOR) : rnd() % 7;
        p->size = 1 + rnd() % 4;
        p->value[0] = 1.5f; p->value[1] = -2; p->value[2] = 0.25f; p->value[3] = 0.5f;
        if (packed_payload && p->kind == FETCH_VALUE) p->kind = FETCH_FLOAT;
        layout |= sands_vl_input(p->kind == FETCH_VALUE ? 2 : TYPE[p->kind], p->size, p->kind != FETCH_VALUE) << (3 * a);
        if (packed_payload) {
            p->base = inline_buf; p->offset = bytes;
            bytes += (sands_attr_bytes(TYPE[p->kind], p->size) + 3) & ~3u;
        } else {
            p->base = guest[a]; p->offset = rnd() % 8; p->stride = 16 + rnd() % 40;
        }
    }
    uint32_t max_ix = nv - 1;
    if (packed_payload) for (uint32_t a = 0; a < n; a++) {
        plan[a].stride = bytes;
        plan[a].limit = (size_t)nv * bytes - (packed_payload == 2 ? rnd() % (3 * bytes) : 0);
    }
    if (indexed) { max_ix = 0; for (uint32_t i = 0; i < nv; i++) if (uniq[i] > max_ix) max_ix = uniq[i]; }
    assert(sands_vl_valid(layout));
    uint32_t pitch = sands_vl_stride(layout);
    memset(narrow, 0xA5, sizeof narrow);
    sands_vfetch_bulk(wide, indexed ? uniq : NULL, nv, max_ix, slots, n, plan, unit);
    sands_vl_bulk(narrow, indexed ? uniq : NULL, nv, max_ix, n, plan, layout);
    for (uint32_t i = 0; i < nv; i++) for (uint32_t a = 0, at = 0; a < n; a++) {
        uint32_t got[4], want[4], kind = sands_vl_kind(layout, a);
        gpu_fetch(got, narrow + (size_t)i * pitch + at, kind);
        memcpy(want, wide + ((size_t)i * slots + a) * 16, 16);
        assert(!memcmp(got, want, 16));
        at += sands_vl_bytes(kind);
    }
    for (uint32_t i = nv * pitch; i < nv * pitch + 64; i++) assert(narrow[i] == 0xA5);
}

int main(void)
{
    for (int i = 0; i < 256; i++) unit[i] = (float)i / 255.0f;
    assert(sands_vl_color(0x44332211u) == 0x44112233u);
    assert(!sands_vl_valid(0) && !sands_vl_valid(64) && !sands_vl_valid(SANDS_VL_MARK));
    assert(!sands_vl_valid(SANDS_VL_MARK | 6) && !sands_vl_valid(SANDS_VL_MARK | SANDS_VL_F3 << 3));
    assert(!sands_vl_valid(SANDS_VL_MARK | SANDS_VL_F3 | SANDS_VL_F3 << 6) && !sands_vl_valid(SANDS_VL_MARK | 1 << 24 | 3));
    assert(sands_vl_valid(SANDS_VL_MARK | SANDS_VL_F3 | SANDS_VL_UB4 << 3 | SANDS_VL_F2 << 6));
    assert(sands_vl_stride(SANDS_VL_MARK | SANDS_VL_F3 | SANDS_VL_UB4 << 3 | SANDS_VL_F2 << 6) == 24);
    assert(sands_vl_stride(64) == 64 && sands_vl_stride(SANDS_VL_MARK | 0x924924u) == 128);
    for (uint32_t at = 0; at < 400; at++) for (uint32_t s = 4; s <= 128; s += 4) {
        uint32_t r = sands_vl_round(at, s);
        assert(r >= at && r - at < s && r % s == 0);
    }
    for (int i = 0; i < 3000; i++) one(i % 3);
    puts("compact vertices: ok");
    return 0;
}
