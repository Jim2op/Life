// Mesh pass push constants and vertex layout (must match apps/sandbox/src/scene.cpp).
#ifndef KILN_MESH_HLSLI
#define KILN_MESH_HLSLI
#include "common.hlsli"

struct Vertex {  // scalar layout, 32 bytes
  float3 position;
  float3 normal;
  float2 uv;
};

struct Instance {  // scalar layout, 80 bytes
  float3 offset;
  float roughness;
  float4 rotation;  // quaternion (x, y, z, w)
  float3 scale;
  float metallic;
  float3 base_color;
  uint texture;     // bindless index, 0xFFFFFFFF = none
  float uv_scale;
  uint normal_texture;  // bindless index, 0xFFFFFFFF = none (lit.ps)
  uint rough_texture;   // bindless index, 0xFFFFFFFF = none (lit.ps)
  uint material;        // 0 default, 1 skin, 2 cloth (lit.ps)
};

float3 quat_rotate(float4 q, float3 v) {
  const float3 t = 2.0 * cross(q.xyz, v);
  return v + q.w * t + cross(q.xyz, t);
}

struct MeshPush {
  float4x4 view_proj;
  uint64_t vertices;   // device address of Vertex[]
  uint64_t instances;  // device address of Instance[]
  float3 camera_pos;
  uint sampler_index;
  float3 sun_dir;      // towards the sun
  float exposure;
  uint64_t frame;      // device address of the lit pass's FrameData (lit.ps.hlsl); 0 for mesh.ps
};
[[vk::push_constant]] MeshPush g_push;

struct VsOut {
  float4 position : SV_Position;
  float3 world : TEXCOORD0;
  float3 normal : TEXCOORD1;
  float2 uv : TEXCOORD2;
  nointerpolation uint instance : TEXCOORD3;
};
#endif
