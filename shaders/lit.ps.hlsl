// Lit character/scene shading (sub-plan 01 M9): image-based light (SH irradiance + pre-filtered
// specular equirect), a key light, normal and roughness maps (tangent frame from screen-space
// derivatives: no vertex tangents needed), and three materials:
//   0 default  metal/rough GGX
//   1 skin     wrap-around diffuse with a red-shifted falloff (cheap subsurface look), two GGX
//              specular lobes (oily sheen + broader lobe), F0 0.028
//   2 cloth    GGX + a soft sheen at grazing angles
// AgX filmic tonemapping. Mobile-friendly: no extra passes, a handful of texture reads.
#include "lit_common.hlsli"

float4 main(VsOut i) : SV_Target0 {
  const Instance inst = vk::RawBufferLoad<Instance>(g_push.instances + i.instance * 80, 4);
  const FrameData f = vk::RawBufferLoad<FrameData>(g_push.frame, 4);
  const float2 uv = i.uv;
  float3 albedo = inst.base_color;
  if (inst.texture != 0xFFFFFFFFu) {
    const float3 tex = sample_bindless(inst.texture, g_push.sampler_index, uv).rgb;
    if (inst.material == 1u) {
      // Skin: the tone comes from the DNA (base_color); the texture only adds detail around its
      // own average (its last mip), so any face takes any tone.
      const float3 avg = g_textures[NonUniformResourceIndex(inst.texture)]
                             .SampleLevel(g_samplers[NonUniformResourceIndex(g_push.sampler_index)], uv, 14.0)
                             .rgb;
      albedo *= clamp(tex / max(avg, 0.02), 0.0, 2.0);
    } else if (inst.material == 2u && any(inst.base_color < 0.99)) {
      // Cloth with a tint: the tint is the colour, the fabric adds its weave around its own average
      // (a white tint [1,1,1] shows the fabric's own colour: denim, leather).
      const float3 avg = g_textures[NonUniformResourceIndex(inst.texture)]
                             .SampleLevel(g_samplers[NonUniformResourceIndex(g_push.sampler_index)], uv, 14.0)
                             .rgb;
      albedo *= clamp(tex / max(avg, 0.02), 0.0, 2.0);
    } else {
      albedo *= tex;
    }
  }
  float rough = inst.roughness;
  if (inst.rough_texture != 0xFFFFFFFFu) rough *= sample_bindless(inst.rough_texture, g_push.sampler_index, uv).r * 1.6;
  rough = clamp(rough, 0.045, 1.0);
  const float3 ng = normalize(i.normal);
  float3 n = ng;
  if (inst.normal_texture != 0xFFFFFFFFu) {
    float3 tn = sample_bindless(inst.normal_texture, g_push.sampler_index, uv).xyz * 2.0 - 1.0;
    tn.xy *= 0.8;  // a little softer than the source
    n = perturb(ng, i.world, uv, normalize(tn));
  }
  const float3 v = normalize(g_push.camera_pos - i.world);
  const float3 l = normalize(f.key_dir);
  const float3 h = normalize(v + l);
  const float n_v = max(dot(n, v), 1e-4), n_l_raw = dot(n, l), n_l = saturate(n_l_raw);
  const float n_h = saturate(dot(n, h)), v_h = saturate(dot(v, h));
  const float3 key = f.key_color * f.key_intensity * key_shadow(f, i.world, ng, l);
  const float3 r = reflect(-v, n);
  float3 color = 0;

  if (inst.material == 1u) {
    // Skin. Diffuse: per-channel wrap (red light reaches further around the terminator, as light
    // scattered under the skin does); ambient from SH on a slightly flattened normal.
    const float3 wrap = float3(0.3, 0.14, 0.09);
    const float3 diff = saturate((n_l_raw + wrap) / (1.0 + wrap));
    const float3 spec_f0 = 0.028;
    const float3 fr = f_schlick(spec_f0, v_h);
    const float a1 = max(rough * 0.95, 0.2), a2 = max(rough * 1.5, 0.3);
    const float spec = 0.85 * d_ggx(n_h, a1 * a1) * v_smith(n_v, n_l, a1 * a1) + 0.15 * d_ggx(n_h, a2 * a2) * v_smith(n_v, n_l, a2 * a2);
    color = (albedo * diff * (1.0 - fr.x) / kPi + spec * fr * n_l) * key;
    const float3 amb_n = normalize(lerp(n, ng, 0.5));
    color += albedo * sh_irradiance(f, amb_n) * f.env_intensity;
    color += env_specular(f, r, a1) * env_brdf(spec_f0, a1, n_v) * f.env_intensity * 0.5;
  } else {
    const float a = rough * rough;
    const float metal = inst.metallic;
    const float3 f0 = lerp(0.04, albedo, metal);
    const float3 fr = f_schlick(f0, v_h);
    const float3 spec = d_ggx(n_h, a) * v_smith(n_v, n_l, a) * fr;
    const float3 diffuse = (1.0 - fr) * (1.0 - metal) * albedo / kPi;
    color = (diffuse + spec) * key * n_l;
    color += (1.0 - metal) * albedo * sh_irradiance(f, n) * f.env_intensity;
    color += env_specular(f, r, rough) * env_brdf(f0, rough, n_v) * f.env_intensity;
    if (inst.material == 2u) {
      // Cloth sheen: fibres catch light at grazing angles.
      const float sheen = pow(1.0 - n_v, 4.0) * 0.35;
      color += albedo * sheen * (sh_irradiance(f, n) * f.env_intensity + key * n_l * 0.25);
    }
  }
  return float4(agx(color * g_push.exposure), 1.0);
}
