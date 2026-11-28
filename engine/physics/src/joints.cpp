// Joints and motors for the physics world (M7): ball, hinge, swing-twist, fixed, with limits and
// velocity / pose motors. Solved in the same islands as contacts: velocity rows with warm starting,
// position errors corrected in the non-linear position pass (no Baumgarte, so no energy gain).

#include <kiln/core/assert.h>
#include <kiln/core/hash.h>

#include "world_internal.h"

#include <cmath>

namespace kiln::physics {

namespace {

uint64_t body_pair(uint32_t a, uint32_t b) {
  const uint32_t lo = a < b ? a : b, hi = a < b ? b : a;
  return (uint64_t{lo} << 32) | hi;
}

Mat3 skew(Vec3 v) {
  Mat3 m;
  m.cols[0] = {0, v.z, -v.y};
  m.cols[1] = {-v.z, 0, v.x};
  m.cols[2] = {v.y, -v.x, 0};
  return m;
}

Mat3 add(const Mat3& a, const Mat3& b) {
  Mat3 r;
  for (int i = 0; i < 3; ++i) r.cols[i] = a.cols[i] + b.cols[i];
  return r;
}

Mat3 sub(const Mat3& a, const Mat3& b) {
  Mat3 r;
  for (int i = 0; i < 3; ++i) r.cols[i] = a.cols[i] - b.cols[i];
  return r;
}

// Inverse of the point-constraint mass matrix; zero if it is singular (both bodies immovable).
Mat3 point_inverse_mass(float ma, float mb, const Mat3& ia, const Mat3& ib, Vec3 ra, Vec3 rb) {
  const Mat3 sa = skew(ra), sb = skew(rb);
  Mat3 k = Mat3::scale({ma + mb, ma + mb, ma + mb});
  k = sub(k, sa * ia * sa);
  k = sub(k, sb * ib * sb);
  if (std::fabs(determinant(k)) < 1e-12f) return Mat3::scale({0, 0, 0});
  return inverse(k);
}

float angular_mass(Vec3 axis, const Mat3& ia, const Mat3& ib) {
  const float k = dot(axis, ia * axis) + dot(axis, ib * axis);
  return k > 1e-12f ? 1.0f / k : 0.0f;
}

// Twist angle of `q` about X, in (-pi, pi].
float twist_angle(const Quat& q) {
  float a = 2.0f * std::atan2(q.x, q.w);
  if (a > kPi) a -= kTwoPi;
  if (a < -kPi) a += kTwoPi;
  return a;
}

// Shortest rotation `d` as a rotation vector (axis * angle).
Vec3 rotation_vector(const Quat& d_in) {
  Quat d = d_in.w < 0 ? Quat{-d_in.x, -d_in.y, -d_in.z, -d_in.w} : d_in;
  const float s = length(d.xyz());
  if (s < 1e-9f) return d.xyz() * 2.0f;
  return d.xyz() * (2.0f * std::atan2(s, d.w) / s);
}

constexpr float kJointBeta = 0.5f;  // fraction of a position error removed per position iteration
// Limits become active this far before they're reached (speculative, like contacts): the row only
// stops motion that would cross the limit within the substep, so it never toggles on and off.
constexpr float kLimitMargin = 0.1f;  // radians

}  // namespace

// ---- API ---------------------------------------------------------------------------------------

JointId PhysicsWorld::create_joint(const JointDesc& desc) {
  KILN_ASSERT(alive(desc.a) && alive(desc.b));
  uint32_t index;
  if (!free_joints_.empty()) {
    index = free_joints_.back();
    free_joints_.pop_back();
  } else {
    index = static_cast<uint32_t>(joints_->size());
    joints_->push_back(Joint{});
  }
  Joint& j = (*joints_)[index];
  const uint32_t gen = j.generation;
  j = Joint{};
  j.generation = gen;
  j.alive = true;
  j.desc = desc;
  j.a = desc.a.index;
  j.b = desc.b.index;
  if (!desc.collide_connected) ++no_collide_[body_pair(j.a, j.b)];
  wake_island_of(j.a);
  wake_island_of(j.b);
  return {index, j.generation};
}

void PhysicsWorld::destroy_joint(JointId id) {
  if (id.index >= joints_->size()) return;
  Joint& j = (*joints_)[id.index];
  if (!j.alive || j.generation != id.generation) return;
  if (!j.desc.collide_connected) {
    uint32_t* n = no_collide_.find(body_pair(j.a, j.b));
    if (n && --*n == 0) no_collide_.erase(body_pair(j.a, j.b));
  }
  wake_island_of(j.a);
  wake_island_of(j.b);
  j.alive = false;
  if (++j.generation == 0) j.generation = 1;
  free_joints_.push_back(id.index);
}

JointDesc& PhysicsWorld::joint(JointId id) { return (*joints_)[id.index].desc; }

Quat PhysicsWorld::joint_relative_rotation(JointId id) const {
  const Joint& j = (*joints_)[id.index];
  const Body& A = (*bodies_)[j.a];
  const Body& B = (*bodies_)[j.b];
  return normalize(conjugate(A.pose.rotation * j.desc.frame_a.rotation) * (B.pose.rotation * j.desc.frame_b.rotation));
}

float PhysicsWorld::joint_separation(JointId id) const {
  const Joint& j = (*joints_)[id.index];
  return length((*bodies_)[j.b].pose.to_world(j.desc.frame_b.position) - (*bodies_)[j.a].pose.to_world(j.desc.frame_a.position));
}

void PhysicsWorld::disable_collision(BodyId a, BodyId b) { ++no_collide_[body_pair(a.index, b.index)]; }

void PhysicsWorld::enable_collision(BodyId a, BodyId b) {
  uint32_t* n = no_collide_.find(body_pair(a.index, b.index));
  if (n && --*n == 0) no_collide_.erase(body_pair(a.index, b.index));
}

bool PhysicsWorld::ignored_pair(uint32_t a, uint32_t b) const {
  return !no_collide_.empty() && no_collide_.contains(body_pair(a, b));
}

// ---- solver ------------------------------------------------------------------------------------

void PhysicsWorld::prepare_joint(Joint& j, float dt) {
  Body& A = (*bodies_)[j.a];
  Body& B = (*bodies_)[j.b];
  const JointDesc& d = j.desc;
  const Quat ra_q = A.pose.rotation * d.frame_a.rotation;
  const Quat rb_q = B.pose.rotation * d.frame_b.rotation;
  const Vec3 pa = A.pose.to_world(d.frame_a.position), pb = B.pose.to_world(d.frame_b.position);
  j.ra = pa - A.pose.position;
  j.rb = pb - B.pose.position;
  j.point_mass = point_inverse_mass(A.inv_mass, B.inv_mass, A.inv_inertia_world, B.inv_inertia_world, j.ra, j.rb);

  // Angular rows (re-derived every substep; impulses are kept only if the row keeps its axis).
  Vec3 axes[3];
  bool unilateral[3] = {false, false, false};
  float room[3] = {0, 0, 0};  // remaining angle before a limit (unilateral rows)
  uint32_t rows = 0;
  const Vec3 ax = rotate(ra_q, Vec3::unit_x()), ay = rotate(ra_q, Vec3::unit_y()), az = rotate(ra_q, Vec3::unit_z());
  const Vec3 bx = rotate(rb_q, Vec3::unit_x());
  const Quat rel = normalize(conjugate(ra_q) * rb_q);
  // Limits at +-pi (or a pi cone) mean "free": no rows, so a spinning wheel isn't stopped at +-180 deg.
  const bool has_min = d.twist_min > -kPi + 1e-3f, has_max = d.twist_max < kPi - 1e-3f;
  const bool has_cone = d.swing_limit < kPi - 1e-3f;
  switch (d.type) {
    case JointType::Ball: break;
    case JointType::Hinge: {
      axes[rows++] = ay;  // keep the hinge axes aligned
      axes[rows++] = az;
      const float angle = twist_angle(rel);
      if (has_min && angle <= d.twist_min + kLimitMargin) axes[rows] = ax, room[rows] = angle - d.twist_min, unilateral[rows++] = true;
      else if (has_max && angle >= d.twist_max - kLimitMargin) axes[rows] = -ax, room[rows] = d.twist_max - angle, unilateral[rows++] = true;
      break;
    }
    case JointType::SwingTwist: {
      const Vec3 t = rotate(rel, Vec3::unit_x());  // B's twist axis in A's frame
      const float swing = std::acos(clamp(t.x, -1.0f, 1.0f));
      if (has_cone && swing >= d.swing_limit - kLimitMargin && swing > 1e-4f) {
        const Vec3 n_local = normalize_or(cross(Vec3::unit_x(), t), Vec3::unit_y());
        axes[rows] = -rotate(ra_q, n_local);  // only allow swinging back in
        room[rows] = d.swing_limit - swing;
        unilateral[rows++] = true;
      }
      // Twist of the swing-twist decomposition, about B's twist axis.
      const float twist = twist_angle(rel);
      if (has_min && twist <= d.twist_min + kLimitMargin) axes[rows] = bx, room[rows] = twist - d.twist_min, unilateral[rows++] = true;
      else if (has_max && twist >= d.twist_max - kLimitMargin) axes[rows] = -bx, room[rows] = d.twist_max - twist, unilateral[rows++] = true;
      break;
    }
    case JointType::Fixed:
      axes[rows++] = Vec3::unit_x();
      axes[rows++] = Vec3::unit_y();
      axes[rows++] = Vec3::unit_z();
      break;
  }
  for (uint32_t r = 0; r < 3; ++r) {
    if (r < rows && r < j.angular_rows && dot(axes[r], j.angular_axis[r]) > 0.98f && unilateral[r] == j.angular_unilateral[r]) {
      // same row as last substep: keep its impulse for warm starting
    } else {
      j.angular_impulse[r] = 0.0f;
    }
    if (r < rows) {
      j.angular_axis[r] = axes[r];
      j.angular_unilateral[r] = unilateral[r];
      j.angular_mass[r] = angular_mass(axes[r], A.inv_inertia_world, B.inv_inertia_world);
      // Unilateral rows allow approaching the limit by the room left this substep (cdot >= -room/dt);
      // anything already past the limit is corrected by the position pass.
      j.angular_bias[r] = unilateral[r] ? max(room[r], 0.0f) / dt : 0.0f;
    }
  }
  j.angular_rows = rows;

  // Motors: three world-axis rows with a target relative angular velocity and a torque cap.
  j.motor_rows = 0;
  if (d.motor != MotorMode::Off && d.motor_max_torque > 0.0f) {
    Vec3 target{0, 0, 0};
    if (d.motor == MotorMode::Velocity) {
      target = rotate(ra_q, d.motor_velocity);
    } else {
      const Quat goal = ra_q * d.motor_target;  // where frame B should be
      Vec3 e = rotation_vector(normalize(goal * conjugate(rb_q)));
      target = e * d.motor_stiffness;
      const float speed = length(target);
      if (speed > 30.0f) target = target * (30.0f / speed);
    }
    const Vec3 world_axes[3] = {Vec3::unit_x(), Vec3::unit_y(), Vec3::unit_z()};
    for (uint32_t r = 0; r < 3; ++r) {
      j.motor_axis[r] = world_axes[r];
      j.motor_mass[r] = angular_mass(world_axes[r], A.inv_inertia_world, B.inv_inertia_world);
      j.motor_target[r] = target[static_cast<int>(r)];
    }
    j.motor_rows = 3;
    j.motor_max_impulse = d.motor_max_torque * dt;
  } else {
    j.motor_impulse[0] = j.motor_impulse[1] = j.motor_impulse[2] = 0.0f;
  }

  // Warm start.
  A.v -= j.point_impulse * A.inv_mass;
  A.w -= A.inv_inertia_world * cross(j.ra, j.point_impulse);
  B.v += j.point_impulse * B.inv_mass;
  B.w += B.inv_inertia_world * cross(j.rb, j.point_impulse);
  Vec3 L{0, 0, 0};
  for (uint32_t r = 0; r < j.angular_rows; ++r) L += j.angular_axis[r] * j.angular_impulse[r];
  for (uint32_t r = 0; r < j.motor_rows; ++r) L += j.motor_axis[r] * j.motor_impulse[r];
  A.w -= A.inv_inertia_world * L;
  B.w += B.inv_inertia_world * L;
}

void PhysicsWorld::solve_joint_velocity(Joint& j) {
  Body& A = (*bodies_)[j.a];
  Body& B = (*bodies_)[j.b];
  auto apply_angular = [&](Vec3 L) {
    A.w -= A.inv_inertia_world * L;
    B.w += B.inv_inertia_world * L;
  };
  // Motors first (soft: they give way to limits and the point constraint solved after them).
  for (uint32_t r = 0; r < j.motor_rows; ++r) {
    const float cdot = dot(j.motor_axis[r], B.w - A.w);
    float lambda = (j.motor_target[r] - cdot) * j.motor_mass[r];
    const float old = j.motor_impulse[r];
    j.motor_impulse[r] = clamp(old + lambda, -j.motor_max_impulse, j.motor_max_impulse);
    lambda = j.motor_impulse[r] - old;
    apply_angular(j.motor_axis[r] * lambda);
  }
  for (uint32_t r = 0; r < j.angular_rows; ++r) {
    const float cdot = dot(j.angular_axis[r], B.w - A.w);
    float lambda = -(cdot + j.angular_bias[r]) * j.angular_mass[r];
    if (j.angular_unilateral[r]) {
      const float old = j.angular_impulse[r];
      j.angular_impulse[r] = max(old + lambda, 0.0f);
      lambda = j.angular_impulse[r] - old;
    } else {
      j.angular_impulse[r] += lambda;
    }
    apply_angular(j.angular_axis[r] * lambda);
  }
  const Vec3 cdot = (B.v + cross(B.w, j.rb)) - (A.v + cross(A.w, j.ra));
  const Vec3 lambda = j.point_mass * (-cdot);
  j.point_impulse += lambda;
  A.v -= lambda * A.inv_mass;
  A.w -= A.inv_inertia_world * cross(j.ra, lambda);
  B.v += lambda * B.inv_mass;
  B.w += B.inv_inertia_world * cross(j.rb, lambda);
}

void PhysicsWorld::solve_joint_position(Joint& j) {
  Body& A = (*bodies_)[j.a];
  Body& B = (*bodies_)[j.b];
  const JointDesc& d = j.desc;
  auto rotate_pair = [&](Vec3 L) {  // angular position impulse L: A turns by -IA L, B by +IB L
    if (A.dynamic()) add_rotation(A.pose, -(A.inv_inertia_world * L));
    if (B.dynamic()) add_rotation(B.pose, B.inv_inertia_world * L);
  };
  // Angular errors first (they move the anchors), then the shared point.
  const Quat ra_q = A.pose.rotation * d.frame_a.rotation;
  const Quat rb_q = B.pose.rotation * d.frame_b.rotation;
  const Mat3 k_ang = add(A.inv_inertia_world, B.inv_inertia_world);
  const bool k_ok = std::fabs(determinant(k_ang)) > 1e-18f;
  switch (d.type) {
    case JointType::Ball: break;
    case JointType::Hinge: {
      const Vec3 ax = rotate(ra_q, Vec3::unit_x()), bx = rotate(rb_q, Vec3::unit_x());
      const Vec3 err = cross(bx, ax);  // rotation that brings B's axis onto A's
      if (k_ok && length_sq(err) > 1e-10f) rotate_pair(inverse(k_ang) * err * kJointBeta);
      const float angle = twist_angle(normalize(conjugate(ra_q) * rb_q));
      const float excess = angle < d.twist_min ? angle - d.twist_min : (angle > d.twist_max ? angle - d.twist_max : 0.0f);
      if (excess != 0.0f) {
        const float m = angular_mass(ax, A.inv_inertia_world, B.inv_inertia_world);
        rotate_pair(ax * (-excess * kJointBeta * m));
      }
      break;
    }
    case JointType::SwingTwist: {
      const Quat rel = normalize(conjugate(ra_q) * rb_q);
      const Vec3 t = rotate(rel, Vec3::unit_x());
      const float swing = std::acos(clamp(t.x, -1.0f, 1.0f));
      if (swing > d.swing_limit) {
        const Vec3 n = rotate(ra_q, normalize_or(cross(Vec3::unit_x(), t), Vec3::unit_y()));
        const float m = angular_mass(n, A.inv_inertia_world, B.inv_inertia_world);
        rotate_pair(n * (-(swing - d.swing_limit) * kJointBeta * m));
      }
      const float twist = twist_angle(rel);
      const float excess = twist < d.twist_min ? twist - d.twist_min : (twist > d.twist_max ? twist - d.twist_max : 0.0f);
      if (excess != 0.0f) {
        const Vec3 bx = rotate(rb_q, Vec3::unit_x());
        const float m = angular_mass(bx, A.inv_inertia_world, B.inv_inertia_world);
        rotate_pair(bx * (-excess * kJointBeta * m));
      }
      break;
    }
    case JointType::Fixed: {
      const Vec3 e = rotation_vector(normalize(ra_q * conjugate(rb_q)));  // turns B onto A
      if (k_ok && length_sq(e) > 1e-12f) rotate_pair(inverse(k_ang) * e * kJointBeta);
      break;
    }
  }
  const Vec3 pa = A.pose.to_world(d.frame_a.position), pb = B.pose.to_world(d.frame_b.position);
  const Vec3 c = pb - pa;
  if (length_sq(c) < 1e-10f) return;
  const Vec3 ra = pa - A.pose.position, rb = pb - B.pose.position;
  const Mat3 kinv = point_inverse_mass(A.inv_mass, B.inv_mass, A.inv_inertia_world, B.inv_inertia_world, ra, rb);
  const Vec3 P = kinv * (-c) * kJointBeta;
  if (A.dynamic()) {
    A.pose.position -= P * A.inv_mass;
    add_rotation(A.pose, -(A.inv_inertia_world * cross(ra, P)));
  }
  if (B.dynamic()) {
    B.pose.position += P * B.inv_mass;
    add_rotation(B.pose, B.inv_inertia_world * cross(rb, P));
  }
}

}  // namespace kiln::physics
