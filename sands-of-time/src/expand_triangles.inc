/* The title's four loops that turn an indexed mesh into a flat list of
 * 36-byte vertices (position, normal, colour, texture coordinates):
 * sub_000D1190, _000D1360, _000D1530 and _000D1700. The lift reads the
 * mesh's six pointers again for each vertex, from the guest's stack. Here
 * they are read once for a run of triangles. A triangle is 16 bytes: three
 * vertex indices, then three texture coordinate indices.
 *
 * ctx, on the guest's stack: positions, normals or 0, texture coordinates,
 * colours or 0, colour XOR mask, last colour, next texture coordinate.
 * cx and dx (the guest's ecx, edx) leave as the lift's last vertex left them. */
#ifndef SANDS_EXPAND_TRIANGLES
#define SANDS_EXPAND_TRIANGLES
#include <string.h>
enum { SANDS_UV_INDEXED, SANDS_UV_SHARED, SANDS_UV_NONE, SANDS_UV_NEXT };

static inline __attribute__((always_inline))
void sands_expand_run(uint8_t *restrict base, uint32_t ctx_at, uint32_t tri_at, uint32_t out_at,
                      uint32_t n, uint32_t *cx, uint32_t *dx, int uvs, int normals, int colors)
{
    uint32_t ctx[7];
    memcpy(ctx, base + ctx_at, uvs == SANDS_UV_NEXT ? 28 : 24);
    const uint8_t *restrict pos = base + ctx[0], *restrict nor = base + ctx[1];
    const uint8_t *restrict uv = base + ctx[2], *restrict col = base + ctx[3];
    const uint16_t *restrict tri = (const uint16_t *)(base + tri_at);
    uint8_t *restrict out = base + out_at;
    uint32_t alpha = 0, last = ctx[5], c = uvs == SANDS_UV_NEXT ? 0xFF808080u : ctx[5];
    uint64_t t = 0;
    if (colors) memcpy(&alpha, base + 0x441864u, 4);
    if (uvs == SANDS_UV_NEXT) uv += (uint64_t)ctx[6] * 8;
    do {
        /* The mesh is rarely in the cache. Three triangles ahead ask for the
         * vertex that a strip adds; its neighbours are on the same lines. */
        if (n > 3) {
            uint64_t i = tri[3 * 8 + 2];
            __builtin_prefetch(pos + i * 12);
            if (normals) __builtin_prefetch(nor + i * 12);
            if (colors) __builtin_prefetch(col + i * 4);
            if (uvs == SANDS_UV_INDEXED) __builtin_prefetch(uv + (uint64_t)tri[3 * 8 + 5] * 8);
            else if (uvs == SANDS_UV_SHARED) __builtin_prefetch(uv + i * 8);
        }
#pragma clang loop unroll(full)
        for (int v = 0; v < 3; ++v) {
            uint64_t i = tri[v], p0, n0;
            uint32_t p1, n1;
            memcpy(&p0, pos + i * 12, 8);
            memcpy(&p1, pos + i * 12 + 8, 4);
            memcpy(out, &p0, 8);
            memcpy(out + 8, &p1, 4);
            if (normals) {
                memcpy(&n0, nor + i * 12, 8);
                memcpy(&n1, nor + i * 12 + 8, 4);
                memcpy(out + 12, &n0, 8);
                memcpy(out + 20, &n1, 4);
            }
            if (colors) {
                memcpy(&last, col + i * 4, 4);
                last = (last | alpha) ^ ctx[4];
                c = (last & 0xFF00FF00u) | ((last & 0xFFu) << 16) | ((last >> 16) & 0xFFu);
            }
            memcpy(out + 24, &c, 4);
            if (uvs == SANDS_UV_INDEXED) memcpy(&t, uv + (uint64_t)tri[v + 3] * 8, 8);
            else if (uvs == SANDS_UV_SHARED) memcpy(&t, uv + i * 8, 8);
            else if (uvs == SANDS_UV_NEXT) { memcpy(&t, uv, 8); uv += 8; }
            memcpy(out + 28, &t, 8);
            out += 36;
        }
        tri += 8;
    } while (--n);
    if (colors) memcpy(base + ctx_at + 20, &last, 4);
    if (uvs == SANDS_UV_NONE) {
        *cx = colors ? (last >> 16) & 0xFFu : ctx_at;
        *dx = (uint32_t)(out - base) - 36;
    } else if (uvs == SANDS_UV_NEXT) {
        ctx[6] = (uint32_t)((uv - (base + ctx[2])) / 8);
        memcpy(base + ctx_at + 24, &ctx[6], 4);
        *cx = ctx[6];
        *dx = (uint32_t)(t >> 32);
    } else {
        *cx = (uint32_t)(t >> 32);
        *dx = (uint32_t)(out - base) - 36;
    }
}

/* tri < end. left: triangles until the next header word in the push buffer;
 * flat is the caller's flag for a plain copy without headers. Returns the
 * number of triangles written. */
static inline __attribute__((always_inline))
uint32_t sands_expand(uint8_t *base, uint32_t ctx_at, uint32_t tri_at, uint32_t end, uint32_t out_at,
                      uint32_t left, int flat, uint32_t *cx, uint32_t *dx, int uvs)
{
    uint32_t n = (end - tri_at + 15u) >> 4, has[4];
    if (!flat && left && left < n) n = left;
    memcpy(has, base + ctx_at, 16);
#define RUN(normals, colors) \
    sands_expand_run(base, ctx_at, tri_at, out_at, n, cx, dx, uvs, normals, colors)
    if (uvs == SANDS_UV_NEXT) { if (has[1]) RUN(1, 0); else RUN(0, 0); }
    else if (has[1]) { if (has[3]) RUN(1, 1); else RUN(1, 0); }
    else if (has[3]) RUN(0, 1);
    else RUN(0, 0);
#undef RUN
    return n;
}
#endif
