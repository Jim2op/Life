#include <kiln/anim/ik.h>
#include <kiln/character/reaction.h>
#include <kiln/core/hash.h>
#include <kiln/core/string_id.h>

#include <tracy/Tracy.hpp>

#include <cmath>

namespace kiln::character {

using namespace math;

namespace {
constexpr float kGravity = 9.81f;
constexpr float kLocalShare = 0.3f;  // share of an impact applied to the struck part while standing
Vec3 flat(Vec3 v) { return {v.x, 0.0f, v.z}; }
Quat rx(float rad) { return Quat::from_axis_angle(Vec3::unit_x(), rad); }
Transform inverse_rigid(const Transform& t) {
  const Quat inv = conjugate(t.rotation);
  return {rotate(inv, -t.translation), inv, {1, 1, 1}};
}
}  // namespace

float ReactionController::random() {
  rng_ ^= rng_ >> 12;
  rng_ ^= rng_ << 25;
  rng_ ^= rng_ >> 27;
  return static_cast<float>((rng_ * 0x2545F4914F6CDD1Dull) >> 40) / 16777216.0f;
}

void ReactionController::init(Ragdoll& ragdoll, physics::PhysicsWorld& world, const anim::Skeleton& skel,
                              const Transform* stand_model, const Physicality& body, uint64_t seed) {
  ragdoll_ = &ragdoll;
  world_ = &world;
  skel_ = &skel;
  body_ = body;
  rng_ = core::mix64(seed ^ 0x7265616374ull) | 1;
  const uint32_t n = skel.joint_count();
  stand_local_.resize(n);
  drive_local_.resize(n);
  drive_model_.resize(n);
  for (uint32_t j = 0; j < n; ++j) {
    const int32_t p = skel.parent(j);
    stand_local_[j] = p >= 0 ? combine(inverse_rigid(stand_model[p]), stand_model[j]) : stand_model[j];
  }
  auto find = [&](const char* name) { return skel.find(core::StringId{name}.value()); };
  pelvis_j_ = find("pelvis");
  neck_j_ = find("neck_01");
  spine_j_ = find("spine_02");
  clavicle_[0] = find("clavicle_l"), clavicle_[1] = find("clavicle_r");
  thigh_[0] = find("thigh_l"), thigh_[1] = find("thigh_r");
  calf_[0] = find("calf_l"), calf_[1] = find("calf_r");
  foot_[0] = find("foot_l"), foot_[1] = find("foot_r");
  upperarm_[0] = find("upperarm_l"), upperarm_[1] = find("upperarm_r");
  lowerarm_[0] = find("lowerarm_l"), lowerarm_[1] = find("lowerarm_r");
  pelvis_ = stand_model[pelvis_j_].translation;
  stand_facing_ = stand_model[pelvis_j_].rotation;
  for (int f = 0; f < 2; ++f) stand_foot_model_[f] = stand_model[foot_[f]].rotation;
  pelvis_height_ = pelvis_.y;
  for (int f = 0; f < 2; ++f) feet_[f] = {stand_model[foot_[f]].translation, {0, 0, 0}, {0, 0, 0}, -1.0f};
  velocity_ = {0, 0, 0};
  state_ = ReactionState::Standing;
  stats_ = {};
  delay_ = 0;
  time_ = 0;
  kneel_ = 0;
  brace_ = 0;
  fall_t_ = 0;
  relax_ = 0;
  settle_t_ = 0;
  still_t_ = 0;
  backward_ = false;
  brace_spread_ = random();
  flinch_ = 0;
  step_time_ = 0.30f + 0.10f * random();  // seeded variation
  ragdoll.drive_to(stand_model);
  ragdoll.set_muscle(0.9f + 0.2f * random());
  ragdoll.set_root_drive(30.0f);
}

Vec3 ReactionController::measured_foot(int f) const {
  for (uint32_t i = 0; i < ragdoll_->part_count(); ++i) {
    const RagdollPart& part = ragdoll_->part(i);
    if (static_cast<int32_t>(part.bone) != foot_[f]) continue;
    const physics::Pose body = world_->pose(ragdoll_->body(i));  // bone = body * inverse(body_from_bone)
    return body.position - rotate(body.rotation, rotate(conjugate(part.body_from_bone.rotation), part.body_from_bone.translation));
  }
  return feet_[f].planted;
}

Vec3 ReactionController::support_center() const { return flat((feet_[0].planted + feet_[1].planted) * 0.5f); }

// Support area: the segment between the planted feet, widened by half a foot length.
bool ReactionController::inside_support(Vec3 p) const {
  const Vec3 a = flat(feet_[0].planted), b = flat(feet_[1].planted), q = flat(p);
  const Vec3 ab = b - a;
  const float t = length_sq(ab) > 1e-8f ? clamp(dot(q - a, ab) / length_sq(ab), 0.0f, 1.0f) : 0.0f;
  return distance(q, a + ab * t) <= 0.12f * body_.height_scale;
}

Vec3 ReactionController::capture_point() const {
  const float omega = std::sqrt(kGravity / pelvis_height_);
  return flat(pelvis_) + velocity_ / omega;
}

void ReactionController::impact(Vec3 point, Vec3 impulse) {
  // The struck part takes a local share (it really moves, the motors pull it back); the rest is
  // whole-body momentum handled below. Applying all of it to one ~10 kg part as well would count
  // the shove twice and spin the body like a clothesline hit. Once falling, everything is physics.
  const bool limp = state_ == ReactionState::Falling || state_ == ReactionState::Down;
  const int32_t part = ragdoll_->apply_hit(point, impulse * (limp ? 1.0f : kLocalShare));
  // Flinch: amplitude grows with the hit, shape is seeded per impact.
  const float strength = clamp(length(impulse) / 60.0f, 0.5f, 1.0f);
  flinch_ = max(flinch_, strength);
  const float signs = random() < 0.5f ? -1.0f : 1.0f;
  flinch_axis_[0] = radians(12.0f + 18.0f * random()) * signs;                 // look away
  flinch_axis_[1] = radians(-5.0f + 15.0f * random());                         // duck
  flinch_axis_[2] = radians(-8.0f + 16.0f * random());                         // torso twist
  flinch_axis_[3] = radians(2.0f + 8.0f * random());                           // hunch forward
  flinch_axis_[4] = radians(4.0f + 10.0f * random()), flinch_axis_[5] = radians(4.0f + 10.0f * random());  // shoulders up
  // Motor gains vary per reaction (tensed vs caught off guard), unless already falling slack.
  if (state_ != ReactionState::Falling && state_ != ReactionState::Down) ragdoll_->set_muscle(0.85f + 0.3f * random());
  if (state_ == ReactionState::Falling || state_ == ReactionState::Down) return;
  const uint32_t bone = part >= 0 ? ragdoll_->part(static_cast<uint32_t>(part)).bone : 0;
  const bool leg = static_cast<int32_t>(bone) == calf_[0] || static_cast<int32_t>(bone) == calf_[1] ||
                   static_cast<int32_t>(bone) == foot_[0] || static_cast<int32_t>(bone) == foot_[1];
  if (leg && length(impulse) > 15.0f * body_.mass / 75.0f) {
    start_kneel(static_cast<int32_t>(bone) == calf_[0] || static_cast<int32_t>(bone) == foot_[0]);
    return;
  }
  // Whole-body momentum. Stronger, better balanced bodies give a little less.
  velocity_ += flat(impulse) * (1.0f / body_.mass) * (1.0f - 0.15f * body_.balance_skill);
  delay_ = body_.reaction_delay + 0.08f * random();
  still_t_ = 0.0f;
}

void ReactionController::start_fall() {
  state_ = ReactionState::Falling;
  stats_.fell = true;
  fall_dir_ = normalize_or(velocity_, Vec3::unit_z());
  // Fall direction in the body's own frame (the character may face any way).
  fall_local_ = rotate(conjugate(stand_facing_), fall_dir_);
  fall_local_.y = 0.0f;
  fall_local_ = normalize_or(fall_local_, Vec3::unit_z());
  backward_ = fall_local_.z < -0.3f;
  fall_t_ = 0.0f;
  relax_ = 0.0f;
  ragdoll_->set_root_drive(0.0f);
  slack_muscle_ = 0.3f + 0.1f * random();
  ragdoll_->set_muscle(slack_muscle_);
  // Protective reflex: the arms stay firm so they can reach out and take the landing.
  arm_muscle_ = (0.8f + 0.3f * body_.strength) * (0.9f + 0.2f * random());
  const float arm = arm_muscle_;
  for (uint32_t i = 0; i < ragdoll_->part_count(); ++i) {
    const int32_t b = static_cast<int32_t>(ragdoll_->part(i).bone);
    if (b == upperarm_[0] || b == upperarm_[1] || b == lowerarm_[0] || b == lowerarm_[1]) ragdoll_->set_part_muscle(i, arm);
  }
  // The root drive was carrying the body along with the controller; top it up to the momentum it
  // should have (only the difference: the bodies already move with roughly the pelvis's velocity).
  const Vec3 carried = flat(world_->linear_velocity(ragdoll_->body(0)));
  for (uint32_t i = 0; i < ragdoll_->part_count(); ++i) {
    const physics::BodyId b = ragdoll_->body(i);
    const float height_share = clamp((world_->pose(b).position.y) / (1.6f * body_.height_scale), 0.0f, 1.0f);
    // Feet keep some grip, so the top moves a bit more than the bottom (a topple, not a launch).
    world_->set_velocity(b, world_->linear_velocity(b) + velocity_ * (0.8f + 0.4f * height_share) - carried,
                         world_->angular_velocity(b));
  }
}

void ReactionController::start_kneel(bool left_leg) {
  state_ = ReactionState::Kneeling;
  kneel_left_ = left_leg;
  velocity_ = velocity_ * 0.3f;
}

void ReactionController::update(float dt) {
  ZoneScoped;
  time_ += dt;
  if (state_ == ReactionState::Standing || state_ == ReactionState::Stepping) {
    pelvis_ += velocity_ * dt;
    const Vec3 cp = capture_point();
    const bool swinging = feet_[0].t >= 0.0f || feet_[1].t >= 0.0f;
    if (inside_support(cp) && !swinging) {
      // Ankle/hip strategy: bleed off the remaining momentum in place.
      const float k = 3.0f + 4.0f * body_.strength;
      velocity_ *= max(0.0f, 1.0f - dt * k);
      state_ = ReactionState::Standing;
      // Standing still: let each planted foot drift onto where the foot really is (steps never
      // land exactly on the plan), so the hip motors don't strain against a foot held by friction.
      still_t_ = length_sq(velocity_) < 0.01f ? still_t_ + dt : 0.0f;
      if (still_t_ > 0.5f) {  // only once recovery is over, not in the pauses between steps
        // Move the pelvis target with the feet's average correction so the stance (and the
        // capture point's place in it) is unchanged: only the whole body's reference shifts.
        const float k_sync = min(1.0f, dt * 3.0f);
        Vec3 shift{0, 0, 0};
        for (int f = 0; f < 2; ++f) {
          const Vec3 at = measured_foot(f);
          const Vec3 d{(at.x - feet_[f].planted.x) * k_sync, 0.0f, (at.z - feet_[f].planted.z) * k_sync};
          feet_[f].planted += d;
          shift += d * 0.5f;
        }
        pelvis_ += shift;
      }
    } else if (delay_ > 0.0f) {
      still_t_ = 0.0f;
      delay_ -= dt;
    } else if (!swinging) {
      const float reach = 0.55f * body_.height_scale * (0.85f + 0.3f * body_.balance_skill) * (0.9f + 0.2f * random());
      const Vec3 center = support_center();
      if (distance(cp, center) > reach * 2.2f || stats_.steps >= 4) {
        start_fall();
      } else {
        // Step with the trailing foot (the one further from the capture point).
        const int f = distance(flat(feet_[0].planted), cp) >= distance(flat(feet_[1].planted), cp) ? 0 : 1;
        const Vec3 dir = normalize_or(cp - center, Vec3::unit_z());
        const Vec3 side = normalize_or(cross(Vec3::unit_y(), dir), Vec3::unit_x()) * (f == 0 ? 1.0f : -1.0f);
        Vec3 target = cp + dir * 0.05f + side * (0.09f * body_.height_scale);
        const Vec3 from = flat(feet_[f].planted);
        const Vec3 move = target - from;
        const float max_len = reach * (1.0f + 0.1f * random());
        if (length(move) > max_len) target = from + normalize(move) * max_len;
        feet_[f].from = feet_[f].planted;
        feet_[f].to = Vec3{target.x, feet_[f].planted.y, target.z};
        feet_[f].t = 0.0f;
        state_ = ReactionState::Stepping;
      }
    }
    // The hips can't get further from the feet than the legs reach: past that, balance is lost
    // whatever the stepping logic hoped (without this the root drive drags the pelvis away from
    // planted feet and the leg motors fold into impossible poses).
    if (state_ != ReactionState::Falling) {
      float nearest = 1e9f;
      for (const Foot& foot : feet_) {
        const Vec3 at = foot.t >= 0.0f ? lerp(foot.from, foot.to, smoothstep(0.0f, 1.0f, foot.t)) : foot.planted;
        nearest = min(nearest, distance(flat(pelvis_), flat(at)));
      }
      if (nearest > 0.5f * body_.height_scale) start_fall();
    }
    for (Foot& foot : feet_) {
      if (foot.t < 0.0f) continue;
      foot.t += dt / step_time_;
      if (foot.t >= 1.0f) {
        foot.t = -1.0f;
        stats_.step_distance += distance(flat(foot.from), flat(foot.to));
        foot.planted = foot.to;
        ++stats_.steps;
        velocity_ *= 0.55f;  // the new support brakes the body
      }
    }
  } else if (state_ == ReactionState::Falling) {
    brace_ = min(1.0f, brace_ + dt / 0.25f);
    const Vec3 chest = world_->pose(ragdoll_->body(2)).position;
    if (!stats_.braced && chest.y < 0.6f * body_.height_scale) {
      for (uint32_t hand : {6u, 9u}) {
        const Vec3 h = world_->pose(ragdoll_->body(hand)).position;
        if (h.y < chest.y && dot(flat(h - chest), fall_dir_) > 0.0f) stats_.braced = true;
      }
    }
    fall_t_ += dt;
    // Once the body has landed the protective tension goes: arms relax, the body lies still.
    const float pelvis_y = world_->pose(ragdoll_->body(0)).position.y;
    if (relax_ <= 0.0f && (fall_t_ > 0.9f || chest.y < 0.3f * body_.height_scale || pelvis_y < 0.35f * body_.height_scale))
      relax_ = 1e-4f;
    if (relax_ > 0.0f) {
      relax_ = min(1.0f, relax_ + dt / 0.5f);
      const float arm = arm_muscle_ + (0.5f * slack_muscle_ - arm_muscle_) * relax_;
      for (uint32_t i = 0; i < ragdoll_->part_count(); ++i) {
        const int32_t b = static_cast<int32_t>(ragdoll_->part(i).bone);
        const bool is_arm = b == upperarm_[0] || b == upperarm_[1] || b == lowerarm_[0] || b == lowerarm_[1];
        ragdoll_->set_part_muscle(i, is_arm ? arm : slack_muscle_ * (1.0f - 0.5f * relax_));
      }
    }
    // Down once still, or after a timeout (the plan's "ragdolls time out"): something lying on a
    // slope or a twitchy pile must not stay "falling" forever.
    // A fully relaxed body still sways a little on its slack motors; accept that as lying still.
    settle_t_ = ragdoll_->settled(relax_ >= 1.0f ? 0.5f : 0.25f) ? settle_t_ + dt : 0.0f;
    if (fall_t_ > 0.6f && (settle_t_ > 0.25f || fall_t_ > 4.0f)) state_ = ReactionState::Down;
  } else if (state_ == ReactionState::Kneeling) {
    kneel_ = min(1.0f, kneel_ + dt / 0.4f);
    pelvis_ += velocity_ * dt;
    velocity_ *= max(0.0f, 1.0f - dt * 4.0f);
  }
  flinch_ *= max(0.0f, 1.0f - dt * 1.8f);
  if (state_ != ReactionState::Down) build_drive_pose(dt);
  ragdoll_->pre_step(dt);
}

void ReactionController::build_drive_pose(float /*dt*/) {
  const uint32_t n = skel_->joint_count();
  for (uint32_t j = 0; j < n; ++j) drive_local_[j] = stand_local_[j];
  const float h = body_.height_scale;
  // Pelvis where the controller wants it (kneeling lowers it onto the knee).
  Vec3 pelvis = pelvis_;
  pelvis.y = pelvis_height_ - 0.45f * h * kneel_;
  drive_local_[static_cast<uint32_t>(pelvis_j_)].translation = pelvis;  // root sits at the origin
  if (flinch_ > 1e-3f) {
    const float f = flinch_;
    auto add = [&](int32_t j, Quat q) {
      if (j >= 0) drive_local_[static_cast<uint32_t>(j)].rotation = normalize(q * drive_local_[static_cast<uint32_t>(j)].rotation);
    };
    add(neck_j_, Quat::from_axis_angle(Vec3::unit_y(), flinch_axis_[0] * f) * rx(flinch_axis_[1] * f));
    add(spine_j_, Quat::from_axis_angle(Vec3::unit_y(), flinch_axis_[2] * f) * rx(flinch_axis_[3] * f));
    add(clavicle_[0], Quat::from_axis_angle(Vec3::unit_z(), flinch_axis_[4] * f));
    add(clavicle_[1], Quat::from_axis_angle(Vec3::unit_z(), -flinch_axis_[5] * f));
  }
  if (state_ == ReactionState::Falling) {
    // Knees and hips buckle as the fall starts: the pelvis drops first (people sit down into a
    // backward fall and fold into a forward one) instead of toppling like a plank.
    const float c = min(1.0f, fall_t_ / 0.35f) * (1.0f - relax_);  // legs ease out straight once down
    const float hip = backward_ ? -45.0f : -25.0f, knee = backward_ ? 75.0f : 45.0f;
    for (int s = 0; s < 2; ++s) {
      const uint32_t th = static_cast<uint32_t>(thigh_[s]), ca = static_cast<uint32_t>(calf_[s]);
      drive_local_[th].rotation = nlerp(stand_local_[th].rotation, rx(radians(hip)), c);
      drive_local_[ca].rotation = nlerp(stand_local_[ca].rotation, rx(radians(knee)), c);
    }
    // Curl the trunk slightly forward (protects the head in a backward fall).
    if (spine_j_ >= 0 && backward_) {
      const uint32_t sp = static_cast<uint32_t>(spine_j_);
      drive_local_[sp].rotation = nlerp(stand_local_[sp].rotation, rx(radians(20.0f)), c);
    }
  }
  const float brace = brace_ * (1.0f - relax_);
  if (brace > 0.0f) {  // reflex: arms reach towards the fall, head tucks
    // Relative to the torso. Forward: shoulders flex forward (and a little up), so as the torso
    // pitches into the fall the arms end up pointing ahead and down at the ground. Backward: hands
    // go back and down, to the ground behind.
    const Vec3 reach_dir = backward_ ? normalize(fall_local_ * 0.55f + Vec3{0, -0.8f, 0})
                                     : normalize(fall_local_ * 0.9f + Vec3{0, 0.15f + 0.2f * brace_spread_, 0});
    for (int s = 0; s < 2; ++s) {
      const Vec3 rest_dir{s == 0 ? 1.0f : -1.0f, 0, 0};
      const Quat aim = Quat::from_to(rest_dir, reach_dir);
      const uint32_t ua = static_cast<uint32_t>(upperarm_[s]), la = static_cast<uint32_t>(lowerarm_[s]);
      drive_local_[ua].rotation = nlerp(stand_local_[ua].rotation, aim, brace);
      drive_local_[la].rotation = nlerp(stand_local_[la].rotation, Quat::from_axis_angle(Vec3::unit_y(), radians(s == 0 ? -20.0f : 20.0f)), brace);
    }
    const uint32_t neck = static_cast<uint32_t>(neck_j_);
    drive_local_[neck].rotation = nlerp(stand_local_[neck].rotation, rx(radians(backward_ ? 40.0f : 25.0f)), brace_);  // chin tuck
  }
  anim::local_to_model(*skel_, drive_local_.data(), drive_model_.data());
  // Feet: IK to their planted / swinging positions. Kneeling is IK too: the other foot stays
  // planted (a lunge) and the kneeling leg's foot slides back under and behind the dropping
  // pelvis, so the knee goes down. Fixed hip/knee angles here would ask the planted front foot to
  // swing forward along the floor, and the hip motor's reaction torque flips the pelvis over.
  if (state_ != ReactionState::Falling) {
    const Vec3 fwd = rotate(drive_model_[static_cast<uint32_t>(pelvis_j_)].rotation, Vec3::unit_z());
    const Vec3 fwd_flat = normalize_or(flat(fwd), Vec3::unit_z());
    for (int f = 0; f < 2; ++f) {
      Vec3 target = feet_[f].planted;
      if (feet_[f].t >= 0.0f) {
        const float s = smoothstep(0.0f, 1.0f, feet_[f].t);
        target = lerp(feet_[f].from, feet_[f].to, s) + Vec3{0, 0.08f * h * std::sin(kPi * feet_[f].t), 0};
      }
      const bool kneeling_leg = kneel_ > 0.0f && f == (kneel_left_ ? 0 : 1);
      if (kneeling_leg) {
        Vec3 side = flat(feet_[f].planted - pelvis_);
        side -= fwd_flat * dot(side, fwd_flat);
        const Vec3 behind = flat(pelvis_) + side - fwd_flat * (0.42f * h);
        const Vec3 kneel_target{behind.x, feet_[f].planted.y, behind.z};
        target = lerp(target, kneel_target, smoothstep(0.0f, 1.0f, kneel_));
      }
      const uint32_t th = static_cast<uint32_t>(thigh_[f]), ca = static_cast<uint32_t>(calf_[f]), fo = static_cast<uint32_t>(foot_[f]);
      anim::two_bone_ik(*skel_, drive_local_.data(), drive_model_.data(), th, ca, fo, target, drive_model_[ca].translation + fwd * 0.5f);
      // Keep the sole flat as it was standing (yawed with the body), whatever the leg angles: the
      // foot is on the floor, so a tilted target would only make the ankle motor fight the ground.
      anim::local_to_model(*skel_, drive_local_.data(), drive_model_.data());
      const Quat flat_foot = stand_foot_model_[f];
      drive_local_[fo].rotation = normalize(conjugate(drive_model_[ca].rotation) * flat_foot);
    }
    anim::local_to_model(*skel_, drive_local_.data(), drive_model_.data());
  }
  ragdoll_->drive_to(drive_model_.data());
}

}  // namespace kiln::character
