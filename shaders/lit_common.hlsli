// Shared lighting for the lit passes (lit.ps, hair.ps): frame data, image-based light, key-light
// shadows, GGX helpers, derivative normal mapping and AgX tonemapping (sub-plan 01 M9/M10).
#ifndef KILN_LIT_COMMON_HLSLI
#define KILN_LIT_COMMON_HLSLI
#include "mesh.hlsli"

struct FrameData {  // must match render::LitFrame (scalar layout)
  float4 sh[9];     // irradiance SH (rgb), already / pi
  uint env_texture;
  uint env_levels;
  float env_intensity;
  float key_intensity;
  float3 key_dir;  // towards the light
  float pad0;
  float3 key_color;
  float pad1;
  float4x4 light_view_proj;  // world -> shadow map clip (x, y in -1..1, z in 0..1), column-major
  uint shadow_texture;       // bindless depth image, 0xFFFFFFFF = no shadows
  float shadow_bias;
  float shadow_texel;        // 1 / shadow map size
  float pad2;
};

// Key-light shadow: 3x3 filtered depth comparisons (soft edges), 1 = lit.
float key_shadow(FrameData f, float3 world, float3 n, float3 l) {
  if (f.shadow_texture == 0xFFFFFFFFu) return 1.0;
  // Normal offset: push the lookup point off the surface, more at grazing light, to avoid acne.
  const float n_l = saturate(dot(n, l));
  const float3 p = world + n * (0.004 + 0.01 * (1.0 - n_l));
  const float4 c = mul(f.light_view_proj, float4(p, 1.0));
  const float2 uv = c.xy * 0.5 + 0.5;
  if (any(uv < 0.0) || any(uv > 1.0) || c.z > 1.0) return 1.0;
  float lit = 0.0;
  [unroll] for (int y = -1; y <= 1; ++y)
    [unroll] for (int x = -1; x <= 1; ++x) {
      const float d = g_textures[NonUniformResourceIndex(f.shadow_texture)]
                          .SampleLevel(g_samplers[2], uv + float2(x, y) * f.shadow_texel, 0.0)
                          .r;
      lit += c.z - f.shadow_bias <= d ? 1.0 : 0.0;
    }
  return lit / 9.0;
}

float3 sh_irradiance(FrameData f, float3 n) {
  float3 r = f.sh[0].rgb * 0.282095;
  r += f.sh[1].rgb * 0.488603 * n.y + f.sh[2].rgb * 0.488603 * n.z + f.sh[3].rgb * 0.488603 * n.x;
  r += f.sh[4].rgb * 1.092548 * n.x * n.y + f.sh[5].rgb * 1.092548 * n.y * n.z;
  r += f.sh[6].rgb * 0.315392 * (3.0 * n.z * n.z - 1.0) + f.sh[7].rgb * 1.092548 * n.x * n.z;
  r += f.sh[8].rgb * 0.546274 * (n.x * n.x - n.y * n.y);
  return max(r, 0.0);
}

float2 equirect_uv(float3 d) {  // matches render/ibl.cpp direction()
  return float2(atan2(d.x, -d.z) / (2.0 * kPi) + 0.5, acos(clamp(d.y, -1.0, 1.0)) / kPi);
}

float3 env_specular(FrameData f, float3 r, float rough) {
  if (f.env_texture == 0xFFFFFFFFu) return 0;
  const float lod = rough * float(f.env_levels - 1);
  return g_textures[NonUniformResourceIndex(f.env_texture)]
      .SampleLevel(g_samplers[NonUniformResourceIndex(g_push.sampler_index)], equirect_uv(r), lod)
      .rgb;
}

float d_ggx(float n_h, float a) {
  const float a2 = a * a;
  const float d = n_h * n_h * (a2 - 1.0) + 1.0;
  return a2 / (kPi * d * d);
}
float v_smith(float n_v, float n_l, float a) {
  const float a2 = a * a;
  const float gv = n_l * sqrt(n_v * n_v * (1.0 - a2) + a2);
  const float gl = n_v * sqrt(n_l * n_l * (1.0 - a2) + a2);
  return 0.5 / max(gv + gl, 1e-5);
}
float3 f_schlick(float3 f0, float v_h) { return f0 + (1.0 - f0) * pow(1.0 - v_h, 5.0); }

// Split-sum environment BRDF, analytic fit (Karis, "Physically Based Shading on Mobile").
float3 env_brdf(float3 f0, float rough, float n_v) {
  const float4 c0 = float4(-1.0, -0.0275, -0.572, 0.022);
  const float4 c1 = float4(1.0, 0.0425, 1.04, -0.04);
  const float4 r = rough * c0 + c1;
  const float a004 = min(r.x * r.x, exp2(-9.28 * n_v)) * r.x + r.y;
  const float2 ab = float2(-1.04, 1.04) * a004 + r.zw;
  return f0 * ab.x + ab.y;
}

// Tangent frame from screen-space derivatives (Schueler, "Normal Mapping without Precomputed Tangents").
float3 perturb(float3 n, float3 p, float2 uv, float3 tn) {
  const float3 dp1 = ddx(p), dp2 = ddy(p);
  const float2 du1 = ddx(uv), du2 = ddy(uv);
  const float3 dp2perp = cross(dp2, n), dp1perp = cross(n, dp1);
  const float3 t = dp2perp * du1.x + dp1perp * du2.x;
  const float3 b = dp2perp * du1.y + dp1perp * du2.y;
  const float inv = rsqrt(max(max(dot(t, t), dot(b, b)), 1e-20));
  return normalize(t * inv * tn.x + b * inv * tn.y + n * tn.z);
}

// AgX (Troy Sobotka's look, minimal polynomial fit): input linear Rec.709, output linear for the
// sRGB swapchain (which applies the transfer curve).
float3 agx(float3 c) {
  const float3x3 in_mat = float3x3(0.842479062253094, 0.0423282422610123, 0.0423756549057051, 0.0784335999999992,
                                   0.878468636469772, 0.0784336, 0.0792237451477643, 0.0791661274605434, 0.879142973793104);
  const float3x3 out_mat = float3x3(1.19687900512017, -0.0528968517574562, -0.0529716355144438, -0.0980208811401368,
                                    1.15190312990417, -0.0980434501171241, -0.0990297440797205, -0.0989611768448433,
                                    1.15107367264116);
  const float min_ev = -12.47393, max_ev = 4.026069;
  float3 x = mul(max(c, 1e-10), in_mat);
  x = saturate((clamp(log2(x), min_ev, max_ev) - min_ev) / (max_ev - min_ev));
  const float3 x2 = x * x, x4 = x2 * x2;
  x = 15.5 * x4 * x2 - 40.14 * x4 * x + 31.96 * x4 - 6.868 * x2 * x + 0.4298 * x2 + 0.1191 * x - 0.00232;
  x = mul(x, out_mat);
  return pow(saturate(x), 2.2);
}

#endif
