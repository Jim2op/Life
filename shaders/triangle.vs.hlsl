// M2 first triangle: positions and colours from SV_VertexID, no buffers.
struct VsOut {
  float4 position : SV_Position;
  float3 color : COLOR0;
};

VsOut main(uint id : SV_VertexID) {
  const float2 pos[3] = {float2(0.0, 0.6), float2(-0.6, -0.6), float2(0.6, -0.6)};
  const float3 col[3] = {float3(1, 0.1, 0.1), float3(0.1, 1, 0.1), float3(0.1, 0.2, 1)};
  VsOut o;
  o.position = float4(pos[id], 0.5, 1.0);
  o.color = col[id];
  return o;
}
