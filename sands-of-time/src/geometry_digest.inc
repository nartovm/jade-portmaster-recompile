/* The executor owns this scratch for ONE draw. The title can overwrite the
 * same address between draws, even before the next present. Borrowed ranges
 * must remain valid until the last lookup or an explicit invalidation. */
#include "resident.h"
typedef struct {
    const void *ranges;
    uint32_t count;
    uint64_t vertices, indices;
    int indexed;
} SandsDrawDigest;

static inline uint64_t sands_validate_ranges(SandsDrawDigest *d, const uint8_t *mem,
                                              const void *ranges, uint32_t n)
{
    if (!d->ranges || d->count != n || memcmp(d->ranges, ranges, n * 8u)) {
        d->vertices = sands_span_digest(mem, (const uint32_t (*)[2])ranges, n);
        d->ranges = ranges;
        d->count = n;
    }
    return d->vertices;
}

static inline void sands_geometry_digest(SandsDrawDigest *d, const ResotGeometryKey *key,
                                         const uint16_t *idx, const uint8_t *mem)
{
    sands_validate_ranges(d, mem, key->span, key->spans);
    if (!d->indexed) {
        d->indices = sands_digest(0x243f6a8885a308d3ull, (const uint8_t *)idx, key->indices * 2u);
        d->indexed = 1;
    }
}

static inline int resot_geometry_match(const ResotGeometryEntry *e, const ResotGeometryKey *key,
                                      const uint16_t *idx, const uint8_t *mem, uint32_t generation,
                                      SandsDrawDigest *d)
{
    if (!e->bytes || e->generation != generation || memcmp(&e->key, key, sizeof *key)) return 0;
    sands_geometry_digest(d, key, idx, mem);
    return d->indices == e->index_digest && d->vertices == e->vertex_digest;
}

static inline int resot_geometry_store(ResotGeometryCache *cache, ResotGeometryEntry *e,
                                      const ResotGeometryKey *key, const uint16_t *idx,
                                      const uint8_t *mem, SandsDrawDigest *d)
{
    uint32_t bytes = resot_geometry_source_bytes(key);
    if (!bytes || cache->bytes - e->bytes + bytes > RESOT_GEOMETRY_BYTES) return 0;
    sands_geometry_digest(d, key, idx, mem);
    cache->bytes = cache->bytes - e->bytes + bytes; /* logical source footprint */
    e->bytes = bytes;
    e->key = *key;
    e->index_digest = d->indices;
    e->vertex_digest = d->vertices;
    return 1;
}

static inline void resot_geometry_destroy(ResotGeometryCache *cache)
{
    memset(cache, 0, sizeof *cache);
}
