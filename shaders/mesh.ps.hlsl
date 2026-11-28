// Basic metal/rough PBR (GGX + Smith + Schlick), one sun plus a sky/ground hemisphere ambient.
// The full lighting model (IBL, shadows, skin) arrives in M9.
#include "mesh.hlsli"

float d_ggx(float n_h, float a) {
  const float a2 = a * a;
  const float d = n_h * n_h * (a2 - 1.0) + 1.0;
  return a2 / (kPi * d * d);
}
float v_smith(float n_v, float n_l, float a) {  // height-correlated, includes 1/(4 n.v n.l)
  const float a2 = a * a;
  const float gv = n_l * sqrt(n_v * n_v * (1.0 - a2) + a2);
  const float gl = n_v * sqrt(n_l * n_l * (1.0 - a2) + a2);
  return 0.5 / max(gv + gl, 1e-5);
}
float3 f_schlick(float3 f0, float v_h) { return f0 + (1.0 - f0) * pow(1.0 - v_h, 5.0); }

float3 aces(float3 x) {  // Narkowicz fit
  return saturate((x * (2.51 * x + 0.03)) / (x * (2.43 * x + 0.59) + 0.14));
}

float4 main(VsOut i) : SV_Target0 {
  const Instance inst = vk::RawBufferLoad<Instance>(g_push.instances + i.instance * 80, 4);
  float3 albedo = inst.base_color;
  if (inst.texture != 0xFFFFFFFFu) albedo *= sample_bindless(inst.texture, g_push.sampler_index, i.uv).rgb;
  const float rough = clamp(inst.roughness, 0.045, 1.0);
  const float a = rough * rough;
  const float3 n = normalize(i.normal);
  const float3 v = normalize(g_push.camera_pos - i.world);
  const float3 l = normalize(g_push.sun_dir);
  const float3 h = normalize(v + l);
  const float n_v = max(dot(n, v), 1e-4), n_l = saturate(dot(n, l)), n_h = saturate(dot(n, h)), v_h = saturate(dot(v, h));
  const float3 f0 = lerp(float3(0.04, 0.04, 0.04), albedo, inst.metallic);
  const float3 f = f_schlick(f0, v_h);
  const float3 spec = d_ggx(n_h, a) * v_smith(n_v, n_l, a) * f;
  const float3 diffuse = (1.0 - f) * (1.0 - inst.metallic) * albedo / kPi;
  const float3 sun = float3(1.0, 0.95, 0.88) * 3.0;
  float3 color = (diffuse + spec) * sun * n_l;
  // Hemisphere ambient: sky above, ground bounce below; metals get a rough reflection of it.
  const float up = n.y * 0.5 + 0.5;
  const float3 ambient = lerp(float3(0.10, 0.09, 0.08), float3(0.25, 0.32, 0.45), up);
  const float3 f_amb = f0 + (max(1.0 - rough, f0) - f0) * pow(1.0 - n_v, 5.0);
  color += ambient * ((1.0 - f_amb) * (1.0 - inst.metallic) * albedo + f_amb * (1.0 - 0.5 * rough));
  // Output to an sRGB swapchain: tonemap in linear, the hardware applies the sRGB curve.
  return float4(aces(color * g_push.exposure), 1.0);
}
