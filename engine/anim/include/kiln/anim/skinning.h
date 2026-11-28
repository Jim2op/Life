#pragma once

// CPU reference skinning and morphs. The GPU versions (compute/vertex shaders, waiting on the
// Vulkan SDK) must match these within tolerance; tests compare against them.

#include <kiln/asset/format.h>
#include <kiln/math/math.h>

#include <cstdint>

namespace kiln::anim {

struct SkinVertex {
  math::Vec3 position;
  math::Vec3 normal;
  uint8_t joints[4];
  float weights[4];  // sum 1
};

// Linear blend skinning with skinning matrices (model * inverse bind).
void skin_lbs(const SkinVertex* in, uint32_t count, const math::Mat4* matrices, math::Vec3* out_pos, math::Vec3* out_nrm);

// Dual-quaternion skinning (no volume loss on twisting joints; rigid transforms only, no scale).
struct DualQuat {
  math::Quat real;
  math::Quat dual;
  static DualQuat from_transform(const math::Quat& rotation, math::Vec3 translation);
};
DualQuat dual_quat_from_matrix(const math::Mat4& m);  // rigid part of a skinning matrix
void skin_dqs(const SkinVertex* in, uint32_t count, const DualQuat* joints, math::Vec3* out_pos, math::Vec3* out_nrm);

// Applies weighted sparse morph targets: pos[v] += sum(weight_t * delta_t[v]).
struct MorphInput {
  const asset::MorphTarget* targets;
  const asset::MorphDelta* deltas;
  uint32_t target_count;
};
void apply_morphs(const MorphInput& morphs, const float* weights, math::Vec3* positions, math::Vec3* normals);

}  // namespace kiln::anim
