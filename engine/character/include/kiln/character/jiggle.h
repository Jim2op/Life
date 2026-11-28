#pragma once

// Soft-tissue jiggle (sub-plan 01 M7b / §4 "Secondary motion"). Each region is a damped spring
// hanging off a parent bone, driven by that bone's motion: a heavier, softer body moves more and
// settles slower. All characters' springs are stepped together in packed arrays at a fixed rate
// (deterministic, no allocation after setup). Output: a world-space offset per region, which the
// skinning applies to the region's jiggle bone (the rig's jiggle bones arrive with M8's skeleton).
//
// Placement note: the plan lists this under kiln::physics; it lives in kiln::character because it
// is driven by skeleton bones and physics must not depend on animation.

#include <kiln/anim/skeleton.h>
#include <kiln/core/array.h>
#include <kiln/math/math.h>

#include <cstdint>

namespace kiln::character {

enum class JiggleRegion : uint8_t {
  ChestL, ChestR, Belly, GluteL, GluteR, ThighL, ThighR, UpperArmL, UpperArmR, CheekL, CheekR, Count
};

enum class JiggleLod : uint8_t {
  Full,  // 3D springs on every region
  Mid,   // vertical-only springs (cheap), side motion fades out
  Off,   // offsets fade to zero (no pop when switching)
};

// Body description the springs are derived from (M8 fills this from the DNA body sliders).
struct JiggleBody {
  float fat = 0.2f;         // 0..1
  float muscle = 0.5f;      // 0..1 (firmer)
  float chest_size = 0.5f;  // 0..1
  float glute_size = 0.5f;
  float belly_size = 0.3f;
  float age = 30.0f;        // years: older tissue is softer
  float height_scale = 1.0f;
};

// Clothing support per region, 0 (none) .. 1 (e.g. a sports top on the chest, tight jeans on thighs).
struct JiggleSupport {
  float region[static_cast<int>(JiggleRegion::Count)] = {};
};

struct JiggleParams {  // per region, derived once (not per frame)
  float frequency;   // Hz
  float damping;     // damping ratio
  float limit;       // max offset (m)
  bool enabled;
};

// Derives spring parameters for each region from the body and clothing.
void jiggle_params(const JiggleBody& body, const JiggleSupport& support, JiggleParams out[static_cast<int>(JiggleRegion::Count)]);

using JiggleHandle = uint32_t;

class JiggleSystem {
 public:
  explicit JiggleSystem(core::Allocator& allocator = core::default_allocator());

  // Adds a character. `skeleton` must contain the parent bones by name (spine_03, spine_01,
  // pelvis, thigh_l/r, upperarm_l/r, head). `model_pose` is its current model-space pose.
  JiggleHandle add(const anim::Skeleton& skeleton, const JiggleBody& body, const JiggleSupport& support,
                   const math::Transform* model_pose);
  void set_lod(JiggleHandle h, JiggleLod lod);
  void set_support(JiggleHandle h, const JiggleSupport& support);

  // Feeds the character's new pose (call once per frame per character before update()).
  void set_pose(JiggleHandle h, const math::Transform* model_pose);
  // Steps every character by `dt` (fixed 120 Hz substeps inside).
  void update(float dt);

  // World-space offset of a region from its rest attachment point.
  math::Vec3 offset(JiggleHandle h, JiggleRegion r) const;
  float limit(JiggleHandle h, JiggleRegion r) const;
  uint32_t character_count() const { return characters_; }

 private:
  static constexpr uint32_t kRegions = static_cast<uint32_t>(JiggleRegion::Count);
  void substep(float h);

  // Packed per point (character * kRegions + region).
  core::Array<int32_t> parent_bone_;
  core::Array<math::Vec3> rest_local_;     // attachment point in the parent bone's space
  core::Array<math::Vec3> anchor_;         // attachment point in world (this frame)
  core::Array<math::Vec3> anchor_prev_;    // previous frame (interpolated across substeps)
  core::Array<math::Vec3> pos_, vel_;      // simulated point
  core::Array<float> k_, c_, limit_, fade_;
  core::Array<uint8_t> enabled_;
  core::Array<JiggleLod> lod_;             // per character
  core::Array<JiggleBody> body_;
  uint32_t characters_ = 0;
  float accumulator_ = 0.0f;
  float frame_dt_ = 0.0f;
};

}  // namespace kiln::character
