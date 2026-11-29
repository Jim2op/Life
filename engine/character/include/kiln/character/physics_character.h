#pragma once

// IPhysicsCharacter (sub-plan 01 M8): the interface gameplay and the character runtime use to put a
// character's body into the physics world, whatever simulates it. kiln::character::Ragdoll (the M7
// active ragdoll on kiln::physics) implements it. Headless-safe: the server runs the same physics
// for gameplay outcomes (who fell, where they ended up).

#include <kiln/anim/skeleton.h>
#include <kiln/math/math.h>

#include <cstdint>

namespace kiln::physics {
class PhysicsWorld;
}

namespace kiln::character {

struct RagdollProxy;

class IPhysicsCharacter {
 public:
  virtual ~IPhysicsCharacter() = default;
  // Creates the bodies and joints at `model_pose` (one transform per skeleton joint).
  virtual bool spawn(physics::PhysicsWorld& world, const anim::Skeleton& skeleton, const RagdollProxy& proxy,
                     const math::Transform* model_pose, math::Vec3 velocity) = 0;
  virtual void despawn() = 0;
  virtual bool spawned() const = 0;
  // 0 = limp, 1 = full motor strength.
  virtual void set_strength(float strength) = 0;
  // Motors chase this model-space pose.
  virtual void drive_pose(const math::Transform* model_pose) = 0;
  // Impulse at a world point; returns the body part hit.
  virtual int32_t hit(math::Vec3 point, math::Vec3 impulse) = 0;
  // Blends physics into `anim_local` by per-bone weights (nullptr = all physics).
  virtual void pose(const math::Transform* anim_local, const float* weights, math::Transform* out_local,
                    math::Transform* scratch_model) const = 0;
  virtual bool at_rest(float speed) const = 0;
};

}  // namespace kiln::character
