#include <assert.h>
#include "resot_geometry_cache.h"
static ResotGeometryCache cache;
int main(void)
{
    uint8_t mem[4096] = {0};
    uint16_t idx[513] = {0};
    ResotGeometryKey key = {.indices=513};
    assert(resot_geometry_span(&key, 3, 1077));
    assert(resot_geometry_span(&key, 1000, 100));
    assert(resot_geometry_span(&key, 1600, 1289));
    assert(key.spans == 2);
    ResotGeometryEntry *e = resot_geometry_slot(&cache, &key, idx);
    SandsDrawDigest d = {0};
    assert(resot_geometry_store(&cache, e, &key, idx, mem, &d));
    e->generation = 3;
#define MATCH(g) resot_geometry_match(e, &key, idx, mem, g, &(SandsDrawDigest){0})
    assert(MATCH(3) && !MATCH(4));
    for (unsigned i=0; i<sizeof mem; ++i) {
        mem[i] ^= 128;
        assert(MATCH(3) == (i<3 || (i>=1100 && i<1600) || i>=2889));
        mem[i] ^= 128;
    }
    for (unsigned i=0; i<sizeof idx; ++i) {
        ((uint8_t *)idx)[i] ^= 1;
        assert(!MATCH(3));
        ((uint8_t *)idx)[i] ^= 1;
    }
    d = (SandsDrawDigest){0};
    mem[3]++;
    assert(!resot_geometry_match(e, &key, idx, mem, 3, &d));
    assert(d.indexed && d.ranges && d.vertices != e->vertex_digest);
    assert(resot_geometry_store(&cache, e, &key, idx, mem, &d));
    assert(MATCH(3));
    key.current[0][3]++;
    assert(!MATCH(3));
    resot_geometry_destroy(&cache);
    assert(!cache.bytes);
}
