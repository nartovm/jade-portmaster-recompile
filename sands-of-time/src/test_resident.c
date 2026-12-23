#include <assert.h>
#include <stdio.h>
#include "resident.h"

static uint64_t one(const uint8_t *mem, uint32_t offset, uint32_t bytes)
{
    const uint32_t span[1][2] = {{offset, bytes}};
    return sands_span_digest(mem, span, 1);
}

#if defined(__aarch64__)
/* The original two-chain digest, independent of the four-chain fold. */
SANDS_CRC static uint64_t reference(uint64_t seed, const uint8_t *p, size_t n)
{
    uint32_t a = (uint32_t)seed, b = seed >> 32;
    while (n >= 16) {
        uint64_t lo, hi;
        memcpy(&lo, p, 8);
        memcpy(&hi, p + 8, 8);
        a = __crc32cd(a, lo);
        b = __crc32cd(b, hi);
        n -= 16;
        p += 16;
    }
    while (n--) a = __crc32cb(a, *p++);
    return ((uint64_t)a << 32) | b;
}
#endif

int main(void)
{
    static uint8_t mem[4096];
    for (unsigned i = 0; i < sizeof mem; i++) mem[i] = (uint8_t)(i * 37 + 11);

#if defined(__aarch64__)
    if (getauxval(AT_HWCAP) & HWCAP_CRC32) {
        uint64_t seed = 0x53c6e7c892bde031ull;
        for (unsigned n = 0; n <= sizeof mem; ++n) {
            const uint8_t *p = mem + sizeof mem - n;
            seed = seed * 6364136223846793005ull + 1;
            assert(sands_digest(seed, p, n) == reference(seed, p, n));
        }
        uint64_t base = one(mem, 0, sizeof mem);
        for (unsigned j = 0; j < sizeof mem; ++j) {
            mem[j] ^= 0x80;
            assert(one(mem, 0, sizeof mem) != base);
            mem[j] ^= 0x80;
        }
        puts("Four-lane CRC identical to original at lengths 0..4096");
    }
#endif
    // Any single changed byte or bit, in the 16-byte body and in the tail.
    for (uint32_t n = 1; n <= 100; n++) {
        uint64_t base = one(mem, 64, n);
        assert(base == one(mem, 64, n));
        for (uint32_t at = 0; at < n; at++) {
            for (unsigned bit = 0; bit < 8; bit++) {
                mem[64 + at] ^= (uint8_t)(1u << bit);
                assert(one(mem, 64, n) != base);
                mem[64 + at] ^= (uint8_t)(1u << bit);
            }
        }
        assert(one(mem, 64, n) == base);
    }

    // Same bytes elsewhere, or a different length, are other geometry.
    memcpy(mem + 1024, mem + 64, 256);
    assert(one(mem, 64, 256) != one(mem, 1024, 256));
    assert(one(mem, 64, 256) != one(mem, 64, 255));

    // Swapping two equal-length spans' contents changes the digest.
    const uint32_t spans[2][2] = {{128, 32}, {512, 32}};
    uint64_t before = sands_span_digest(mem, spans, 2);
    uint8_t tmp[32];
    memcpy(tmp, mem + 128, 32);
    memcpy(mem + 128, mem + 512, 32);
    memcpy(mem + 512, tmp, 32);
    assert(sands_span_digest(mem, spans, 2) != before);
    // Warm up the same cached draw, then modify a non-sampled position or UV.
    {
        const uint32_t ranges[2][2] = {{256, 256}, {1024, 256}};
        uint32_t record[7] = {0, 0, 2};
        uint64_t digest = sands_span_digest(mem, ranges, 2);
        memcpy(record, &digest, 8);
        memcpy(record + 3, ranges, sizeof ranges);
        for (int i = 0; i < 10; ++i)
            assert(sands_resident_matches(mem, (uint8_t *)record));
        for (int i = 0; i < 2; ++i) {
            mem[ranges[i][0] + 36] ^= 0x80;
            assert(!sands_resident_matches(mem, (uint8_t *)record));
            mem[ranges[i][0] + 36] ^= 0x80;
        }
    }
    // An empty span list still has a fixed digest.
    assert(sands_span_digest(mem, spans, 0) == sands_span_digest(mem + 1, spans, 0));
    // Texture sampling: every sampled word counts, other words do not.
    {
        static uint32_t w[4096];
        for (unsigned i = 0; i < 4096; i++) w[i] = i * 2654435761u;
        for (uint32_t n = 1; n <= 700; n += 37) {
            for (uint32_t step = 1; step <= 9; step += 4) {
                uint32_t base = sands_sample_digest(w, n, step);
                assert(base == sands_sample_digest(w, n, step));
                for (uint32_t i = 0; i < n; i++) {
                    w[i] ^= 0x80u;
                    if (i % step == 0) assert(sands_sample_digest(w, n, step) != base);
                    else assert(sands_sample_digest(w, n, step) == base);
                    w[i] ^= 0x80u;
                }
            }
        }
        assert(sands_sample_digest(w, 0, 1) == sands_sample_digest(w + 1, 0, 1));
    }
    // Referenced-vertex runs cover every byte a referenced vertex can be read
    // from, stay inside the span, and give up when they would save little.
    {
        static uint16_t idx[4000];
        uint32_t seed = 12345;
        for (unsigned trial = 0; trial < 300; trial++) {
            uint32_t lo = trial % 7, verts = 50 + trial * 13 % 3000, hi = lo + verts - 1;
            uint32_t stride = 8 + (trial % 5) * 4, extent = 4 + trial % (stride - 3);
            uint32_t span_offset = 1000 + trial, span_bytes = (hi - lo) * stride + extent;
            uint32_t n = 1 + trial * 7 % 4000;
            SandsRange r[SANDS_MAX_RANGES];
            unsigned count;
            for (uint32_t i = 0; i < n; i++) {
                seed = seed * 1103515245u + 12345u;
                // clustered indices, as meshes use them
                uint32_t v = (seed >> 8) % (verts / 4 + 1) + ((seed >> 20) % 4) * (verts / 4);
                idx[i] = (uint16_t)(lo + (v < verts ? v : verts - 1));
            }
            idx[0] = (uint16_t)lo; idx[n > 1 ? n - 1 : 0] = (uint16_t)hi;
            count = sands_runs(r, SANDS_MAX_RANGES, idx, n, lo, hi, span_offset, span_bytes, stride);
            if (!count) continue;
            uint32_t total = 0;
            for (unsigned k = 0; k < count; k++) {
                assert(r[k].offset >= span_offset && r[k].offset + r[k].bytes <= span_offset + span_bytes);
                if (k) assert(r[k].offset >= r[k - 1].offset + r[k - 1].bytes);
                total += r[k].bytes;
            }
            assert(total < span_bytes);
            for (uint32_t i = 0; i < n; i++) {
                uint32_t a = span_offset + (idx[i] - lo) * stride, covered = 0;
                for (unsigned k = 0; k < count; k++)
                    if (a >= r[k].offset && a + extent <= r[k].offset + r[k].bytes) covered = 1;
                assert(covered);
            }
        }
        // Every vertex used: nothing to save.
        for (unsigned i = 0; i < 100; i++) idx[i] = (uint16_t)i;
        SandsRange all[SANDS_MAX_RANGES];
        assert(sands_runs(all, SANDS_MAX_RANGES, idx, 100, 0, 99, 0, 99 * 16 + 12, 16) == 0);
        // An index outside lo..hi refuses.
        idx[0] = 200;
        assert(sands_runs((SandsRange[4]){{0, 0}}, 4, idx, 100, 0, 99, 0, 99 * 16 + 12, 16) == 0);
        // Stride: shared by the attributes inside the span only.
        const uint32_t attrs[3][5] = {{0, 0x1000, 2, 3, 24}, {1, 0x100C, 2, 2, 24}, {2, 0x9000, 2, 4, 16}};
        assert(sands_span_stride(attrs, 3, 2, 0x1000 + 48, 1000) == 24);
        assert(sands_span_stride(attrs, 3, 2, 0x9000 + 32, 1000) == 16);
        const uint32_t mixed[2][5] = {{0, 0x1000, 2, 3, 24}, {1, 0x1004, 2, 2, 16}};
        assert(sands_span_stride(mixed, 2, 0, 0x1000, 1000) == 0);
    }
#if defined(__aarch64__)
    printf("CRC instructions: %s\n", (getauxval(AT_HWCAP) & HWCAP_CRC32) ? "yes" : "no");
#endif
    return 0;
}
