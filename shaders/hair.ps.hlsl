// Hair cards, eyebrows and eyelashes (sub-plan 01 M10). Strand shading after Kajiya-Kay with two
// shifted highlights (Scheuermann's practical take on Marschner's R and TRT lobes): a white primary
// highlight shifted towards the tip, a colour-tinted secondary one shifted towards the root.
// The strand direction comes from the texture's U axis through screen-space derivatives (no vertex
// tangents). Cards are drawn twice: material 3 alpha-tested (coverage >= 0.5, depth write), then
// material 4 blended for the soft fringe only (coverage < 0.5, no depth write), so no sorting is
// needed. Colour: the DNA's melanin model (base_color) times the texture's detail around its average.
#include "lit_common.hlsli"

float strand_spec(float3 t, float3 h, float exponent) {
  const float t_h = dot(t, h);
  const float sin_th = sqrt(max(1.0 - t_h * t_h, 0.0));
  return smoothstep(-1.0, 0.0, t_h) * pow(sin_th, exponent);
}

float4 main(VsOut i, bool front : SV_IsFrontFace) : SV_Target0 {
  const Instance inst = vk::RawBufferLoad<Instance>(g_push.instances + i.instance * 80, 4);
  const FrameData f = vk::RawBufferLoad<FrameData>(g_push.frame, 4);
  const float2 uv = i.uv;
  float4 tex = float4(1, 1, 1, 1);
  float detail = 1.0;
  if (inst.texture != 0xFFFFFFFFu) {
    tex = sample_bindless(inst.texture, g_push.sampler_index, uv);
    // Detail around the texture's own average (its last mip; transparent texels excluded by
    // dividing by the average coverage), so any colour from the DNA works on any style.
    const float4 avg = g_textures[NonUniformResourceIndex(inst.texture)]
                           .SampleLevel(g_samplers[NonUniformResourceIndex(g_push.sampler_index)], uv, 14.0);
    const float lum = dot(tex.rgb, float3(0.2126, 0.7152, 0.0722));
    // The cooker's mips average in sRGB space with transparent texels black: undo both to get the
    // linear average of the hair texels alone.
    const float3 avg_srgb = pow(max(avg.rgb, 1e-6), 1.0 / 2.2) / max(avg.a, 0.05);
    const float avg_lum = dot(pow(avg_srgb, 2.2), float3(0.2126, 0.7152, 0.0722));
    detail = clamp(lum / max(avg_lum, 0.02), 0.2, 1.6);
  }
  const bool blend_pass = inst.material == 4u;
  if (blend_pass ? (tex.a >= 0.5 || tex.a < 0.02) : tex.a < 0.5) discard;

  const float3 albedo = inst.base_color * detail;
  float3 n = normalize(i.normal);
  if (!front) n = -n;  // cards are two-sided
  // Strand direction: d(position)/d(u) from screen-space derivatives (MakeHuman's hair textures run
  // their strands along U).
  const float3 dp1 = ddx(i.world), dp2 = ddy(i.world);
  const float2 du1 = ddx(uv), du2 = ddy(uv);
  const float3 dp2perp = cross(dp2, n), dp1perp = cross(n, dp1);
  float3 t = dp2perp * du1.x + dp1perp * du2.x;
  t = t - n * dot(n, t);
  t = dot(t, t) > 1e-20 ? normalize(t) : normalize(cross(n, float3(0, 1, 0)) + 1e-4);

  const float3 v = normalize(g_push.camera_pos - i.world);
  const float3 l = normalize(f.key_dir);
  const float3 h = normalize(v + l);
  const float shadow = key_shadow(f, i.world, n, l);
  const float3 key = f.key_color * f.key_intensity * shadow;
  // Per-strand jitter of the highlight position from the texture detail.
  const float jitter = (detail - 1.0) * 0.08;
  const float rough = clamp(inst.roughness, 0.2, 1.0);
  const float e1 = lerp(220.0, 40.0, rough), e2 = e1 * 0.35;
  const float3 t1 = normalize(t + n * (0.08 + jitter));
  const float3 t2 = normalize(t - n * (0.12 - jitter));
  const float spec1 = strand_spec(t1, h, e1);
  const float spec2 = strand_spec(t2, h, e2);
  // Diffuse: soft wrap (light passes between and through strands).
  const float diff = saturate((dot(n, l) + 0.5) / 1.5);
  float3 color = albedo * diff * key / kPi;
  color += (spec1 * 0.04 + spec2 * 0.12 * albedo) * key * saturate(dot(n, l) + 0.3);
  // Ambient: irradiance on the card normal, a little self-occlusion towards the roots (texture dark).
  color += albedo * sh_irradiance(f, n) * f.env_intensity * lerp(0.6, 1.0, saturate(detail));
  const float3 r = reflect(-v, n);
  color += env_specular(f, r, 0.6) * 0.04 * f.env_intensity;
  return float4(agx(color * g_push.exposure), blend_pass ? saturate(tex.a * 2.0) : 1.0);
}
