#include "character_demo.h"

#include <kiln/anim/procedural.h>
#include <kiln/core/log.h>

#include <tracy/Tracy.hpp>

#include <cmath>

namespace kiln::sandbox {

using namespace math;
namespace J = anim::joint;

namespace {
constexpr float kDt = 1.0f / 60.0f;
constexpr float kGetUpSeconds = 0.9f;
constexpr float kMass = 75.0f;

Transform to_transform(const physics::Pose& p) { return {p.position, p.rotation, {1, 1, 1}}; }
Transform inverse_rigid(const Transform& t) {
  const Quat inv = conjugate(t.rotation);
  return {rotate(inv, -t.translation), inv, {1, 1, 1}};
}
Quat yaw_quat(float yaw) { return Quat::from_axis_angle(Vec3::unit_y(), yaw); }
}  // namespace

bool CharacterDemo::init(uint64_t seed) {
  seed_ = seed;
  rng_ = static_cast<uint32_t>(seed * 2654435761u) | 1u;
  physics::BodyDesc ground;
  ground.motion = physics::MotionType::Static;
  ground.shape.type = physics::ShapeType::Box;
  ground.shape.half_extents = {50, 0.5f, 50};
  ground.position = {0, -0.5f, 0};
  world_.create_body(ground);
  anim::build_test_humanoid(skel_);
  anim::build_idle_clip(skel_, idle_);
  character::build_test_proxy(skel_, kMass, 1.0f, proxy_);
  const size_t n = skel_.joint_count();
  stand_local_.resize(n), stand_model_.resize(n), scratch_model_.resize(n);
  getup_from_.resize(n), getup_to_.resize(n), getup_local_.resize(n), getup_model_.resize(n);
  spawn({0, 0, 0}, 0.0f);
  return alive_;
}

void CharacterDemo::shutdown() {
  if (alive_) ragdoll_.destroy();
  alive_ = false;
}

// Stands the character up at `root_xz` facing `yaw` (0 = +Z). The skeleton root stays at the
// origin; the offset lives in the pelvis, which is what the reaction controller drives.
void CharacterDemo::spawn(Vec3 root_xz, float yaw) {
  if (alive_) ragdoll_.destroy();
  idle_.sample(0.0f, stand_local_.data());
  anim::strip_root_motion(stand_local_.data(), J::root, skel_.rest(J::root));
  Transform& pelvis = stand_local_[J::pelvis];
  const Quat q = yaw_quat(yaw);
  pelvis.translation = rotate(q, pelvis.translation) + Vec3{root_xz.x, 0, root_xz.z};
  pelvis.rotation = normalize(q * pelvis.rotation);
  anim::local_to_model(skel_, stand_local_.data(), stand_model_.data());
  alive_ = ragdoll_.create(world_, skel_, proxy_, stand_model_.data(), {0, 0, 0});
  if (!alive_) {
    KILN_LOG_ERROR("sandbox", "character demo: ragdoll creation failed");
    return;
  }
  character::Physicality body;
  body.mass = kMass;
  ctl_.init(ragdoll_, world_, skel_, stand_model_.data(), body, seed_++);
  down_time_ = 0.0f;
  getup_t_ = -1.0f;
}

void CharacterDemo::reset() { spawn({0, 0, 0}, 0.0f); }

void CharacterDemo::start_get_up() {
  // From whatever pose the body ended in to standing where it lies, facing where the pelvis points.
  ragdoll_.read_pose(stand_local_.data(), nullptr, getup_from_.data(), scratch_model_.data());
  const Transform pelvis_model = scratch_model_[J::pelvis];
  Vec3 fwd = rotate(pelvis_model.rotation, Vec3::unit_z());
  fwd.y = 0;
  const float yaw = length(fwd) > 0.2f ? std::atan2(fwd.x, fwd.z) : 0.0f;
  idle_.sample(0.0f, getup_to_.data());
  anim::strip_root_motion(getup_to_.data(), J::root, skel_.rest(J::root));
  const Quat q = yaw_quat(yaw);
  getup_to_[J::pelvis].translation = rotate(q, getup_to_[J::pelvis].translation) + Vec3{pelvis_model.translation.x, 0, pelvis_model.translation.z};
  getup_to_[J::pelvis].rotation = normalize(q * getup_to_[J::pelvis].rotation);
  getup_xz_ = {pelvis_model.translation.x, 0, pelvis_model.translation.z};
  getup_yaw_ = yaw;
  getup_t_ = 0.0f;
  character::get_up_blend(getup_from_.data(), getup_to_.data(), skel_.joint_count(), 0.0f, kGetUpSeconds, getup_local_.data());
  anim::local_to_model(skel_, getup_local_.data(), getup_model_.data());
  if (ctl_.state() == character::ReactionState::Kneeling) {
    KILN_LOG_INFO("sandbox", "character demo: getting up from a knee");
  } else {
    const character::Facing f = ragdoll_.facing();
    KILN_LOG_INFO("sandbox", "character demo: getting up (lay %s)",
                  f == character::Facing::Up ? "face up" : f == character::Facing::Down ? "face down" : "on its side");
  }
}

void CharacterDemo::step(Vec3 /*push_dir*/) {
  ZoneScopedN("CharacterDemo");
  if (!alive_) return;
  if (getup_t_ >= 0.0f) {
    getup_t_ += kDt;
    character::get_up_blend(getup_from_.data(), getup_to_.data(), skel_.joint_count(), getup_t_, kGetUpSeconds, getup_local_.data());
    anim::local_to_model(skel_, getup_local_.data(), getup_model_.data());
    if (getup_t_ >= kGetUpSeconds) spawn(getup_xz_, getup_yaw_);  // same pose the blend ended in: no pop
    return;
  }
  ctl_.update(kDt);
  world_.step(kDt);
  ++frames_;
  const character::ReactionState st = ctl_.state();
  if (st != last_state_ || (st == character::ReactionState::Falling && frames_ % 30 == 0)) {
    Transform pelvis, head;
    part_pose(0, pelvis), part_pose(3, head);
    float speed = 0;
    for (uint32_t i = 0; i < ragdoll_.part_count(); ++i) speed = max(speed, length(world_.linear_velocity(ragdoll_.body(i))));
    KILN_LOG_INFO("sandbox", "character demo: %s at frame %llu (pelvis y %.2f, head y %.2f, fastest part %.2f m/s)", state_name(),
                  static_cast<unsigned long long>(frames_), pelvis.translation.y, head.translation.y, speed);
    last_state_ = st;
  }
  if (st == character::ReactionState::Down || st == character::ReactionState::Kneeling) {
    down_time_ += kDt;
    if (down_time_ > (st == character::ReactionState::Down ? 1.2f : 2.0f)) start_get_up();
  }
}

void CharacterDemo::hit(DemoHit kind, Vec3 push_dir) {
  if (!alive_ || getup_t_ >= 0.0f) return;
  Vec3 dir = normalize_or(Vec3{push_dir.x, 0, push_dir.z}, Vec3::unit_z());
  auto rnd = [&] {
    rng_ = rng_ * 1664525u + 1013904223u;
    return static_cast<float>(rng_ >> 8) / 16777216.0f;
  };
  uint32_t part = 2;  // chest
  float strength = 0;
  switch (kind) {
    case DemoHit::Light: strength = 20.0f; break;
    case DemoHit::Medium: strength = 70.0f; break;
    case DemoHit::Heavy: strength = 190.0f; break;
    case DemoHit::Kick: part = 11, strength = 40.0f; break;  // left calf
    case DemoHit::Random: {
      part = static_cast<uint32_t>(rnd() * 16.0f) % 16;
      strength = 10.0f + 110.0f * rnd();
      const float a = (rnd() - 0.5f) * 1.6f;
      dir = rotate(yaw_quat(a), dir);
      break;
    }
  }
  const Vec3 at = world_.pose(ragdoll_.body(part)).position - dir * 0.1f;
  ctl_.impact(at, dir * strength);
  static const char* const kNames[] = {"light shove", "medium shove", "heavy shove", "kick to the shin", "random hit"};
  KILN_LOG_INFO("sandbox", "character demo: %s (%.0f N*s on part %u)", kNames[static_cast<int>(kind)], strength, part);
}

void CharacterDemo::run_script(uint64_t frame, Vec3 push_dir, int script) {
  if (script == 1) {  // kick only
    if (frame == 60) hit(DemoHit::Kick, push_dir);
    return;
  }
  switch (frame) {
    case 60: hit(DemoHit::Light, push_dir); break;
    case 150: hit(DemoHit::Medium, push_dir); break;
    case 330: hit(DemoHit::Heavy, push_dir); break;
    case 720: hit(DemoHit::Kick, push_dir); break;
    default: break;
  }
}

void CharacterDemo::part_pose(uint32_t i, Transform& out) const {
  const character::RagdollPart& p = proxy_.parts[i];
  Transform body;
  if (getup_t_ >= 0.0f) body = combine(getup_model_[p.bone], p.body_from_bone);
  else body = to_transform(world_.pose(ragdoll_.body(i)));
  out = body;  // shapes sit at the body origin
}

Vec3 CharacterDemo::focus() const {
  Transform t;
  part_pose(0, t);
  return {t.translation.x, 0.9f, t.translation.z};
}

const char* CharacterDemo::state_name() const {
  if (getup_t_ >= 0.0f) return "getting up";
  switch (ctl_.state()) {
    case character::ReactionState::Standing: return "standing";
    case character::ReactionState::Stepping: return "stepping";
    case character::ReactionState::Falling: return "falling";
    case character::ReactionState::Down: return "down";
    case character::ReactionState::Kneeling: return "kneeling";
  }
  return "?";
}

}  // namespace kiln::sandbox
