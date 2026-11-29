#pragma once

// Skeleton fitter (sub-plan 01 M8). Headless-safe: the server needs fitted skeletons for hit boxes
// and the physics proxy.
//
// The cooked rig (.krig) stores every joint and socket as a base position plus one delta per morph
// target that moves it. Fitting a character is position = base + sum(weight * delta), using the same
// morph weights as the body (ShapeModel), so joints follow height, limb-length and every other
// slider exactly. The rig contract keeps rest rotations identity in model space, so the fitted
// skeleton's local rest transforms are pure translations (child - parent) and animations retarget
// unchanged: body shape changes joint positions only, never the hierarchy or orientations.

#include <kiln/anim/skeleton.h>
#include <kiln/asset/views.h>
#include <kiln/core/array.h>
#include <kiln/math/math.h>

#include <cstdint>

namespace kiln::character {

class SkeletonFitter {
 public:
  explicit SkeletonFitter(core::Allocator& allocator = core::default_allocator());

  // `rig` must outlive the fitter. `morph_names`: the body mesh's morph StringIds (mesh order), the
  // same list the ShapeModel uses. Rig deltas whose morph isn't in the mesh are counted in missing().
  bool init(const asset::RigView& rig, const uint64_t* morph_names, uint32_t morph_count);

  uint32_t joint_count() const { return rig_ ? rig_->joint_count() : 0; }
  uint32_t socket_count() const { return rig_ ? rig_->socket_count() : 0; }
  uint32_t missing() const { return missing_; }

  // Model-space joint and socket positions for these morph weights (either output may be null).
  void fit(const float* weights, math::Vec3* joints, math::Vec3* sockets) const;
  // Fitted skeleton: names and hierarchy from the rig, local rest = translation to the parent,
  // identity rotation and unit scale; inverse bind matrices computed. `joints` (optional) receives
  // the model-space positions.
  void build_skeleton(const float* weights, anim::Skeleton& out, math::Vec3* joints = nullptr) const;
  // A socket's offset from its joint in the joint's (identity-rotation) frame.
  math::Vec3 socket_offset(uint32_t socket, const math::Vec3* joints, const math::Vec3* sockets) const;

 private:
  const asset::RigView* rig_ = nullptr;
  core::Array<int32_t> delta_morph_;  // per rig delta: mesh morph index or -1
  uint32_t morph_count_ = 0;
  uint32_t missing_ = 0;
};

}  // namespace kiln::character
