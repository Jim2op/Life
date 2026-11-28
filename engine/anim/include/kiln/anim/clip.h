#pragma once

#include <kiln/anim/skeleton.h>

namespace kiln::anim {

// A uniformly sampled animation clip. Built from a cooked .kanim (AnimView) or procedurally.
class Clip {
 public:
  explicit Clip(core::Allocator& allocator = core::default_allocator());

  bool load(const asset::AnimView& view);
  void create(uint32_t joint_count, uint32_t frame_count, float sample_rate, bool looping);
  Transform& key(uint32_t frame, uint32_t joint) { return keys_[size_t{frame} * joints_ + joint]; }
  const Transform& key(uint32_t frame, uint32_t joint) const { return keys_[size_t{frame} * joints_ + joint]; }

  uint32_t joint_count() const { return joints_; }
  uint32_t frame_count() const { return frames_; }
  float duration() const { return frames_ > 1 ? static_cast<float>(frames_ - 1) / rate_ : 0.0f; }
  bool looping() const { return looping_; }

  // Samples at `time` seconds (wrapped if looping, clamped otherwise), interpolating between keys.
  void sample(float time, Transform* out) const;

  // Root motion between two times (wrap-aware for looping clips): translation delta of `root_joint`
  // in the clip's space, and its yaw change. Use with strip_root_motion() on the sampled pose.
  math::Vec3 root_delta(uint32_t root_joint, float from, float to) const;

 private:
  core::Array<Transform> keys_;
  uint32_t joints_ = 0;
  uint32_t frames_ = 0;
  float rate_ = 30.0f;
  bool looping_ = false;
};

// Removes the root joint's horizontal (XZ) translation from a pose, keeping its height, so the
// character controller can move the entity by root_delta() instead.
void strip_root_motion(Transform* pose, uint32_t root_joint, const Transform& rest_root);

}  // namespace kiln::anim
