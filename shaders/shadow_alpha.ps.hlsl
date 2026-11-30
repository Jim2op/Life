// Alpha-tested shadow depth for hair cards, brows and lashes (sub-plan 01 M10 / photoreal upgrade):
// the same coverage test as the opaque hair pass (>= 0.5), so the hair's shadow has its real shape
// (strands, partings, a fringe over the forehead) instead of none at all. Depth only, no colour.
#include "lit_common.hlsli"

void main(VsOut i) {
  const Instance inst = vk::RawBufferLoad<Instance>(g_push.instances + i.instance * 80, 4);
  if (inst.texture != 0xFFFFFFFFu && sample_bindless(inst.texture, g_push.sampler_index, i.uv).a < 0.5) discard;
}
