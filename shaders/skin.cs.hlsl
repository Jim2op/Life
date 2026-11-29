// GPU morph targets + skinning (sub-plan 01 M5). One thread per vertex:
//   1. rest vertex (the character's shaped body, built on the CPU when its DNA changes)
//   2. + active morph targets (expressions): each vertex has its own list of (target, delta), so a
//      thread only reads its own deltas: no atomics, deterministic
//   3. linear-blend or dual-quaternion skinning with 4 weights
// Must match the CPU reference (engine/anim/src/skinning.cpp); tests/unit/render/test_skinning.cpp
// compares them.

struct Vertex {  // scalar layout, 32 bytes: must match shaders/mesh.hlsli Vertex and render::GpuVertex
  float3 position;
  float3 normal;
  float2 uv;
};

struct SkinPush {
  uint64_t rest;           // Vertex[]: shaped rest pose
  uint64_t skin;           // uint2 per vertex: 4 joint indices (u8), 4 weights (unorm8, sum 255)
  uint64_t joints;         // LBS: 3 float4 rows per joint (48 B); DQS: real, dual float4 (32 B)
  uint64_t out_vertices;   // Vertex[]
  uint64_t morph_ranges;   // uint2 per vertex (first entry, count); 0 = no morphs
  uint64_t morph_entries;  // 16 B each: target, dpos.xy (snorm16 x2), dpos.z + dnrm.x, dnrm.yz
  uint64_t morph_weights;  // float2 per target: weight * position_scale, weight * normal_scale
  uint vertex_count;
  uint mode;               // 0 = linear blend, 1 = dual quaternion
};
[[vk::push_constant]] SkinPush g_skin;

float snorm16(uint bits) {  // low 16 bits -> [-1, 1]
  const int v = int(bits << 16) >> 16;
  return max(float(v) / 32767.0, -1.0);
}

float3 quat_rot(float4 q, float3 v) {
  const float3 t = 2.0 * cross(q.xyz, v);
  return v + q.w * t + cross(q.xyz, t);
}

float4 quat_mul(float4 a, float4 b) {
  return float4(a.w * b.xyz + b.w * a.xyz + cross(a.xyz, b.xyz), a.w * b.w - dot(a.xyz, b.xyz));
}

[numthreads(64, 1, 1)] void main(uint3 id : SV_DispatchThreadID) {
  const uint v = id.x;
  if (v >= g_skin.vertex_count) return;
  Vertex vert = vk::RawBufferLoad<Vertex>(g_skin.rest + v * 32, 4);

  if (g_skin.morph_ranges != 0) {
    const uint2 range = vk::RawBufferLoad<uint2>(g_skin.morph_ranges + v * 8, 8);
    for (uint i = 0; i < range.y; ++i) {
      const uint4 e = vk::RawBufferLoad<uint4>(g_skin.morph_entries + (range.x + i) * 16, 16);
      const float2 w = vk::RawBufferLoad<float2>(g_skin.morph_weights + e.x * 8, 8);
      if (w.x == 0.0 && w.y == 0.0) continue;
      vert.position += float3(snorm16(e.y), snorm16(e.y >> 16), snorm16(e.z)) * w.x;
      vert.normal += float3(snorm16(e.z >> 16), snorm16(e.w), snorm16(e.w >> 16)) * w.y;
    }
  }

  const uint2 s = vk::RawBufferLoad<uint2>(g_skin.skin + v * 8, 4);
  float wts[4] = {float(s.y & 0xFF) / 255.0, float((s.y >> 8) & 0xFF) / 255.0, float((s.y >> 16) & 0xFF) / 255.0,
                  float(s.y >> 24) / 255.0};
  const uint jnt[4] = {s.x & 0xFF, (s.x >> 8) & 0xFF, (s.x >> 16) & 0xFF, s.x >> 24};

  Vertex o;
  o.uv = vert.uv;
  if (g_skin.mode == 0) {
    float3 p = 0, n = 0;
    [unroll] for (int k = 0; k < 4; ++k) {
      if (wts[k] == 0.0) continue;
      const uint64_t base = g_skin.joints + uint64_t(jnt[k]) * 48;
      const float4 r0 = vk::RawBufferLoad<float4>(base, 16);
      const float4 r1 = vk::RawBufferLoad<float4>(base + 16, 16);
      const float4 r2 = vk::RawBufferLoad<float4>(base + 32, 16);
      const float4 pp = float4(vert.position, 1.0);
      const float4 nn = float4(vert.normal, 0.0);
      p += float3(dot(r0, pp), dot(r1, pp), dot(r2, pp)) * wts[k];
      n += float3(dot(r0, nn), dot(r1, nn), dot(r2, nn)) * wts[k];
    }
    o.position = p;
    const float l = length(n);
    o.normal = l > 1e-12 ? n / l : vert.normal;
  } else {
    const float4 first = vk::RawBufferLoad<float4>(g_skin.joints + uint64_t(jnt[0]) * 32, 16);
    float4 r = 0, d = 0;
    [unroll] for (int k = 0; k < 4; ++k) {
      float w = wts[k];
      if (w == 0.0) continue;
      const uint64_t base = g_skin.joints + uint64_t(jnt[k]) * 32;
      const float4 jr = vk::RawBufferLoad<float4>(base, 16);
      const float4 jd = vk::RawBufferLoad<float4>(base + 16, 16);
      if (dot(jr, first) < 0.0) w = -w;  // same hemisphere: shortest blend
      r += jr * w;
      d += jd * w;
    }
    const float inv = 1.0 / length(r);
    r *= inv;
    d *= inv;
    const float4 tq = quat_mul(d, float4(-r.xyz, r.w));  // d * conj(r)
    o.position = quat_rot(r, vert.position) + 2.0 * tq.xyz;
    o.normal = quat_rot(r, vert.normal);
  }
  vk::RawBufferStore<Vertex>(g_skin.out_vertices + v * 32, o, 4);
}
