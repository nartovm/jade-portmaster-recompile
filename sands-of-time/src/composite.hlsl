// The retail bloom composites (composite.h) as fixed programs: a weighted
// sum of two or four texture stages, Q12 = sum(clamp(2 * fac0[k] * tex[k]))
// with every partial sum clamped to [-1, 1] as the combiners do, then the
// final combiner's saturate. Each sample goes through guest_border exactly
// as in ps_main (these levels use NV2A's border addressing).
float4 sands_level(float4 v, float2 uv, float4 info, float4 color, float4 factor) {
    if (info.z != 0 || info.w != 0) v = guest_border(v, uv, info, color);
    return clamp((factor * v) * 2.0, -1.0, 1.0);
}
#define SANDS_LEVEL(k, t, s, tc) sands_level(t.Sample(s, proj_uv(tc, tscale[k])), proj_uv(tc, tscale[k]), border_info[k], border[k], fac0[k])
float4 ps_pair(VO i) : SV_Target {
    float4 a = SANDS_LEVEL(0, tx0, sm0, i.t0);
    float4 b = SANDS_LEVEL(1, tx1, sm1, i.t1);
    return saturate(a + b);
}
float4 ps_quad(VO i) : SV_Target {
    float4 a = SANDS_LEVEL(0, tx0, sm0, i.t0);
    float4 b = SANDS_LEVEL(1, tx1, sm1, i.t1);
    float4 c = SANDS_LEVEL(2, tx2, sm2, i.t2);
    float4 d = SANDS_LEVEL(3, tx3, sm3, i.t3);
    a = clamp(a + b, -1.0, 1.0);
    a = clamp(a + c, -1.0, 1.0);
    return saturate(a + d);
}
// The same sums with the borders mixed in by the samplers and q = 1 for every
// vertex (composite.inc): a sample and a product per level instead of about
// 45 operations. No term is negative (colour constants times unorm images),
// so each clamp to [-1, 1] is a saturate; doubling the constant first changes
// no result.
#define SANDS_PLAIN(k, t, s, tc) saturate((min16float4)t.Sample(s, tc.xy * tscale[k].xy) * (min16float4)(fac0[k] * 2.0))
min16float4 ps_pair_plain(VO i) : SV_Target {
    return saturate(SANDS_PLAIN(0, tx0, sm0, i.t0) + SANDS_PLAIN(1, tx1, sm1, i.t1));
}
min16float4 ps_quad_plain(VO i) : SV_Target {
    min16float4 a = saturate(SANDS_PLAIN(0, tx0, sm0, i.t0) + SANDS_PLAIN(1, tx1, sm1, i.t1));
    a = saturate(a + SANDS_PLAIN(2, tx2, sm2, i.t2));
    return saturate(a + SANDS_PLAIN(3, tx3, sm3, i.t3));
}
// The picture and its bloom as the screen shows them (late_pass.inc): ps_blit
// and then ps_debug added to it, in one draw.
min16float4 ps_sum(BO i) : SV_Target {
    return min16float4(saturate((min16float3)tx0.Sample(sm0, i.uv).rgb + (min16float3)tx1.Sample(sm1, i.uv).rgb), 1.0);
}
// A bloom level and its blur (level.h): nine samples of the level before it.
// fac0[1]: the blur's weight, what each half takes away, and where the level
// ends in its source (10x7 leaves out the last of 15 rows). d0 is the vertex
// colour of the title's copy, twice for colour and once for alpha.
min16float4 sands_blur(min16float4 a, min16float4 b, min16float4 c, min16float4 k, min16float e) {
    return max(min((a + b) * k, 0.5) + c * k - e, 0.0);
}
min16float4 ps_level(VO i) : SV_Target {
    float2 uv = i.t0.xy * tscale[0].xy, d = tscale[0].xy * 2.0;
    min16float k = (min16float)fac0[1].x, e = (min16float)fac0[1].y;
    min16float4 m = min16float4(i.d0.rgb * 2.0, i.d0.a) * k;
    min16float4 a = sands_blur(tx0.Sample(sm0, uv + float2(-d.x, -d.y)), tx0.Sample(sm0, uv + float2(0, -d.y)),
                               tx0.Sample(sm0, uv + float2(d.x, -d.y)), m, e);
    min16float4 b = sands_blur(tx0.Sample(sm0, uv + float2(-d.x, 0)), tx0.Sample(sm0, uv),
                               tx0.Sample(sm0, uv + float2(d.x, 0)), m, e);
    min16float4 c = sands_blur(tx0.Sample(sm0, uv + float2(-d.x, d.y)), tx0.Sample(sm0, uv + float2(0, d.y)),
                               tx0.Sample(sm0, uv + float2(d.x, d.y)), m, e);
    if (uv.y + d.y >= fac0[1].z) c = 0.0;
    return sands_blur(a, b, c, k, e);
}
// The first level at half its size: four texels of the title's, each its
// colour times its alpha.
min16float4 sands_bright(float2 uv, min16float4 m) {
    min16float4 t = saturate((min16float4)tx0.Sample(sm0, uv) * m);
    return t * t.a;
}
min16float4 ps_bright(VO i) : SV_Target {
    float2 uv = i.t0.xy * tscale[0].xy, d = tscale[0].xy;
    min16float4 m = min16float4(i.d0.rgb * 2.0, i.d0.a);
    return (sands_bright(uv - d, m) + sands_bright(uv + d, m) +
            sands_bright(uv + float2(d.x, -d.y), m) + sands_bright(uv + float2(-d.x, d.y), m)) * 0.25;
}
// The depth map for the title (hidden.inc): the farthest of 8x8 pixels, as its
// distance from the far plane, which 16 bits hold well. A gather reads the four
// texels around a corner: 16 instead of 64 reads.
float4 ps_far(BO i) : SV_Target {
    const float2 texel = float2(1.0 / 640.0, 1.0 / 480.0);
    float2 at = floor(i.pos.xy) * 8.0 + 1.0;
    float4 m = 0.0;
    [unroll] for (int y = 0; y < 8; y += 2)
        [unroll] for (int x = 0; x < 8; x += 2)
            m = max(m, tx0.Gather(sm0, (at + float2(x, y)) * texel));
    float d = max(max(m.x, m.y), max(m.z, m.w));
    d = (1.0 - d) * 64.0;
    return float4(d, d, d, d);
}
