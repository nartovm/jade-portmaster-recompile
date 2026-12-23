"""Convert NV2A fragment color-combiner math to min16float (SPIR-V RelaxedPrecision).

Xbox NV2A register combiners operate on 8-bit/9-bit fixed-point colors in [-1, 1].
IEEE 754 binary16 (FP16) has 11 bits of significand precision (exact integers up
to 2048), so color/combiner/fog/bloom arithmetic is visually identical while
enabling Mali-G31 (Bifrost) 2x FP16 ALU throughput and half fragment register
pressure.

All texture coordinates (proj_uv, i.t0..t3, tscale), shadow_sample UVs,
guest_border UVs, cbuffer PSC layouts, vertex-to-fragment VO ABI, and alpha-test
8-bit rounding stay full FP32. Output is core Vulkan 1.0 SPIR-V (no OpExtension).
"""
import re


def relax_ps_hlsl(text):
    old_helpers = """float map_in(float x, uint b) {
  float p = max(x, 0.0); uint m = (b >> 5) & 7;
  if (m == 0) return p;
  if (m == 1) return 1.0 - saturate(x);
  if (m == 2) return 2.0 * p - 1.0;
  if (m == 3) return 1.0 - 2.0 * p;
  if (m == 4) return p - 0.5;
  if (m == 5) return 0.5 - p;
  if (m == 6) return x;
  return -x; }
float3 rd_rgb(float4 r, uint b) {
  float3 v = (b & 0x10) ? r.aaa : r.rgb;
  return float3(map_in(v.x, b), map_in(v.y, b), map_in(v.z, b)); }
float rd_a(float4 r, uint b) { return map_in((b & 0x10) ? r.a : r.b, b); }
float3 map_out3(float3 x, uint m) {
  if (m == 0x08) x = x - 0.5;
  else if (m == 0x10) x = x * 2.0;
  else if (m == 0x18) x = (x - 0.5) * 2.0;
  else if (m == 0x20) x = x * 4.0;
  else if (m == 0x30) x = x * 0.5;
  return clamp(x, -1.0, 1.0); }"""
    new_helpers = """min16float map_in(min16float x, uint b) {
  min16float p = max(x, (min16float)0.0); uint m = (b >> 5) & 7;
  if (m == 0) return p;
  if (m == 1) return (min16float)1.0 - saturate(x);
  if (m == 2) return (min16float)2.0 * p - (min16float)1.0;
  if (m == 3) return (min16float)1.0 - (min16float)2.0 * p;
  if (m == 4) return p - (min16float)0.5;
  if (m == 5) return (min16float)0.5 - p;
  if (m == 6) return x;
  return -x; }
min16float3 map_in3(min16float3 x, uint b) {
  min16float3 p = max(x, (min16float3)0.0); uint m = (b >> 5) & 7;
  if (m == 0) return p;
  if (m == 1) return (min16float3)1.0 - saturate(x);
  if (m == 2) return (min16float3)2.0 * p - (min16float3)1.0;
  if (m == 3) return (min16float3)1.0 - (min16float3)2.0 * p;
  if (m == 4) return p - (min16float3)0.5;
  if (m == 5) return (min16float3)0.5 - p;
  if (m == 6) return x;
  return -x; }
min16float3 rd_rgb(min16float4 r, uint b) {
  min16float3 v = (b & 0x10) ? r.aaa : r.rgb;
  return map_in3(v, b); }
min16float rd_a(min16float4 r, uint b) { return map_in((b & 0x10) ? r.a : r.b, b); }
min16float3 map_out3(min16float3 x, uint m) {
  if (m == 0x08) x = x - (min16float3)0.5;
  else if (m == 0x10) x = x * (min16float)2.0;
  else if (m == 0x18) x = (x - (min16float3)0.5) * (min16float)2.0;
  else if (m == 0x20) x = x * (min16float)4.0;
  else if (m == 0x30) x = x * (min16float)0.5;
  return clamp(x, (min16float3)-1.0, (min16float3)1.0); }"""
    if old_helpers not in text:
        raise RuntimeError("fp16_shaders: combiner helper anchor not found")
    text = text.replace(old_helpers, new_helpers, 1)

    text = re.sub(r"(#define RC_P [^\n]+)", lambda m: m.group(1).replace("float4 ", "min16float4 "), text)
    text = re.sub(r"(#define RC_W [^\n]+)", lambda m: m.group(1).replace("float4 ", "min16float4 "), text)
    text = text.replace("float4 rc_r(uint i, RC_P) {", "min16float4 rc_r(uint i, RC_P) {", 1)
    text = text.replace("return i == 0 ? float4(0, 0, 0, 0)", "return i == 0 ? min16float4(0, 0, 0, 0)", 1)
    text = text.replace("float4 rc_m(float4 r, float4 v, uint m) {\n  return float4(",
                        "min16float4 rc_m(min16float4 r, min16float4 v, uint m) {\n  return min16float4(", 1)
    text = text.replace("void rc_w(uint d, float4 v, uint m, RC_W) {",
                        "void rc_w(uint d, min16float4 v, uint m, RC_W) {", 1)

    pstart = text.index("float4 ps_main(VO i) : SV_Target {")
    pend = text.index("  return o; }\n", pstart) + len("  return o; }\n")
    pm = text[pstart:pend]
    pm = pm.replace("float4 ps_main(VO i) : SV_Target {", "min16float4 ps_main(VO i) : SV_Target {", 1)
    pm = re.sub(r"\bfloat4\b", "min16float4", pm)
    pm = re.sub(r"\bfloat3\b", "min16float3", pm)
    pm = re.sub(r"\bfloat\b", "min16float", pm)
    pm = pm.replace("int(o.a * 255.0 + 0.5)", "int((float)o.a * 255.0 + 0.5)")
    text = text[:pstart] + pm + text[pend:]

    if "float4 ps_simple(VO i) : SV_Target {" in text:
        old_simple = """float4 ps_simple(VO i) : SV_Target {
  float2 uv = proj_uv(i.t0, tscale[0]);
  float4 texel = float4(1,1,1,1);
  [branch] if (tscale[0].z > 0.5) texel = tx0.Sample(sm0, uv);
  if (misc.z & 1u) texel.a = 1.0;
  if (ctl.y != 0 && (border_info[0].z != 0 || border_info[0].w != 0))
    texel = guest_border(texel, uv, border_info[0], border[0]);
  if (misc.y & 1u) texel = shadow_sample(texel, i.t0, tscale[0]);
  float3 factor = cw[0].x == 0x08010000 ? fac0[0].rgb : i.d0.rgb;
  float alpha = cw[0].y == 0x18110000 ? fac0[0].a : i.d0.a;
  float scale = cw[0].z == 0x00010C00 ? 2.0 : 1.0;
  float4 o = float4(saturate(texel.rgb * factor * scale), saturate(texel.a * alpha));
  if (ctl.z == 0x130C0300) o.rgb = lerp(fogc.rgb, o.rgb, saturate(i.fog.x));
  return saturate(o); }
float4 ps_simple_alpha(VO i) : SV_Target {
  float4 o = ps_simple(i);
  int v = int(o.a * 255.0 + 0.5), r = int(atest.z & 0xFF); uint f = atest.y; bool ok = true;"""
        new_simple = """min16float4 ps_simple(VO i) : SV_Target {
  float2 uv = proj_uv(i.t0, tscale[0]);
  min16float4 texel = min16float4(1,1,1,1);
  [branch] if (tscale[0].z > 0.5) texel = (min16float4)tx0.Sample(sm0, uv);
  if (misc.z & 1u) texel.a = (min16float)1.0;
  [branch] if (ctl.y != 0 && (border_info[0].z != 0 || border_info[0].w != 0))
    texel = (min16float4)guest_border(texel, uv, border_info[0], border[0]);
  [branch] if (misc.y & 1u) texel = (min16float4)shadow_sample(texel, i.t0, tscale[0]);
  min16float3 factor = (min16float3)(cw[0].x == 0x08010000 ? fac0[0].rgb : i.d0.rgb);
  min16float alpha = (min16float)(cw[0].y == 0x18110000 ? fac0[0].a : i.d0.a);
  min16float scale = cw[0].z == 0x00010C00 ? (min16float)2.0 : (min16float)1.0;
  min16float4 o = min16float4(saturate(texel.rgb * factor * scale), saturate(texel.a * alpha));
  if (ctl.z == 0x130C0300) o.rgb = lerp((min16float3)fogc.rgb, o.rgb, saturate((min16float)i.fog.x));
  return saturate(o); }
min16float4 ps_simple_alpha(VO i) : SV_Target {
  min16float4 o = ps_simple(i);
  int v = int((float)o.a * 255.0 + 0.5), r = int(atest.z & 0xFF); uint f = atest.y; bool ok = true;"""
        if old_simple not in text:
            raise RuntimeError("fp16_shaders: ps_simple anchor not found")
        text = text.replace(old_simple, new_simple, 1)

    if "float4 sands_level(" in text:
        old_comp = """float4 sands_level(float4 v, float2 uv, float4 info, float4 color, float4 factor) {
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
}"""
        new_comp = """min16float4 sands_level(min16float4 v, float2 uv, float4 info, float4 color, float4 factor) {
    if (info.z != 0 || info.w != 0) v = (min16float4)guest_border(v, uv, info, color);
    return clamp(((min16float4)factor * v) * (min16float)2.0, (min16float4)-1.0, (min16float4)1.0);
}
#define SANDS_LEVEL(k, t, s, tc) sands_level((min16float4)t.Sample(s, proj_uv(tc, tscale[k])), proj_uv(tc, tscale[k]), border_info[k], border[k], fac0[k])
min16float4 ps_pair(VO i) : SV_Target {
    min16float4 a = SANDS_LEVEL(0, tx0, sm0, i.t0);
    min16float4 b = SANDS_LEVEL(1, tx1, sm1, i.t1);
    return saturate(a + b);
}
min16float4 ps_quad(VO i) : SV_Target {
    min16float4 a = SANDS_LEVEL(0, tx0, sm0, i.t0);
    min16float4 b = SANDS_LEVEL(1, tx1, sm1, i.t1);
    min16float4 c = SANDS_LEVEL(2, tx2, sm2, i.t2);
    min16float4 d = SANDS_LEVEL(3, tx3, sm3, i.t3);
    a = clamp(a + b, (min16float4)-1.0, (min16float4)1.0);
    a = clamp(a + c, (min16float4)-1.0, (min16float4)1.0);
    return saturate(a + d);
}"""
        if old_comp not in text:
            raise RuntimeError("fp16_shaders: composite anchor not found")
        text = text.replace(old_comp, new_comp, 1)

    return text
