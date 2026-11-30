#include "ui.hlsli"

float4 main(UiOut i) : SV_Target0 { return i.color * sample_bindless(g_ui.texture, g_ui.sampler_index, i.uv); }
