#pragma once

// Procedural reactions (sub-plan 01 M7c): hits, pushes and falls generated at run time instead of
// canned clips, so no two are the same.
//
// Split of work:
//  - physics (the active ragdoll) gives the local response: the struck part really moves and the
//    motors pull it back;
//  - this controller handles the whole body's momentum with a linear-inverted-pendulum balance
//    model: an impact adds impulse / mass to the body's velocity; the capture point (where the body
//    would have to step to stop) decides between absorbing in place, recovery steps (procedural
//    foot placement with IK), or falling with reflexes (arm brace, head tuck). A leg hit drops the
//    character to a knee.
//  - seeded variation (reaction delay, step timing/length, motor gains, brace angles) so identical
//    hits still differ, while the same seed and inputs replay exactly.
// Gameplay outcomes (fell or not, final position) are what the server keeps authoritative; the
// detailed motion is visual.

#include <kiln/character/ragdoll.h>

#include <cstdint>

namespace kiln::character {

// How the body reacts, derived from the DNA (M8) / preset: mass, muscle, age, height.
struct Physicality {
  float mass = 75.0f;           // kg
  float height_scale = 1.0f;    // 1 = 1.75 m
  float strength = 0.5f;        // 0..1 muscle
  float balance_skill = 0.5f;   // 0..1 (athletes recover more; drunk/injured less, later)
  float reaction_delay = 0.12f; // s before the body responds
};

enum class ReactionState : uint8_t { Standing, Stepping, Falling, Down, Kneeling };

struct ReactionStats {
  uint32_t steps = 0;
  float step_distance = 0.0f;  // total distance the feet travelled (m)
  bool fell = false;
  bool braced = false;         // arms reached forward before the chest hit the ground
};

class ReactionController {
 public:
  // `stand_model`: the standing pose (model space) the character returns to. The ragdoll must be
  // created in that pose. `origin` is where the character stands (pelvis offset is taken from the pose).
  void init(Ragdoll& ragdoll, physics::PhysicsWorld& world, const anim::Skeleton& skeleton, const Transform* stand_model,
            const Physicality& body, uint64_t seed);

  // An impact (bullet, punch, shove, ...) at a world point. Applies the impulse to the nearest
  // ragdoll part and to the body's momentum. `duration` > 0 spreads it as a push over that time.
  void impact(Vec3 point, Vec3 impulse);

  // Call once per frame before the physics step.
  void update(float dt);

  ReactionState state() const { return state_; }
  const ReactionStats& stats() const { return stats_; }
  Vec3 capture_point() const;
  Vec3 planted_foot(int f) const { return feet_[f].planted; }
  Vec3 measured_foot(int f) const;  // the foot bone's world position from the ragdoll
  Vec3 body_velocity() const { return velocity_; }

 private:
  struct Foot {
    Vec3 planted;    // where it stands (world)
    Vec3 from, to;   // swing start / target
    float t = -1.0f; // swing progress 0..1, -1 when planted
  };
  float random();  // [0, 1)
  void build_drive_pose(float dt);
  void start_fall();
  void start_kneel(bool left_leg);
  Vec3 support_center() const;
  bool inside_support(Vec3 p) const;

  Ragdoll* ragdoll_ = nullptr;
  physics::PhysicsWorld* world_ = nullptr;
  const anim::Skeleton* skel_ = nullptr;
  core::Array<Transform> stand_local_{core::default_allocator()};
  core::Array<Transform> drive_local_{core::default_allocator()};
  core::Array<Transform> drive_model_{core::default_allocator()};
  Physicality body_;
  uint64_t rng_ = 1;
  ReactionState state_ = ReactionState::Standing;
  ReactionStats stats_;

  Vec3 pelvis_{0, 0, 0};     // controller's pelvis position (world)
  float pelvis_height_ = 0;  // standing pelvis height
  Vec3 velocity_{0, 0, 0};   // whole-body horizontal velocity
  Foot feet_[2];             // 0 = left, 1 = right
  float delay_ = 0.0f;       // remaining reaction delay
  float step_time_ = 0.35f;
  float time_ = 0.0f;
  float kneel_ = 0.0f;       // 0..1 kneel blend
  bool kneel_left_ = true;
  Vec3 fall_dir_{0, 0, 1};
  float brace_ = 0.0f;       // 0..1 arm brace blend
  float brace_spread_ = 0.0f;  // seeded: how high the arms reach
  Vec3 fall_local_{0, 0, 1};   // fall direction in the body's frame
  math::Quat stand_facing_ = math::Quat::identity();
  math::Quat stand_foot_model_[2] = {math::Quat::identity(), math::Quat::identity()};
  bool backward_ = false;
  float fall_t_ = 0.0f;        // time since the fall started
  float relax_ = 0.0f;         // 0..1 after landing: tension drains away
  float settle_t_ = 0.0f;      // how long the body has been still
  float still_t_ = 0.0f;       // how long the standing body has been at rest
  float arm_muscle_ = 1.0f, slack_muscle_ = 0.35f;
  // Flinch reflex after each impact: a seeded, decaying posture change (head turns away,
  // shoulders hunch, torso twists) so even near-identical hits look different.
  float flinch_ = 0.0f;      // 0..1, decays
  float flinch_axis_[6] = {};  // neck yaw/pitch, spine twist/bend, shoulder l/r (rad at full flinch)
  // joint indices
  int32_t pelvis_j_ = -1, neck_j_ = -1, spine_j_ = -1, clavicle_[2] = {-1, -1}, thigh_[2] = {-1, -1}, calf_[2] = {-1, -1}, foot_[2] = {-1, -1};
  int32_t upperarm_[2] = {-1, -1}, lowerarm_[2] = {-1, -1};
};

}  // namespace kiln::character
