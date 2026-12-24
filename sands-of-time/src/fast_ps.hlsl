// ps_simple / ps_simple_alpha without a decision per pixel (fast_ps.h): the
// draw's combiner words choose sands_mode, and the program is specialized
// before the driver sees it. Same arithmetic, in the same precision.
[[vk::constant_id(60)]] const uint sands_mode = 1u;
#define SANDS_IS(bit) ((sands_mode & (bit)) != 0u)
// fog: how much of the colour stays, then the fog's own share of it, colour *
// (1 - x): both are linear, so the vertex program works them out. Mixing them
// here for every pixel cost a Mali-G31 half as much again as the rest of the
// program (5.6 cycles for four pixels; 4.1 this way, 3.1 without a fog).
struct FO { [[vk::location(0)]] min16float4 d0 : COLOR0; [[vk::location(2)]] min16float4 fog : FOG;
            [[vk::location(3)]] float4 t0 : TEXCOORD0; };
min16float4 ps_fast(FO i) : SV_Target {
  min16float4 texel = min16float4(1,1,1,1);
  [branch] if (!SANDS_IS(2u)) {
    float2 uv = i.t0.xy;
    [branch] if (!SANDS_IS(4u)) uv = proj_uv(i.t0, tscale[0]);
    texel = (min16float4)tx0.Sample(sm0, uv);
    // shadow_sample: nothing falls outside the caster's picture, and no alpha passes the test there.
    [branch] if (SANDS_IS(4096u)) { if (!(all(uv >= 0.0) && all(uv <= 1.0))) discard; }
  }
  min16float alpha = (min16float)1.0;
  [branch] if (!SANDS_IS(1024u)) {
    if (SANDS_IS(128u)) texel.a = (min16float)1.0;
    min16float factor;
    [branch] if (SANDS_IS(16u)) factor = (min16float)fac0[0].a; else factor = i.d0.a;
    alpha = texel.a * factor;
  }
  // int(a * 255 + 0.5) >= r and > r of ps_simple_alpha (sands_alpha_floor).
  [branch] if (SANDS_IS(768u)) { if (alpha < (min16float)asfloat(atest.w)) discard; }
  min16float3 rgb = min16float3(0,0,0);
  [branch] if (!SANDS_IS(2048u)) {
    min16float3 factor;
    [branch] if (SANDS_IS(8u)) factor = (min16float3)fac0[0].rgb; else factor = i.d0.rgb;
    rgb = texel.rgb * factor;
    if (SANDS_IS(32u)) rgb = rgb * (min16float)2.0;
    rgb = saturate(rgb);
    [branch] if (SANDS_IS(64u)) rgb = rgb * i.fog.x + i.fog.yzw;
  }
  return min16float4(rgb, alpha); }
