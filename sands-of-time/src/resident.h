#ifndef SANDS_RESIDENT_H
#define SANDS_RESIDENT_H

// rePOP keeps a copy of every vertex span a resident draw was built from and
// compares it with guest memory before each reuse: about 9 MiB a frame on the
// first street, read twice (copy and guest). A 64-bit digest needs the guest
// bytes only. Two interleaved CRC32C lanes. The digest covers each span's
// offset and length as well, so moving data between spans also differs.

#include <stddef.h>
#include <stdint.h>
#include <string.h>

#if defined(__aarch64__)
#include <arm_acle.h>
#include <sys/auxv.h>
#ifndef HWCAP_CRC32
#define HWCAP_CRC32 (1 << 7)
#endif
#define SANDS_CRC __attribute__((target("crc")))

/* Advance a lane by 256 zero bytes to concatenate two 512-byte
 * interleaved halves. T is one CRC32C zero byte. The lookup is T^253
 * applied to a byte (basis below from 253*8 reflected shifts with
 * polynomial 0x82f63b78). The next byte of x needs one less shift.
 * This reproduces the original two CRCs exactly, including their seeds. */
SANDS_CRC static inline uint32_t sands_crc_advance(uint32_t x)
{
#define SANDS_ONE(v) (v)
#define SANDS_1(v) SANDS_ONE(v), SANDS_ONE((v) ^ 0x25BBF5DBu)
#define SANDS_2(v) SANDS_1(v), SANDS_1((v) ^ 0x4B77EBB6u)
#define SANDS_3(v) SANDS_2(v), SANDS_2((v) ^ 0x96EFD76Cu)
#define SANDS_4(v) SANDS_3(v), SANDS_3((v) ^ 0x2833D829u)
#define SANDS_5(v) SANDS_4(v), SANDS_4((v) ^ 0x5067B052u)
#define SANDS_6(v) SANDS_5(v), SANDS_5((v) ^ 0xA0CF60A4u)
#define SANDS_7(v) SANDS_6(v), SANDS_6((v) ^ 0x4472B7B9u)
#define SANDS_8(v) SANDS_7(v), SANDS_7((v) ^ 0x88E56F72u)
    static const uint32_t shift[256] = { SANDS_8(0u) };
#undef SANDS_ONE
#undef SANDS_1
#undef SANDS_2
#undef SANDS_3
#undef SANDS_4
#undef SANDS_5
#undef SANDS_6
#undef SANDS_7
#undef SANDS_8
    uint32_t v = shift[x & 255];
    v = __crc32cb(v, 0) ^ shift[(x >> 8) & 255];
    v = __crc32cb(v, 0) ^ shift[(x >> 16) & 255];
    return __crc32cb(v, 0) ^ shift[x >> 24];
}

SANDS_CRC static inline uint64_t sands_digest_crc(uint64_t seed, const uint8_t *p, size_t n)
{
    uint32_t c0 = (uint32_t)seed, c1 = (uint32_t)(seed >> 32);
    uint64_t a, b;
    for (; n >= 1024; p += 1024, n -= 1024) {
        uint32_t c2 = 0, c3 = 0;
        for (unsigned j = 0; j < 512; j += 64) {
            __builtin_prefetch(p + j + 128, 0, 0);
            __builtin_prefetch(p + j + 640, 0, 0);
            for (unsigned k = j; k < j + 64; k += 16) {
                uint64_t d, e;
                memcpy(&a, p + k, 8);
                memcpy(&b, p + k + 8, 8);
                memcpy(&d, p + k + 512, 8);
                memcpy(&e, p + k + 520, 8);
                c0 = __crc32cd(c0, a);
                c1 = __crc32cd(c1, b);
                c2 = __crc32cd(c2, d);
                c3 = __crc32cd(c3, e);
            }
        }
        c0 = sands_crc_advance(c0) ^ c2;
        c1 = sands_crc_advance(c1) ^ c3;
    }
    for (; n >= 64; p += 64, n -= 64) {
        /* Streaming prefetch (locality 0) keeps 9 MiB/frame of vertex scans
         * from evicting the game thread's hot lines in RK3326's 256 KiB L2. */
        __builtin_prefetch(p + 192, 0, 0);
        for (int k = 0; k < 64; k += 16) {
            memcpy(&a, p + k, 8);
            memcpy(&b, p + k + 8, 8);
            c0 = __crc32cd(c0, a);
            c1 = __crc32cd(c1, b);
        }
    }
    for (; n >= 16; p += 16, n -= 16) {
        memcpy(&a, p, 8);
        memcpy(&b, p + 8, 8);
        c0 = __crc32cd(c0, a);
        c1 = __crc32cd(c1, b);
    }
    for (; n; p++, n--) {
        c0 = __crc32cb(c0, *p);
    }
    return ((uint64_t)c0 << 32) | c1;
}

SANDS_CRC static inline void sands_sample_crc(uint32_t c[4], const uint32_t *w, uint32_t n,
                                               uint32_t step, uint32_t *at)
{
    uint32_t i = 0;
    if (n >= 3u * step + 1u) {
        for (; i < n - 3u * step; i += 4u * step) {
            // The samples are usually a cache line or more apart, so each is
            // a miss that stalls the in-order Cortex-A35. Ask for the next
            // eight early: about half the time on the console (17 December,
            // 120 textures of 64 KiB-1 MiB, cold cache: 4.7 ms against 9.0).
            // A prefetch past the end does not fault and changes no result.
            __builtin_prefetch(w + i + 8u * step);
            __builtin_prefetch(w + i + 9u * step);
            __builtin_prefetch(w + i + 10u * step);
            __builtin_prefetch(w + i + 11u * step);
            c[0] = __crc32cw(c[0], w[i]);
            c[1] = __crc32cw(c[1], w[i + step]);
            c[2] = __crc32cw(c[2], w[i + 2u * step]);
            c[3] = __crc32cw(c[3], w[i + 3u * step]);
        }
    }
    for (; i < n; i += step) c[0] = __crc32cw(c[0], w[i]);
    *at = i;
}
#endif

// Used where the CPU has no CRC instructions. Slower, not used on RK3326.
static inline uint64_t sands_digest_soft(uint64_t h, const uint8_t *p, size_t n)
{
    uint64_t w;
    for (; n >= 8; p += 8, n -= 8) {
        memcpy(&w, p, 8);
        h = (h ^ w) * 0x9E3779B97F4A7C15ull;
        h ^= h >> 29;
    }
    for (; n; p++, n--) h = (h ^ *p) * 0x100000001B3ull;
    return h ^ (h >> 32);
}

static inline uint64_t sands_digest(uint64_t seed, const uint8_t *p, size_t n)
{
#if defined(__aarch64__)
    static __thread int crc = -1;
    if (crc < 0) crc = (getauxval(AT_HWCAP) & HWCAP_CRC32) != 0;
    if (crc) return sands_digest_crc(seed, p, n);
#endif
    return sands_digest_soft(seed, p, n);
}

// Every step-th word below n, the words rePOP's texture hash samples, as a
// 32-bit value for change detection. Four CRC chains instead of one serial
// FNV multiply chain. A change confined to one chain always shows.
static inline uint32_t sands_sample_digest(const uint32_t *w, uint32_t n, uint32_t step)
{
    uint32_t i = 0;
#if defined(__aarch64__)
    static __thread int crc = -1;
    if (crc < 0) crc = (getauxval(AT_HWCAP) & HWCAP_CRC32) != 0;
    if (crc) {
        uint32_t c[4] = {0x9E3779B9u, 0x7F4A7C15u, 0x85EBCA6Bu, 0xC2B2AE35u};
        sands_sample_crc(c, w, n, step, &i);
        return c[0] ^ (c[1] << 8 | c[1] >> 24) ^ (c[2] << 16 | c[2] >> 16) ^ (c[3] << 24 | c[3] >> 8);
    }
#endif
    {
        uint32_t h = 2166136261u;
        for (; i < n; i += step) h = (h ^ w[i]) * 16777619u;
        return h;
    }
}

// The spans of one draw in key order. mem is the host address of guest 0.
static inline uint64_t sands_span_digest(const uint8_t *mem, const uint32_t (*span)[2], uint32_t spans)
{
    uint64_t h = 0x243F6A8885A308D3ull;
    for (uint32_t i = 0; i < spans; i++) {
        h = sands_digest(h ^ ((uint64_t)span[i][0] << 32 | span[i][1]), mem + span[i][0], span[i][1]);
        h = (h ^ (h >> 31)) * 0xBF58476D1CE4E5B9ull;
    }
    return h;
}

// A previously stable mesh can change anywhere, including in another stream.
// The stored record contains a digest, a range count and offset/size pairs.
static inline int sands_resident_matches(const uint8_t *mem, const uint8_t *record)
{
    uint64_t digest;
    uint32_t count;
    memcpy(&digest, record, sizeof digest);
    memcpy(&count, record + 8, sizeof count);
    return digest == sands_span_digest(mem, (const uint32_t (*)[2])(record + 12), count);
}

// A resident draw's index list never changes while its record lives, so the
// vertices it can read are known when it is stored. Within one span of
// vertex data (attributes sharing one stride), keep only the byte ranges of
// referenced vertices, as runs, joining runs less than 256 bytes apart.
// Returns 0 when that saves too little or the span has no single stride:
// the caller then keeps the whole span, as before.
typedef struct { uint32_t offset, bytes; } SandsRange;
enum { SANDS_MAX_RANGES = 256 };

static inline unsigned sands_runs(SandsRange *out, unsigned cap, const uint16_t *idx, uint32_t n,
                                  uint32_t lo, uint32_t hi, uint32_t span_offset, uint32_t span_bytes,
                           uint32_t stride)
{
    static uint8_t used[65536];
    uint32_t verts, extent, v, total = 0;
    unsigned count = 0;
    if (!stride || !cap || hi < lo || hi - lo >= 65536u ||
        (uint64_t)(hi - lo) * stride >= span_bytes)
        return 0;
    verts = hi - lo + 1;
    extent = span_bytes - (hi - lo) * stride;   // bytes of one vertex in the span
    if (extent > stride) return 0;
    memset(used, 0, verts);
    for (uint32_t i = 0; i < n; i++) {
        if (idx[i] < lo || idx[i] > hi) return 0;
        used[idx[i] - lo] = 1;
    }
    for (v = 0; v < verts;) {
        uint32_t first, last;
        while (v < verts && !used[v]) v++;
        if (v == verts) break;
        first = v;
        while (v < verts && used[v]) v++;
        last = v - 1;
        if (count && (uint64_t)(first * stride) - (out[count - 1].offset - span_offset) -
                         out[count - 1].bytes < 256) {
            uint32_t end = span_offset + last * stride + extent;
            total -= out[count - 1].bytes;
            out[count - 1].bytes = end - out[count - 1].offset;
            total += out[count - 1].bytes;
            continue;
        }
        if (count == cap) return 0;
        out[count].offset = span_offset + first * stride;
        out[count].bytes = (last - first) * stride + extent;
        total += out[count].bytes;
        count++;
    }
    if (!count || total >= span_bytes - span_bytes / 8) return 0;
    return count;
}

// The stride shared by every array attribute inside the span, else 0.
// attributes: as in ResotGeometryKey, {input, offset, type, size, stride}.
static inline uint32_t sands_span_stride(const uint32_t (*attributes)[5], uint32_t inputs, uint32_t lo,
                                  uint32_t span_offset, uint32_t span_bytes)
{
    uint32_t stride = 0;
    for (uint32_t i = 0; i < inputs; i++) {
        uint64_t first;
        const uint32_t *a = attributes[i];
        if (!a[1] || !a[4] || !a[3]) continue;   // a current value, not an array
        first = (uint64_t)a[1] + (uint64_t)lo * a[4];
        if (first < span_offset || first >= (uint64_t)span_offset + span_bytes) continue;
        if (stride && stride != a[4]) return 0;
        stride = a[4];
    }
    return stride;
}

#endif
