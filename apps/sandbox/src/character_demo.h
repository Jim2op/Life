#pragma once

// Character demo (`--scene character`): the procedural test humanoid as an active ragdoll driven by
// the M7c reaction controller. Shove it and it absorbs, steps, or falls with an arm brace, lies
// still, then gets back up (pose-matched blend) and stands again.
//
// Keys: 1 light shove, 2 medium shove, 3 heavy shove, 4 kick to the shin, 5 random hit,
//       R reset. Shoves come from the camera's direction.
// `--demo-script` plays a fixed sequence instead (for screenshots and the automated test).
//
// Until the MakeHuman body arrives (M8) the character is drawn as its physics body parts
// (capsules and boxes): what you see is exactly what the physics simulates.

#include <kiln/anim/clip.h>
#include <kiln/anim/skeleton.h>
#include <kiln/character/ragdoll.h>
#include <kiln/character/reaction.h>
#include <kiln/physics/world.h>

#include <vector>

namespace kiln::sandbox {

struct DemoPart {
  math::Transform pose;  // world pose of the shape
  physics::ShapeDesc shape;
};

enum class DemoHit { Light, Medium, Heavy, Kick, Random };

class CharacterDemo {
 public:
  bool init(uint64_t seed);
  void shutdown();

  // One fixed 1/60 s step. `push_dir` is the horizontal direction shoves travel (from the camera).
  void step(math::Vec3 push_dir);
  void hit(DemoHit kind, math::Vec3 push_dir);
  void reset();
  // The fixed `--demo-script` sequences: 0 = the full tour, 1 = shin kick only.
  void run_script(uint64_t frame, math::Vec3 push_dir, int script = 0);

  uint32_t part_count() const { return static_cast<uint32_t>(proxy_.parts.size()); }
  const physics::ShapeDesc& part_shape(uint32_t i) const { return proxy_.parts[i].shape; }
  void part_pose(uint32_t i, math::Transform& out) const;
  math::Vec3 focus() const;  // where the camera should look
  const char* state_name() const;

 private:
  void spawn(math::Vec3 root_xz, float yaw);
  void start_get_up();

  physics::PhysicsWorld world_;
  anim::Skeleton skel_;
  anim::Clip idle_;
  character::RagdollProxy proxy_;
  character::Ragdoll ragdoll_;
  character::ReactionController ctl_;
  std::vector<math::Transform> stand_local_, stand_model_, scratch_model_;
  std::vector<math::Transform> getup_from_, getup_to_, getup_local_, getup_model_;
  uint64_t seed_ = 1;
  uint32_t rng_ = 1;
  float down_time_ = 0.0f;
  float getup_t_ = -1.0f;  // >= 0 while blending up from the ground
  math::Vec3 getup_xz_{0, 0, 0};
  float getup_yaw_ = 0.0f;
  bool alive_ = false;
  uint64_t frames_ = 0;
  character::ReactionState last_state_ = character::ReactionState::Standing;
};

}  // namespace kiln::sandbox
