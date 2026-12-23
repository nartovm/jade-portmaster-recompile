#ifndef SANDS_COVERAGE_H
#define SANDS_COVERAGE_H
/* The caller requires an unclipped NV_PRIM_QUADS chain draw with no
 * depth test, blending, culling or alpha test.
 *
 * sands_quad_rect accepts four screen-space vertices that form an
 * axis-aligned rectangle in cyclic order (the quad's two triangles then
 * tile it exactly), with finite coordinates, w = 1 and z inside the depth
 * range. Bow ties, repeated vertices, partial quads and z clipping fail.
 *
 * sands_rect_covers decides from that rectangle whether every pixel centre
 * of the host target is inside. The shader maps guest x to host pixels as
 * x * host_w / guest_w (o.pos = x * 2/guest_w - 1 over the full viewport),
 * Vulkan samples at pixel centres i + 0.5 and its top-left rule includes
 * the left/top edges. Xbox D3D adds a 0.53125 screen-space offset to
 * every vertex, so the bloom quads' corners are not exactly 0 and w: at
 * half-size bloom targets they still cover every centre, at full size
 * column 0 is missed and the proof correctly fails. A 1/16 pixel margin
 * absorbs float differences between the CPU check and the GPU program. */
static inline int sands_quad_rect(const Nv2aVshOutput *v, float zmax, float rect[4])
{
    float x0 = v[0].pos[0], x1 = v[0].pos[0], y0 = v[0].pos[1], y1 = v[0].pos[1];
    unsigned corners = 0, prev = 0;
    for (unsigned i = 0; i < 4; ++i) {
        const float *p = v[i].pos;
        if (!(p[0] == p[0]) || !(p[1] == p[1]) || !(p[2] >= 0 && p[2] <= zmax) || p[3] != 1) return 0;
        if (p[0] < x0) x0 = p[0];
        if (p[0] > x1) x1 = p[0];
        if (p[1] < y0) y0 = p[1];
        if (p[1] > y1) y1 = p[1];
    }
    if (!(x1 - x0 < 1e30f) || !(y1 - y0 < 1e30f) || !(x0 < x1) || !(y0 < y1)) return 0;
    for (unsigned i = 0; i < 4; ++i) {
        const float *p = v[i].pos;
        if ((p[0] != x0 && p[0] != x1) || (p[1] != y0 && p[1] != y1)) return 0;
        unsigned corner = (p[0] == x1) | ((p[1] == y1) << 1);
        if (i && (prev ^ corner) == 3) return 0;
        corners |= 1u << corner;
        prev = corner;
    }
    if (corners != 15) return 0;
    rect[0] = x0; rect[1] = y0; rect[2] = x1; rect[3] = y1;
    return 1;
}

static inline int sands_rect_covers(const float rect[4], float guest_w, float guest_h,
                                    float host_w, float host_h)
{
    const float m = 1.0f / 16;
    float sx, sy;
    if (!(guest_w > 0 && guest_h > 0 && host_w > 0 && host_h > 0)) return 0;
    sx = host_w / guest_w; sy = host_h / guest_h;
    return rect[0] * sx <= 0.5f - m && rect[1] * sy <= 0.5f - m &&
           rect[2] * sx >= host_w - 0.5f + m && rect[3] * sy >= host_h - 0.5f + m;
}

/* Unscaled targets: guest and host pixels coincide. */
static inline int sands_covers_target(const Nv2aVshOutput *v, float w, float h, float zmax)
{
    float rect[4];
    return sands_quad_rect(v, zmax, rect) && sands_rect_covers(rect, w, h, w, h);
}

/* ps_main's two discard sites are the alpha test and texture mode 5
 * (clip plane). ps_simple and the fixed composites never discard. */
static inline int sands_no_discard(unsigned shader, unsigned composite,
                                   unsigned alpha_test, uint32_t stages)
{
    if (composite || shader == 5 || shader == 6) return 1;
    if ((shader != 0 && shader != 4) || alpha_test) return 0;
    for (unsigned i = 0; i < 4; ++i, stages >>= 5)
        if ((stages & 31) == 5) return 0;
    return 1;
}
#endif
