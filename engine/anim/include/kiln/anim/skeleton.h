#pragma once

// Runtime skeleton and pose helpers. Headless-safe: the server also poses skeletons (hit boxes).
// A pose is an array of local joint transforms (TRS), one per joint, parents before children.

#include <kiln/asset/views.h>
#include <kiln/core/array.h>
#include <kiln/math/math.h>

#include <cstdint>

namespace kiln::anim {

using math::Transform;

class Skeleton {
 public:
  explicit Skeleton(core::Allocator& allocator = core::default_allocator());

  // Removes every joint (keeps capacity), so a skeleton can be refitted in place.
  void clear();
  // Joints must be added parents-first (parent < index), as in cooked skeletons.
  uint32_t add_joint(uint64_t name, int32_t parent, const Transform& rest);
  // Copies a cooked skeleton. Inverse bind matrices come from the file.
  bool load(const asset::SkeletonView& view);
  // Recomputes inverse bind matrices from the rest pose (for procedural skeletons).
  void compute_inverse_bind();

  uint32_t joint_count() const { return static_cast<uint32_t>(parents_.size()); }
  int32_t parent(uint32_t j) const { return parents_[j]; }
  const Transform& rest(uint32_t j) const { return rest_[j]; }
  const Transform* rest_pose() const { return rest_.data(); }
  const math::Mat4& inverse_bind(uint32_t j) const { return inverse_bind_[j]; }
  uint64_t name(uint32_t j) const { return names_[j]; }
  int32_t find(uint64_t name) const;

 private:
  core::Array<int32_t> parents_;
  core::Array<uint64_t> names_;
  core::Array<Transform> rest_;
  core::Array<math::Mat4> inverse_bind_;
};

// Local -> model space (model = parent_model * local). `out` has joint_count entries.
void local_to_model(const Skeleton& skeleton, const Transform* local, Transform* model);
// Skinning matrices for the GPU or CPU skinning: model * inverse_bind.
void skinning_matrices(const Skeleton& skeleton, const Transform* model, math::Mat4* out);

// ---- Blending ----

// out = lerp(a, b, w) per joint (slerp-quality nlerp on rotations, shortest path).
void blend(const Transform* a, const Transform* b, float w, uint32_t count, Transform* out);
// As blend(), with a per-joint weight multiplier (0 keeps a, 1 takes b): upper-body layers etc.
void blend_masked(const Transform* a, const Transform* b, float w, const float* mask, uint32_t count, Transform* out);
// delta = pose relative to reference (for additive layers): rotation r_ref^-1 * r, translation t - t_ref, scale s / s_ref.
void make_additive(const Transform* pose, const Transform* reference, uint32_t count, Transform* delta);
// base += delta * w (rotation base * slerp(identity, delta, w), translation + delta*w, scale * lerp(1, delta, w)).
void apply_additive(Transform* base, const Transform* delta, float w, uint32_t count, const float* mask = nullptr);

// Rotation-only retargeting: keeps the target skeleton's rest translations (its proportions) and
// takes rotations from the source pose; the root translation is scaled by the height ratio.
// Body shape only moves joint positions, never rest orientations, so this is exact for our rigs.
void retarget(const Skeleton& source, const Transform* source_pose, const Skeleton& target, float height_ratio,
              Transform* target_pose);

}  // namespace kiln::anim
