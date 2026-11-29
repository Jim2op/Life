#pragma once

// Ragdolls and active ragdolls (sub-plan 01 M7). Headless-safe: the server simulates ragdolls too
// (their gameplay outcome is authoritative there; the exact motion is visual on clients).
//
// A ragdoll is a set of rigid bodies (one per main bone) joined by limited joints with pose motors.
// Bone <-> body: body_pose = bone_model_pose * body_from_bone (a fixed offset measured in the rest
// pose). The physics proxy (which bodies, shapes, masses, limits, motor strengths) is data; M8's
// proxy builder makes it per character from the DNA, build_test_proxy() makes one for the
// procedural test humanoid.

#include <kiln/anim/skeleton.h>
#include <kiln/character/physics_character.h>
#include <kiln/core/array.h>
#include <kiln/physics/world.h>

#include <cstdint>

namespace kiln::character {

using math::Transform;
using math::Vec3;

struct RagdollPart {
  uint32_t bone = 0;           // skeleton joint this body follows
  int32_t parent = -1;         // parent part (-1 for the root, the pelvis)
  physics::ShapeDesc shape;
  Transform body_from_bone;    // body pose relative to the bone's model pose (no scale)
  float mass = 1.0f;
  // Joint to the parent part, placed at this bone's origin. X of the joint frame points along the
  // bone (twist axis) for swing-twist joints, and along the hinge axis for hinges.
  physics::JointType joint = physics::JointType::SwingTwist;
  math::Quat joint_frame = math::Quat::identity();  // joint frame orientation in model space (rest pose)
  float swing_limit = 0.5f;
  float twist_min = -0.5f, twist_max = 0.5f;
  float motor_torque = 100.0f;  // max N*m at full muscle
};

struct RagdollProxy {
  explicit RagdollProxy(core::Allocator& allocator = core::default_allocator()) : parts(allocator) {}
  core::Array<RagdollPart> parts;
  float total_mass() const;
};

// Test-rig proxy (16 bodies). `mass_scale` scales mass and motor strength; `thickness` scales the
// capsule/box radii (heavier bodies are thicker). Expects build_test_humanoid()'s skeleton.
void build_test_proxy(const anim::Skeleton& skeleton, float total_mass, float thickness, RagdollProxy& out);

enum class Facing : uint8_t { Up, Down, Side };

// The M7 active ragdoll; implements IPhysicsCharacter (M8).
class Ragdoll final : public IPhysicsCharacter {
 public:
  explicit Ragdoll(core::Allocator& allocator = core::default_allocator());
  ~Ragdoll() override;
  Ragdoll(const Ragdoll&) = delete;
  Ragdoll& operator=(const Ragdoll&) = delete;

  // Creates bodies + joints matching `model_pose` (one transform per skeleton joint), moving at
  // `velocity`. Ragdoll parts use `layer` and collide with `mask`.
  bool create(physics::PhysicsWorld& world, const anim::Skeleton& skeleton, const RagdollProxy& proxy,
              const Transform* model_pose, Vec3 velocity, uint32_t layer = 2, uint32_t mask = 0xFFFFFFFFu);
  void destroy();
  bool created() const { return world_ != nullptr; }

  // Muscle: 0 = limp (pure ragdoll), 1 = full motor strength.
  void set_muscle(float strength);
  // One part's joint only (e.g. arms stay firm for a brace while the rest goes slack).
  void set_part_muscle(uint32_t part, float strength);
  // Pose matching: motors chase this model-space pose (one transform per skeleton joint).
  void drive_to(const Transform* target_model_pose);
  // "Hand of god" on the pelvis: pulls the root body to the target pelvis pose each step
  // (stand-in for the balance controller of M7c). stiffness in 1/s; 0 disables.
  void set_root_drive(float stiffness) { root_drive_ = stiffness; }
  // Call before each physics step (applies the root drive).
  void pre_step(float dt);

  // Hit reaction: impulse at a world point, applied to the nearest part. Returns that part.
  int32_t apply_hit(Vec3 point, Vec3 impulse);

  // Pose output. Bones with a part take the body pose blended with `anim_local` by `weights[bone]`
  // (0 = animation, 1 = physics; nullptr = all physics); other bones keep their animated local.
  void read_pose(const Transform* anim_local, const float* weights, Transform* out_local, Transform* scratch_model) const;

  bool settled(float speed = 0.05f) const;  // every body slower than `speed` (m/s, rad/s)

  // IPhysicsCharacter
  bool spawn(physics::PhysicsWorld& world, const anim::Skeleton& skeleton, const RagdollProxy& proxy,
             const Transform* model_pose, Vec3 velocity) override {
    return create(world, skeleton, proxy, model_pose, velocity);
  }
  void despawn() override { destroy(); }
  bool spawned() const override { return created(); }
  void set_strength(float strength) override { set_muscle(strength); }
  void drive_pose(const Transform* model_pose) override { drive_to(model_pose); }
  int32_t hit(Vec3 point, Vec3 impulse) override { return apply_hit(point, impulse); }
  void pose(const Transform* anim_local, const float* weights, Transform* out_local,
            Transform* scratch_model) const override {
    read_pose(anim_local, weights, out_local, scratch_model);
  }
  bool at_rest(float speed) const override { return settled(speed); }
  Facing facing() const;                    // lying on its back (Up), front (Down) or side
  Vec3 root_position() const;

  uint32_t part_count() const { return static_cast<uint32_t>(parts_.size()); }
  physics::BodyId body(uint32_t part) const { return bodies_[part]; }
  physics::JointId joint(uint32_t part) const { return joints_[part]; }  // invalid for the root
  const RagdollPart& part(uint32_t i) const { return parts_[i]; }
  // Largest angle between the current and the driven relative joint rotation (pose-matching error).
  float max_pose_error() const;
  float pose_error(uint32_t part) const;  // 0 for the root

 private:
  physics::PhysicsWorld* world_ = nullptr;
  const anim::Skeleton* skeleton_ = nullptr;
  core::Array<RagdollPart> parts_;
  core::Array<physics::BodyId> bodies_;
  core::Array<physics::JointId> joints_;
  core::Array<int32_t> part_of_bone_;
  core::Array<uint32_t> filtered_;  // part pairs (i, k) with collision disabled, removed on destroy
  core::Array<math::Quat> targets_;  // per part: driven relative rotation
  Transform root_target_;
  bool has_root_target_ = false;
  float root_drive_ = 0.0f;
  float muscle_ = 0.0f;
};

// Get-up: blends from a captured ragdoll pose to the animation over `duration` seconds with a
// smooth ease. `from_local` is the pose read when the ragdoll settled.
void get_up_blend(const Transform* from_local, const Transform* anim_local, uint32_t count, float t, float duration,
                  Transform* out_local);

}  // namespace kiln::character
