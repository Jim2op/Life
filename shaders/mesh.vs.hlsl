// Vertex pulling through buffer device addresses (no vertex input state).
#include "mesh.hlsli"

VsOut main(uint vid : SV_VertexID, uint iid : SV_InstanceID) {
  const Vertex v = vk::RawBufferLoad<Vertex>(g_push.vertices + vid * 32, 4);
  const Instance inst = vk::RawBufferLoad<Instance>(g_push.instances + iid * 80, 4);
  VsOut o;
  o.world = quat_rotate(inst.rotation, v.position * inst.scale) + inst.offset;
  o.position = mul(g_push.view_proj, float4(o.world, 1.0));
  o.normal = quat_rotate(inst.rotation, v.normal / inst.scale);  // inverse-transpose for non-uniform scale
  o.uv = v.uv * inst.uv_scale;
  o.instance = iid;
  return o;
}
