// Dev UI (Dear ImGui) through the bindless pipeline: vertices pulled by buffer device address.
#include "ui.hlsli"

UiOut main(uint vid : SV_VertexID) {
  const UiVertex v = vk::RawBufferLoad<UiVertex>(g_ui.vertices + vid * 20, 4);
  UiOut o;
  o.position = float4(v.pos * g_ui.scale + g_ui.translate, 0.0, 1.0);
  o.uv = v.uv;
  const float4 c = float4(v.col & 0xFF, (v.col >> 8) & 0xFF, (v.col >> 16) & 0xFF, v.col >> 24) / 255.0;
  o.color = float4(pow(c.rgb, 2.2), c.a);  // ImGui colours are sRGB; the swapchain applies the curve
  return o;
}
