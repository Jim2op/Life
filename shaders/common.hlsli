// Shared shader declarations: the bindless set (engine/rhi/include/kiln/rhi/bindless.h) and helpers.
#ifndef KILN_COMMON_HLSLI
#define KILN_COMMON_HLSLI

[[vk::binding(0, 0)]] Texture2D g_textures[];
[[vk::binding(1, 0)]] SamplerState g_samplers[];
[[vk::binding(2, 0)]] RWTexture2D<float4> g_storage[];

static const float kPi = 3.14159265358979f;

float4 sample_bindless(uint texture, uint sampler_index, float2 uv) {
  return g_textures[NonUniformResourceIndex(texture)].Sample(g_samplers[NonUniformResourceIndex(sampler_index)], uv);
}

#endif
