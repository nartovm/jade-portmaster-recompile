// ps_simple / ps_simple_alpha without a decision per pixel (fast_ps.h): the
// draw's combiner words choose sands_mode, and the program is specialized
// before the driver sees it. Same arithmetic, in the same precision.
[[vk::constant_id(60)]] const uint sands_mode = 1u;
#define SANDS_IS(bit) ((sands_mode & (bit)) != 0u)
struct FO { [[vk::location(0)]] min16float4 d0 : COLOR0; [[vk::location(2)]] float4 fog : FOG;
            [[vk::location(3)]] float4 t0 : TEXCOORD0; };
min16float4 ps_fast(FO i) : SV_Target {
  min16float4 texel = min16float4(1,1,1,1);
  [branch] if (!SANDS_IS(2u)) {
    float2 uv = i.t0.xy;
    [branch] if (!SANDS_IS(4u)) uv = proj_uv(i.t0, tscale[0]);
    texel = (min16float4)tx0.Sample(sm0, uv);
  }
  min16float alpha = (min16float)1.0;
  [branch] if (!SANDS_IS(1024u)) {
    if (SANDS_IS(128u)) texel.a = (min16float)1.0;
    min16float factor;
    [branch] if (SANDS_IS(16u)) factor = (min16float)fac0[0].a; else factor = i.d0.a;
    alpha = saturate(texel.a * factor);
  }
  // int(a * 255 + 0.5) >= r and > r of ps_simple_alpha: a is not negative.
  [branch] if (SANDS_IS(256u)) { if ((float)alpha * 255.0 + 0.5 < (float)(atest.z & 0xFF)) discard; }
  [branch] if (SANDS_IS(512u)) { if ((float)alpha * 255.0 + 0.5 < (float)(atest.z & 0xFF) + 1.0) discard; }
  min16float3 rgb = min16float3(0,0,0);
  [branch] if (!SANDS_IS(2048u)) {
    min16float3 factor;
    [branch] if (SANDS_IS(8u)) factor = (min16float3)fac0[0].rgb; else factor = i.d0.rgb;
    rgb = texel.rgb * factor;
    if (SANDS_IS(32u)) rgb = rgb * (min16float)2.0;
    rgb = saturate(rgb);
    [branch] if (SANDS_IS(64u)) rgb = saturate(lerp((min16float3)fogc.rgb, rgb, saturate((min16float)i.fog.x)));
  }
  return min16float4(rgb, alpha); }
