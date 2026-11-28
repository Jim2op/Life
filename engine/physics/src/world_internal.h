#pragma once

// Internal data shared by the physics world's source files (not a public header).

#include <kiln/physics/world.h>

#include <cmath>
#include <new>

namespace kiln::physics {

using namespace math;

// Bodies and contacts are cache-line aligned: islands are solved on different threads, and two
// threads writing neighbouring structs on one 64-byte line would bounce it between cores (false
// sharing; it made the 1000-body step swing between 2.6 and 6 ms from process to process).
#if defined(_MSC_VER)
#pragma warning(disable : 4324)  // padding from alignas is intended
#endif

struct alignas(64) PhysicsWorld::Body {
  uint32_t generation = 1;
  bool alive = false;
  MotionType motion = MotionType::Dynamic;
  ShapeType shape = ShapeType::Sphere;
  float radius = 0, half_height = 0;
  Vec3 half_extents{0, 0, 0};
  int32_t hull = -1;
  const TriangleMesh* mesh = nullptr;
  Pose pose;
  Vec3 v{0, 0, 0}, w{0, 0, 0};
  float mass = 0, inv_mass = 0;
  Vec3 inv_inertia_local{0, 0, 0};
  Vec3 inertia_local{0, 0, 0};
  Mat3 inv_inertia_world = Mat3::scale({0, 0, 0});
  float friction = 0.6f, restitution = 0, lin_damp = 0, ang_damp = 0;
  uint32_t layer = 0, mask = ~0u;
  bool ccd = false, allow_sleep = true, awake = true;
  float sleep_timer = 0;
  float ccd_fraction = 1.0f;
  uint32_t proxy = DynamicTree::kNull;
  uint32_t island = ~0u;
  uint64_t user = 0;
  // Body drive (world.h BodyDrive) and its per-substep solver data.
  bool driven = false;
  BodyDrive drive;
  Vec3 drive_v{0, 0, 0}, drive_w{0, 0, 0};              // target velocities this substep
  Vec3 drive_lin_impulse{0, 0, 0}, drive_ang_impulse{0, 0, 0};
  float drive_ang_mass[3] = {0, 0, 0};
  bool dynamic() const { return motion == MotionType::Dynamic; }
};

struct PhysicsWorld::Pair {
  uint32_t a, b;
  uint32_t triangle;  // ~0 unless one side is a triangle mesh
  uint64_t key;
  Vec3 tri[3];
  Manifold manifold;
  bool accumulate;
  uint32_t first_contact, contact_count;
};

struct alignas(64) PhysicsWorld::Contact {
  uint64_t key;
  uint32_t a, b;
  uint32_t feature;
  Vec3 normal;
  Vec3 la, lb;  // anchors in body space (position correction, persistence)
  Vec3 ra, rb;  // world offsets from the bodies' centres
  Vec3 t1, t2;
  float separation;
  float normal_mass, tangent_mass[2];
  float normal_impulse, tangent_impulse[2];
  float restitution_bias;
  float friction;
};

struct PhysicsWorld::Island {
  uint32_t first_body, body_count;
  uint32_t first_contact, contact_count;
  uint32_t first_joint, joint_count;
};

// A joint plus its per-substep solver data. Rows: 3 linear (point), up to 3 angular (alignment /
// limits / lock), up to 3 motor rows. Accumulated impulses persist for warm starting.
struct alignas(64) PhysicsWorld::Joint {
  uint32_t generation = 1;
  bool alive = false;
  JointDesc desc;
  uint32_t a = 0, b = 0;  // body indices
  // per substep
  Vec3 ra{0, 0, 0}, rb{0, 0, 0};
  Mat3 point_mass;  // inverse of the 3x3 point constraint K matrix
  Vec3 point_impulse{0, 0, 0};
  uint32_t angular_rows = 0;
  Vec3 angular_axis[3];
  float angular_mass[3] = {0, 0, 0};
  float angular_bias[3] = {0, 0, 0};
  float angular_impulse[3] = {0, 0, 0};
  bool angular_unilateral[3] = {false, false, false};  // limits push one way only
  uint32_t motor_rows = 0;
  Vec3 motor_axis[3];
  float motor_mass[3] = {0, 0, 0};
  float motor_target[3] = {0, 0, 0};  // desired relative angular speed along the axis
  float motor_impulse[3] = {0, 0, 0};
  float motor_max_impulse = 0;
};


// Shortest rotation `d` as a rotation vector (axis * angle).
inline Vec3 shortest_rotation_vector(const Quat& d_in) {
  const Quat d = d_in.w < 0 ? Quat{-d_in.x, -d_in.y, -d_in.z, -d_in.w} : d_in;
  const float s = length(d.xyz());
  if (s < 1e-9f) return d.xyz() * 2.0f;
  return d.xyz() * (2.0f * std::atan2(s, d.w) / s);
}

inline Mat3 world_inv_inertia(const Quat& q, Vec3 inv_local) {
  const Mat3 r = Mat3::from_quat(q);
  return r * Mat3::scale(inv_local) * transpose(r);
}

// Small-angle integration: q += 0.5 * (dtheta, 0) * q.
inline void add_rotation(Pose& p, Vec3 dtheta) {
  const Quat d = Quat{dtheta.x, dtheta.y, dtheta.z, 0.0f} * p.rotation;
  p.rotation = normalize(Quat{p.rotation.x + 0.5f * d.x, p.rotation.y + 0.5f * d.y, p.rotation.z + 0.5f * d.z,
                              p.rotation.w + 0.5f * d.w});
}

template <typename T>
core::Array<T>* new_array(core::Allocator& a) {
  return new (a.allocate(sizeof(core::Array<T>), alignof(core::Array<T>))) core::Array<T>(a);
}
template <typename T>
void delete_array(core::Allocator& a, core::Array<T>* p) {
  using A = core::Array<T>;
  p->~A();
  a.deallocate(p, sizeof(A));
}

}  // namespace kiln::physics
