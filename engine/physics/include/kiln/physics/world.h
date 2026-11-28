#pragma once

// kiln::physics rigid-body world (M6). Our own engine (sub-plan 01 §1), headless-safe, deterministic:
// the same inputs give bit-identical results on the same build, whatever the thread count.

#include <kiln/core/array.h>
#include <kiln/core/hash_map.h>
#include <kiln/core/jobs.h>
#include <kiln/physics/broadphase.h>
#include <kiln/physics/collide.h>

#include <cstdint>

namespace kiln::physics {

struct BodyId {
  uint32_t index = 0;
  uint32_t generation = 0;
  constexpr bool valid() const { return generation != 0; }
  friend constexpr bool operator==(BodyId a, BodyId b) { return a.index == b.index && a.generation == b.generation; }
};

enum class MotionType : uint8_t { Static, Kinematic, Dynamic };

struct ShapeDesc {
  ShapeType type = ShapeType::Sphere;
  float radius = 0.5f;          // sphere, capsule
  float half_height = 0.5f;     // capsule
  Vec3 half_extents{0.5f, 0.5f, 0.5f};  // box
  const Vec3* hull_points = nullptr;    // convex hull (copied)
  uint32_t hull_count = 0;
  const TriangleMesh* mesh = nullptr;   // static only; must outlive the body
};

struct BodyDesc {
  ShapeDesc shape;
  MotionType motion = MotionType::Dynamic;
  Vec3 position{0, 0, 0};
  Quat rotation = Quat::identity();
  Vec3 linear_velocity{0, 0, 0};
  Vec3 angular_velocity{0, 0, 0};
  float mass = 1.0f;
  float friction = 0.6f;
  float restitution = 0.0f;
  float linear_damping = 0.0f;
  float angular_damping = 0.05f;
  uint32_t layer = 0;           // 0..31
  uint32_t mask = 0xFFFFFFFFu;  // layers this body collides with
  bool ccd = false;             // continuous collision against static geometry
  bool allow_sleep = true;
  uint64_t user_data = 0;
};

// ---- Joints ----

struct JointId {
  uint32_t index = 0;
  uint32_t generation = 0;
  constexpr bool valid() const { return generation != 0; }
};

enum class JointType : uint8_t {
  Ball,        // shared point, free rotation
  Hinge,       // rotation about the frame X axis only, with angle limits
  SwingTwist,  // shared point; swing of the X axis inside a cone, twist about X within limits
  Fixed,       // no relative motion
};

enum class MotorMode : uint8_t {
  Off,
  Velocity,  // drive the relative angular velocity (in frame A) towards motor_velocity
  Pose,      // drive the relative rotation (frame A -> frame B) towards motor_target (active ragdoll)
};

struct JointDesc {
  JointType type = JointType::Ball;
  BodyId a, b;
  Pose frame_a;  // joint frame in body A's space; X is the twist / hinge axis
  Pose frame_b;  // the same frame in body B's space (they coincide when the joint is satisfied)
  float swing_limit = math::kPi;   // SwingTwist: cone half-angle of B's X axis around A's X axis
  float twist_min = -math::kPi;    // SwingTwist twist / Hinge angle limits (radians)
  float twist_max = math::kPi;
  bool collide_connected = false;
  MotorMode motor = MotorMode::Off;
  Vec3 motor_velocity{0, 0, 0};
  Quat motor_target = Quat::identity();
  float motor_max_torque = 0.0f;  // N*m per axis
  float motor_stiffness = 20.0f;  // Pose mode: 1/s, how fast the error is closed
};

// A soft "hand of god" on one dynamic body: pulls it towards a target pose with limited force and
// torque, solved inside the velocity iterations of every substep (like a joint motor attached to
// the world). Used for a character's pelvis while it stands, kneels or is carried; stronger
// joints and contacts still win, and the limits keep it from launching anything.
struct BodyDrive {
  Pose target;
  Vec3 target_velocity{0, 0, 0};   // feed-forward (the target is moving)
  float linear_stiffness = 0.0f;   // 1/s: how fast position error is closed (0 = position free)
  float angular_stiffness = 0.0f;  // 1/s: the same for orientation (0 = orientation free)
  float max_force = 0.0f;          // N per axis
  float max_torque = 0.0f;         // N*m per axis
};

struct RayHit {
  BodyId body;
  Vec3 position;
  Vec3 normal;
  float distance;
};

struct DebugLine {
  Vec3 a, b;
  uint32_t color;  // 0xRRGGBB
};

struct WorldSettings {
  Vec3 gravity{0, -9.81f, 0};
  uint32_t substeps = 4;  // 20-box stack drift: 360 mm at 2, 11 mm at 4 (M6 probe)
  uint32_t velocity_iterations = 8;
  uint32_t position_iterations = 3;
  float contact_margin = 0.02f;     // speculative contact distance
  float penetration_slop = 0.005f;
  float position_correction = 0.2f;
  float max_correction = 0.2f;
  float restitution_threshold = 1.0f;  // m/s; slower impacts don't bounce
  float sleep_linear = 0.05f;
  float sleep_angular = 0.05f;
  float sleep_time = 0.5f;
};

struct WorldStats {
  uint32_t bodies = 0, awake = 0, pairs = 0, contacts = 0, islands = 0, ccd_clamps = 0;
  // Milliseconds spent in each phase during the last step().
  float ms_pairs = 0, ms_narrowphase = 0, ms_islands = 0, ms_velocity = 0, ms_position = 0, ms_other = 0;
};

class PhysicsWorld {
 public:
  explicit PhysicsWorld(core::Allocator& allocator = core::default_allocator());
  ~PhysicsWorld();
  PhysicsWorld(const PhysicsWorld&) = delete;
  PhysicsWorld& operator=(const PhysicsWorld&) = delete;

  WorldSettings& settings() { return settings_; }

  BodyId create_body(const BodyDesc& desc);
  void destroy_body(BodyId id);
  bool alive(BodyId id) const;

  // One fixed step of `dt` seconds (split into settings().substeps). `jobs` may be nullptr.
  void step(float dt, core::JobSystem* jobs = nullptr);

  Pose pose(BodyId id) const;
  Vec3 linear_velocity(BodyId id) const;
  Vec3 angular_velocity(BodyId id) const;
  bool awake(BodyId id) const;
  void set_pose(BodyId id, const Pose& p);
  void set_velocity(BodyId id, Vec3 linear, Vec3 angular);
  void apply_impulse(BodyId id, Vec3 impulse, Vec3 world_point);
  void wake(BodyId id);
  void set_drive(BodyId id, const BodyDrive& drive);  // replaces any previous drive; wakes the body
  void clear_drive(BodyId id);
  bool driven(BodyId id) const;
  float mass(BodyId id) const;

  bool raycast(Vec3 origin, Vec3 direction, float max_distance, uint32_t layer_mask, RayHit& hit) const;
  // fn(BodyId) for bodies whose shape overlaps the sphere.
  template <typename F>
  void overlap_sphere(Vec3 center, float radius, uint32_t layer_mask, F&& fn) const;
  // Sweeps a sphere; returns the first hit along the path.
  bool sweep_sphere(Vec3 from, Vec3 to, float radius, uint32_t layer_mask, RayHit& hit) const;

  // Per-pair collision filter (e.g. ragdoll parts that overlap in the bind pose). Counted, so it
  // combines with joints' collide_connected = false.
  void disable_collision(BodyId a, BodyId b);
  void enable_collision(BodyId a, BodyId b);

  JointId create_joint(const JointDesc& desc);
  void destroy_joint(JointId id);
  JointDesc& joint(JointId id);  // edit motor settings / targets between steps
  // Current relative rotation frame A -> frame B (what Pose motors drive).
  Quat joint_relative_rotation(JointId id) const;
  // Distance between the two joint anchors (0 when the joint is satisfied).
  float joint_separation(JointId id) const;

  void debug_draw(core::Array<DebugLine>& out) const;
  WorldStats stats() const { return stats_; }
  float kinetic_energy() const;
  float potential_energy() const;  // relative to y = 0 with the current gravity

 private:
  struct Body;
  struct Pair;
  struct Contact;
  struct Island;
  struct Joint;

  ConvexRef convex(const Body& b) const;
  math::AABB body_aabb(const Body& b) const;
  bool should_collide(const Body& a, const Body& b) const;
  void substep(float dt, core::JobSystem* jobs);
  void find_pairs();
  void narrowphase(core::JobSystem* jobs);
  void collide_pair(Pair& p);
  void build_islands();
  void solve_island(const Island& island, float dt);
  void solve_drives(const Island& island, float dt);
  void solve_positions(const Island& island);
  void integrate_velocities(float dt);
  void integrate_positions(float dt);
  void continuous(float dt);
  void update_sleep(float dt);
  void wake_island_of(uint32_t body);
  void prepare_joint(Joint& j, float dt);
  void solve_joint_velocity(Joint& j);
  void solve_joint_position(Joint& j);
  bool ignored_pair(uint32_t a, uint32_t b) const;
  bool overlap_sphere_test(uint32_t body, const ConvexRef& sphere, uint32_t layer_mask, BodyId& out) const;

  core::Allocator* alloc_;
  WorldSettings settings_;
  core::Array<Body>* bodies_ = nullptr;
  core::Array<uint32_t> free_bodies_;
  core::Array<core::Array<Vec3>*> hulls_;
  DynamicTree tree_;
  core::Array<Pair>* pairs_ = nullptr;
  core::Array<Contact>* contacts_ = nullptr;
  core::HashMap<uint64_t, uint32_t> cache_index_;  // pair key -> previous step's contact range start
  core::Array<Contact>* previous_contacts_ = nullptr;
  core::Array<Island>* islands_ = nullptr;
  core::Array<uint32_t> island_bodies_;
  core::Array<uint32_t> island_contacts_;
  core::Array<Joint>* joints_ = nullptr;
  core::Array<uint32_t> free_joints_;
  core::Array<uint32_t> island_joints_;
  core::HashMap<uint64_t, uint32_t> no_collide_;  // body pair -> number of joints disabling it
  core::Array<uint32_t> union_parent_;    // scratch for build_islands (kept: no per-step allocation)
  core::Array<uint32_t> island_of_root_;
  WorldStats stats_;
};

template <typename F>
void PhysicsWorld::overlap_sphere(Vec3 center, float radius, uint32_t layer_mask, F&& fn) const {
  ConvexRef s;
  s.type = ShapeType::Sphere;
  s.radius = radius;
  s.pose.position = center;
  const math::AABB box{center - Vec3::splat(radius), center + Vec3::splat(radius)};
  tree_.query(box, [&](uint32_t proxy) {
    const uint32_t bi = tree_.user(proxy);
    BodyId id;
    if (!overlap_sphere_test(bi, s, layer_mask, id)) return true;
    fn(id);
    return true;
  });
}

}  // namespace kiln::physics
