#include <kiln/anim/procedural.h>
#include <kiln/character/ragdoll.h>
#include <kiln/core/assert.h>

#include <tracy/Tracy.hpp>

#include <cmath>

namespace kiln::character {

using namespace math;
using physics::BodyDesc;
using physics::JointDesc;
using physics::JointType;
using physics::MotorMode;
using physics::Pose;
using physics::ShapeType;

namespace {

Transform inverse_rigid(const Transform& t) {
  const Quat inv = conjugate(t.rotation);
  return {rotate(inv, -t.translation), inv, {1, 1, 1}};
}
Transform to_transform(const Pose& p) { return {p.position, p.rotation, {1, 1, 1}}; }
Pose to_pose(const Transform& t) { return {t.translation, normalize(t.rotation)}; }

Vec3 rotation_vector(const Quat& d_in) {
  const Quat d = d_in.w < 0 ? Quat{-d_in.x, -d_in.y, -d_in.z, -d_in.w} : d_in;
  const float s = length(d.xyz());
  if (s < 1e-9f) return d.xyz() * 2.0f;
  return d.xyz() * (2.0f * std::atan2(s, d.w) / s);
}

}  // namespace

float RagdollProxy::total_mass() const {
  float m = 0;
  for (const RagdollPart& p : parts) m += p.mass;
  return m;
}

// ---- test proxy --------------------------------------------------------------------------------

void build_test_proxy(const anim::Skeleton& skel, float total_mass, float thickness, RagdollProxy& out) {
  namespace J = anim::joint;
  out.parts.clear();
  core::Array<Transform> model(out.parts.allocator());
  model.resize(skel.joint_count());
  anim::local_to_model(skel, skel.rest_pose(), model.data());
  const float h = length(model[J::head].translation - model[J::root].translation) / 1.53f;  // height scale

  struct Def {
    uint32_t bone, end;
    int32_t parent;
    ShapeType shape;
    float radius;      // capsule/sphere radius or box thickness (scaled by height and `thickness`)
    float fraction;    // share of total mass
    JointType joint;
    float swing, tmin, tmax;  // degrees
    float torque;             // N*m for a 75 kg body
    Vec3 hinge_axis;          // for hinges (model space)
  };
  const Vec3 none{0, 0, 0};
  const Def defs[] = {
      {J::pelvis, J::spine_01, -1, ShapeType::Box, 0.10f, 0.11f, JointType::Ball, 0, 0, 0, 0, none},
      {J::spine_01, J::spine_03, 0, ShapeType::Capsule, 0.11f, 0.10f, JointType::SwingTwist, 25, -20, 20, 250, none},
      {J::spine_03, J::neck_01, 1, ShapeType::Capsule, 0.13f, 0.18f, JointType::SwingTwist, 20, -15, 15, 250, none},
      {J::head, J::eye_l, 2, ShapeType::Sphere, 0.10f, 0.08f, JointType::SwingTwist, 45, -60, 60, 60, none},
      {J::upperarm_l, J::lowerarm_l, 2, ShapeType::Capsule, 0.05f, 0.028f, JointType::SwingTwist, 85, -60, 60, 120, none},
      {J::lowerarm_l, J::hand_l, 4, ShapeType::Capsule, 0.04f, 0.017f, JointType::Hinge, 0, -145, 0, 80, {0, 1, 0}},
      {J::hand_l, J::hand_l, 5, ShapeType::Box, 0.02f, 0.006f, JointType::SwingTwist, 50, -30, 30, 30, none},
      {J::upperarm_r, J::lowerarm_r, 2, ShapeType::Capsule, 0.05f, 0.028f, JointType::SwingTwist, 85, -60, 60, 120, none},
      {J::lowerarm_r, J::hand_r, 7, ShapeType::Capsule, 0.04f, 0.017f, JointType::Hinge, 0, 0, 145, 80, {0, 1, 0}},
      {J::hand_r, J::hand_r, 8, ShapeType::Box, 0.02f, 0.006f, JointType::SwingTwist, 50, -30, 30, 30, none},
      {J::thigh_l, J::calf_l, 0, ShapeType::Capsule, 0.08f, 0.10f, JointType::SwingTwist, 70, -35, 35, 300, none},
      {J::calf_l, J::foot_l, 10, ShapeType::Capsule, 0.06f, 0.045f, JointType::Hinge, 0, -2, 140, 200, {1, 0, 0}},
      {J::foot_l, J::ball_l, 11, ShapeType::Box, 0.03f, 0.014f, JointType::SwingTwist, 30, -15, 15, 60, none},
      {J::thigh_r, J::calf_r, 0, ShapeType::Capsule, 0.08f, 0.10f, JointType::SwingTwist, 70, -35, 35, 300, none},
      {J::calf_r, J::foot_r, 13, ShapeType::Capsule, 0.06f, 0.045f, JointType::Hinge, 0, -2, 140, 200, {1, 0, 0}},
      {J::foot_r, J::ball_r, 14, ShapeType::Box, 0.03f, 0.014f, JointType::SwingTwist, 30, -15, 15, 60, none},
  };
  float fraction_sum = 0;
  for (const Def& d : defs) fraction_sum += d.fraction;
  const float strength = total_mass / 75.0f;

  for (const Def& d : defs) {
    RagdollPart p;
    p.bone = d.bone;
    p.parent = d.parent;
    p.mass = total_mass * d.fraction / fraction_sum;
    p.joint = d.joint;
    p.swing_limit = radians(d.swing);
    p.twist_min = radians(d.tmin);
    p.twist_max = radians(d.tmax);
    p.motor_torque = d.torque * strength;
    const Vec3 start = model[d.bone].translation;
    Vec3 end = model[d.end].translation;
    if (d.bone == J::pelvis) end = start + Vec3{0, 0.1f * h, 0};
    if (d.bone == J::hand_l) end = start + Vec3{0.16f * h, 0, 0};
    if (d.bone == J::hand_r) end = start - Vec3{0.16f * h, 0, 0};
    if (d.bone == J::head) end = start + Vec3{0, 0.16f * h, 0.03f * h};
    const Vec3 seg = end - start;
    const float len = length(seg);
    const Vec3 dir = len > 1e-5f ? seg / len : Vec3::unit_y();
    const float r = d.radius * h * thickness;
    Pose body{(start + end) * 0.5f, Quat::from_to(Vec3::unit_y(), dir)};
    if (d.bone == J::foot_l || d.bone == J::foot_r) body.position.y += r;  // sole on the foot->ball line, not below it
    p.shape.type = d.shape;
    switch (d.shape) {
      case ShapeType::Capsule:
        p.shape.radius = r;
        p.shape.half_height = max(0.01f, len * 0.5f - r * 0.6f);
        break;
      case ShapeType::Sphere: p.shape.radius = r; break;
      case ShapeType::Box:
        if (d.bone == J::pelvis) {
          p.shape.half_extents = Vec3{0.14f * h * thickness, len * 0.5f + 0.02f * h, 0.10f * h * thickness};
        } else if (d.bone == J::foot_l || d.bone == J::foot_r) {
          p.shape.half_extents = Vec3{0.045f * h * thickness, len * 0.5f, r};  // long along the foot
        } else {
          p.shape.half_extents = Vec3{0.045f * h * thickness, len * 0.5f, r};  // hand
        }
        break;
      default: break;
    }
    // body_from_bone = inverse(bone_model) * body (rest pose).
    p.body_from_bone = combine(inverse_rigid(model[d.bone]), to_transform(body));
    // Joint frame (model space): X along the bone for swing-twist, along the hinge axis for hinges.
    p.joint_frame = d.joint == JointType::Hinge ? Quat::from_to(Vec3::unit_x(), d.hinge_axis) : Quat::from_to(Vec3::unit_x(), dir);
    out.parts.push_back(p);
  }
}

// ---- Ragdoll -----------------------------------------------------------------------------------

Ragdoll::Ragdoll(core::Allocator& a) : parts_(a), bodies_(a), joints_(a), part_of_bone_(a), filtered_(a), targets_(a) {}
Ragdoll::~Ragdoll() { destroy(); }

bool Ragdoll::create(physics::PhysicsWorld& world, const anim::Skeleton& skel, const RagdollProxy& proxy,
                     const Transform* model_pose, Vec3 velocity, uint32_t layer, uint32_t mask) {
  ZoneScoped;
  destroy();
  world_ = &world;
  skeleton_ = &skel;
  parts_ = proxy.parts;
  const uint32_t n = static_cast<uint32_t>(parts_.size());
  bodies_.resize(n);
  joints_.resize(n);
  targets_.resize(n);
  part_of_bone_.resize(skel.joint_count());
  for (uint32_t b = 0; b < skel.joint_count(); ++b) part_of_bone_[b] = -1;

  // Rest-pose bodies define the joint frames (constant in body space).
  core::Array<Transform> rest(parts_.allocator());
  rest.resize(skel.joint_count());
  anim::local_to_model(skel, skel.rest_pose(), rest.data());
  core::Array<Transform> body_rest(parts_.allocator());
  body_rest.resize(n);
  for (uint32_t i = 0; i < n; ++i) body_rest[i] = combine(rest[parts_[i].bone], parts_[i].body_from_bone);

  for (uint32_t i = 0; i < n; ++i) {
    const RagdollPart& p = parts_[i];
    part_of_bone_[p.bone] = static_cast<int32_t>(i);
    const Transform t = combine(model_pose[p.bone], p.body_from_bone);
    BodyDesc d;
    d.shape = p.shape;
    d.position = t.translation;
    d.rotation = t.rotation;
    d.linear_velocity = velocity;
    d.mass = p.mass;
    d.friction = 0.8f;
    d.linear_damping = 0.05f;
    d.angular_damping = 0.3f;
    d.layer = layer;
    d.mask = mask;
    d.allow_sleep = true;
    bodies_[i] = world.create_body(d);
    targets_[i] = Quat::identity();
  }
  // Parts that already overlap in the bind pose (and aren't joined) never collide: they would push
  // each other apart forever and fight the joint limits (e.g. the thighs of a heavy body).
  auto convex_at = [](const RagdollPart& p, const Transform& t) {
    physics::ConvexRef c;
    c.type = p.shape.type;
    c.pose = to_pose(t);
    c.radius = p.shape.type == ShapeType::Box ? 0.0f : p.shape.radius;
    c.half_height = p.shape.half_height;
    c.half_extents = p.shape.half_extents;
    return c;
  };
  for (uint32_t i = 0; i < n; ++i) {
    for (uint32_t k = i + 1; k < n; ++k) {
      if (parts_[k].parent == static_cast<int32_t>(i) || parts_[i].parent == static_cast<int32_t>(k)) continue;
      const physics::ConvexRef a = convex_at(parts_[i], body_rest[i]), b = convex_at(parts_[k], body_rest[k]);
      Vec3 pa, pb;
      float dist = 0;
      const bool apart = physics::gjk_distance(a, b, pa, pb, dist) && dist - a.radius - b.radius > 0.01f;
      if (!apart) {
        world.disable_collision(bodies_[i], bodies_[k]);
        filtered_.push_back(i);
        filtered_.push_back(k);
      }
    }
  }
  for (uint32_t i = 0; i < n; ++i) {
    const RagdollPart& p = parts_[i];
    joints_[i] = {};
    if (p.parent < 0) continue;
    const Transform frame_model{rest[p.bone].translation, p.joint_frame, {1, 1, 1}};
    JointDesc j;
    j.type = p.joint;
    j.a = bodies_[static_cast<uint32_t>(p.parent)];
    j.b = bodies_[i];
    j.frame_a = to_pose(combine(inverse_rigid(body_rest[static_cast<uint32_t>(p.parent)]), frame_model));
    j.frame_b = to_pose(combine(inverse_rigid(body_rest[i]), frame_model));
    j.swing_limit = p.swing_limit;
    j.twist_min = p.twist_min;
    j.twist_max = p.twist_max;
    j.motor = MotorMode::Off;
    j.motor_stiffness = 25.0f;
    joints_[i] = world.create_joint(j);
  }
  muscle_ = 0.0f;
  has_root_target_ = false;
  return true;
}

void Ragdoll::destroy() {
  if (world_ == nullptr) return;
  for (size_t f = 0; f + 1 < filtered_.size(); f += 2) world_->enable_collision(bodies_[filtered_[f]], bodies_[filtered_[f + 1]]);
  filtered_.clear();
  for (physics::JointId j : joints_) {
    if (j.valid()) world_->destroy_joint(j);
  }
  for (physics::BodyId b : bodies_) world_->destroy_body(b);
  bodies_.clear();
  joints_.clear();
  world_ = nullptr;
}

void Ragdoll::set_muscle(float strength) {
  muscle_ = clamp(strength, 0.0f, 2.0f);
  for (uint32_t i = 0; i < parts_.size(); ++i) {
    if (!joints_[i].valid()) continue;
    JointDesc& j = world_->joint(joints_[i]);
    j.motor = muscle_ > 0.0f ? MotorMode::Pose : MotorMode::Off;
    j.motor_max_torque = parts_[i].motor_torque * muscle_;
    j.motor_target = targets_[i];
  }
}

void Ragdoll::set_part_muscle(uint32_t part, float strength) {
  if (part >= parts_.size() || !joints_[part].valid()) return;
  JointDesc& j = world_->joint(joints_[part]);
  const float m = clamp(strength, 0.0f, 2.0f);
  j.motor = m > 0.0f ? MotorMode::Pose : MotorMode::Off;
  j.motor_max_torque = parts_[part].motor_torque * m;
  j.motor_target = targets_[part];
}

void Ragdoll::drive_to(const Transform* target_model) {
  for (uint32_t i = 0; i < parts_.size(); ++i) {
    const RagdollPart& p = parts_[i];
    if (!joints_[i].valid()) {
      root_target_ = combine(target_model[p.bone], p.body_from_bone);
      has_root_target_ = true;
      continue;
    }
    const RagdollPart& parent = parts_[static_cast<uint32_t>(p.parent)];
    const Quat body_a = combine(target_model[parent.bone], parent.body_from_bone).rotation;
    const Quat body_b = combine(target_model[p.bone], p.body_from_bone).rotation;
    JointDesc& j = world_->joint(joints_[i]);
    targets_[i] = normalize(conjugate(body_a * j.frame_a.rotation) * (body_b * j.frame_b.rotation));
    j.motor_target = targets_[i];
  }
}

void Ragdoll::pre_step(float /*dt*/) {
  if (bodies_.empty()) return;
  const physics::BodyId root = bodies_[0];
  if (root_drive_ <= 0.0f || !has_root_target_) {
    if (world_->driven(root)) world_->clear_drive(root);
    return;
  }
  // The pelvis "hand of god" as a solver-level body drive: it holds the pelvis (orientation included) inside every substep, where the old
  // once-per-frame velocity reset lost to the heavy upper body (a kneel used to fold backwards).
  float mass = 0.0f;
  for (const RagdollPart& p : parts_) mass += p.mass;
  physics::BodyDrive d;
  d.target = {root_target_.translation, root_target_.rotation};
  d.linear_stiffness = root_drive_;
  d.angular_stiffness = root_drive_;
  // Budgets well above what the legs' motors can push with, so the pelvis is where the controller
  // says (as the old velocity reset was) and leg motors settle onto it instead of fighting it.
  d.max_force = 20.0f * mass * 9.81f;
  d.max_torque = 60.0f * mass;
  world_->set_drive(root, d);
}

int32_t Ragdoll::apply_hit(Vec3 point, Vec3 impulse) {
  int32_t best = -1;
  float best_d = 1e30f;
  for (uint32_t i = 0; i < bodies_.size(); ++i) {
    const float d = length_sq(world_->pose(bodies_[i]).position - point);
    if (d < best_d) best_d = d, best = static_cast<int32_t>(i);
  }
  if (best >= 0) world_->apply_impulse(bodies_[static_cast<uint32_t>(best)], impulse, point);
  return best;
}

void Ragdoll::read_pose(const Transform* anim_local, const float* weights, Transform* out_local, Transform* model) const {
  const uint32_t n = skeleton_->joint_count();
  for (uint32_t b = 0; b < n; ++b) {
    const int32_t parent = skeleton_->parent(b);
    const int32_t part = part_of_bone_[b];
    Transform local = anim_local[b];
    if (part >= 0) {
      const RagdollPart& p = parts_[static_cast<uint32_t>(part)];
      const Transform body = to_transform(world_->pose(bodies_[static_cast<uint32_t>(part)]));
      const Transform bone_model = combine(body, inverse_rigid(p.body_from_bone));
      const Transform phys_local = parent >= 0 ? combine(inverse_rigid(model[parent]), bone_model) : bone_model;
      const float w = weights ? clamp(weights[b], 0.0f, 1.0f) : 1.0f;
      local = {lerp(anim_local[b].translation, phys_local.translation, w), nlerp(anim_local[b].rotation, phys_local.rotation, w),
               anim_local[b].scale};
    }
    out_local[b] = local;
    model[b] = parent >= 0 ? combine(model[parent], local) : local;
  }
}

bool Ragdoll::settled(float speed) const {
  for (physics::BodyId b : bodies_) {
    if (length(world_->linear_velocity(b)) > speed || length(world_->angular_velocity(b)) > speed) return false;
  }
  return true;
}

Facing Ragdoll::facing() const {
  const Vec3 forward = rotate(world_->pose(bodies_[0]).rotation, Vec3::unit_z());
  if (forward.y > 0.5f) return Facing::Up;
  if (forward.y < -0.5f) return Facing::Down;
  return Facing::Side;
}

Vec3 Ragdoll::root_position() const { return world_->pose(bodies_[0]).position; }

float Ragdoll::max_pose_error() const {
  float worst = 0;
  for (uint32_t i = 0; i < parts_.size(); ++i) {
    if (!joints_[i].valid()) continue;
    worst = max(worst, angle_between(world_->joint_relative_rotation(joints_[i]), targets_[i]));
  }
  return worst;
}

float Ragdoll::pose_error(uint32_t part) const {
  if (!joints_[part].valid()) return 0.0f;
  return angle_between(world_->joint_relative_rotation(joints_[part]), targets_[part]);
}

void get_up_blend(const Transform* from, const Transform* to, uint32_t count, float t, float duration, Transform* out) {
  const float w = smoothstep(0.0f, 1.0f, duration > 0 ? t / duration : 1.0f);
  for (uint32_t j = 0; j < count; ++j)
    out[j] = {lerp(from[j].translation, to[j].translation, w), nlerp(from[j].rotation, to[j].rotation, w), lerp(from[j].scale, to[j].scale, w)};
}

}  // namespace kiln::character
