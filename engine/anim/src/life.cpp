#include <kiln/anim/ik.h>
#include <kiln/anim/life.h>
#include <kiln/core/hash.h>
#include <kiln/core/string_id.h>

#include <tracy/Tracy.hpp>

namespace kiln::anim {

using namespace math;

namespace {
constexpr float kCalmBpm = 14.0f;
constexpr float kBlinkClose = 0.06f, kBlinkOpen = 0.09f;
int32_t find(const Skeleton& s, const char* name) { return s.find(core::StringId{name}.value()); }
Quat rx(float rad) { return Quat::from_axis_angle(Vec3::unit_x(), rad); }
Quat ry(float rad) { return Quat::from_axis_angle(Vec3::unit_y(), rad); }
Quat rz(float rad) { return Quat::from_axis_angle(Vec3::unit_z(), rad); }
}  // namespace

void LifeLayer::init(const Skeleton& s, uint64_t seed) {
  pelvis_ = find(s, "pelvis");
  spine1_ = find(s, "spine_01");
  spine2_ = find(s, "spine_02");
  spine3_ = find(s, "spine_03");
  neck_ = find(s, "neck_01");
  head_ = find(s, "head");
  eye_l_ = find(s, "eye_l");
  eye_r_ = find(s, "eye_r");
  clav_l_ = find(s, "clavicle_l");
  clav_r_ = find(s, "clavicle_r");
  thigh_l_ = find(s, "thigh_l");
  calf_l_ = find(s, "calf_l");
  foot_l_ = find(s, "foot_l");
  thigh_r_ = find(s, "thigh_r");
  calf_r_ = find(s, "calf_r");
  foot_r_ = find(s, "foot_r");
  seed_ = core::mix64(seed ^ 0x6c69666500000000ull);
  rng_ = seed_ | 1;
  time_ = 0.0;
  rate_scale_ = 0.9f + 0.2f * next_random();
  amp_scale_ = 0.85f + 0.3f * next_random();
  breath_phase_ = kTwoPi * next_random();
  exertion_smoothed_ = 0.0f;
  next_blink_ = 1.0f + 4.0f * next_random();
  blink_t_ = -1.0f;
  next_saccade_ = 0.3f + next_random();
  gaze_target_[0] = gaze_target_[1] = gaze_[0] = gaze_[1] = 0.0f;
}

float LifeLayer::next_random() {
  rng_ ^= rng_ >> 12;
  rng_ ^= rng_ << 25;
  rng_ ^= rng_ >> 27;
  return static_cast<float>((rng_ * 0x2545F4914F6CDD1Dull) >> 40) / 16777216.0f;
}

// Seeded 1D gradient noise in about [-1, 1]: smooth and never repeats.
float LifeLayer::noise(uint32_t channel, float x) const {
  const float fl = std::floor(x);
  const int64_t i = static_cast<int64_t>(fl);
  const float f = x - fl;
  auto grad = [&](int64_t k) {
    const uint64_t h = core::mix64(seed_ ^ (uint64_t{channel} << 48) ^ static_cast<uint64_t>(k));
    return static_cast<float>(h >> 40) / 8388608.0f - 1.0f;  // [-1, 1)
  };
  const float u = f * f * f * (f * (f * 6.0f - 15.0f) + 10.0f);
  return 2.0f * lerp(grad(i) * f, grad(i + 1) * (f - 1.0f), u);
}

float LifeLayer::breaths_per_minute() const { return kCalmBpm * rate_scale_ * (1.0f + 1.8f * exertion_smoothed_); }

float LifeLayer::breath() const { return 0.5f - 0.5f * std::cos(breath_phase_); }

float LifeLayer::blink() const {
  if (blink_t_ < 0.0f) return 0.0f;
  if (blink_t_ < kBlinkClose) return blink_t_ / kBlinkClose;
  return clamp(1.0f - (blink_t_ - kBlinkClose) / kBlinkOpen, 0.0f, 1.0f);
}

void LifeLayer::update(float dt, float exertion) {
  time_ += dt;
  // Asymmetric smoothing: get out of breath quickly, recover over ~30 s (3 time constants).
  const float tau = exertion > exertion_smoothed_ ? 0.7f : 10.0f;
  exertion_smoothed_ += (exertion - exertion_smoothed_) * min(1.0f, dt / tau);
  breath_phase_ += kTwoPi * breaths_per_minute() / 60.0f * dt;
  if (breath_phase_ > kTwoPi) breath_phase_ -= kTwoPi;

  if (blink_t_ >= 0.0f) {
    blink_t_ += dt;
    if (blink_t_ > kBlinkClose + kBlinkOpen) {
      blink_t_ = -1.0f;
      next_blink_ = 2.0f + 8.0f * next_random();  // 2-10 s between blinks
    }
  } else if ((next_blink_ -= dt) <= 0.0f) {
    blink_t_ = 0.0f;
  }

  if ((next_saccade_ -= dt) <= 0.0f) {
    gaze_target_[0] = radians(8.0f) * (next_random() - 0.5f);
    gaze_target_[1] = radians(5.0f) * (next_random() - 0.5f);
    next_saccade_ = 0.3f + 1.2f * next_random();
  }
  const float k = min(1.0f, dt * 30.0f);  // saccades are fast
  gaze_[0] += (gaze_target_[0] - gaze_[0]) * k;
  gaze_[1] += (gaze_target_[1] - gaze_[1]) * k;
}

void LifeLayer::apply(const Skeleton& s, Transform* local, Transform* model, LifeLod lod) const {
  ZoneScoped;
  if (lod == LifeLod::Off) {
    local_to_model(s, local, model);
    return;
  }
  local_to_model(s, local, model);
  const bool legs = thigh_l_ >= 0 && calf_l_ >= 0 && foot_l_ >= 0 && thigh_r_ >= 0 && calf_r_ >= 0 && foot_r_ >= 0;
  Vec3 foot_l, foot_r;
  if (legs) {
    foot_l = model[foot_l_].translation;
    foot_r = model[foot_r_].translation;
  }
  const float t = static_cast<float>(time_);
  const float depth = amp_scale_ * (1.0f + 1.5f * exertion_smoothed_);
  const float b = breath() * depth;

  // Breathing: chest lifts and opens, shoulders rise slightly.
  if (spine2_ >= 0) local[spine2_].rotation = local[spine2_].rotation * rx(radians(-1.2f) * b);
  if (spine3_ >= 0) local[spine3_].rotation = local[spine3_].rotation * rx(radians(-0.8f) * b);
  if (clav_l_ >= 0) local[clav_l_].rotation = local[clav_l_].rotation * rz(radians(1.0f) * b);
  if (clav_r_ >= 0) local[clav_r_].rotation = local[clav_r_].rotation * rz(radians(-1.0f) * b);

  // Weight shift and sway (slow, non-repeating).
  if (pelvis_ >= 0) {
    local[pelvis_].translation.x += 0.02f * amp_scale_ * noise(1, t * 0.07f);
    local[pelvis_].translation.z += 0.006f * amp_scale_ * noise(2, t * 0.09f);
  }
  if (spine1_ >= 0) local[spine1_].rotation = local[spine1_].rotation * rz(radians(0.6f) * amp_scale_ * noise(3, t * 0.11f));

  if (lod == LifeLod::Full) {
    if (neck_ >= 0)
      local[neck_].rotation = local[neck_].rotation * ry(radians(2.0f) * noise(4, t * 0.13f)) * rx(radians(1.5f) * noise(5, t * 0.10f));
    if (eye_l_ >= 0) local[eye_l_].rotation = local[eye_l_].rotation * ry(gaze_[0]) * rx(gaze_[1]);
    if (eye_r_ >= 0) local[eye_r_].rotation = local[eye_r_].rotation * ry(gaze_[0]) * rx(gaze_[1]);
  }

  local_to_model(s, local, model);
  if (legs) {  // keep the feet where the animation put them
    const Vec3 fwd = rotate(model[pelvis_ >= 0 ? pelvis_ : 0].rotation, Vec3::unit_z());
    two_bone_ik(s, local, model, static_cast<uint32_t>(thigh_l_), static_cast<uint32_t>(calf_l_),
                static_cast<uint32_t>(foot_l_), foot_l, model[calf_l_].translation + fwd * 0.5f);
    two_bone_ik(s, local, model, static_cast<uint32_t>(thigh_r_), static_cast<uint32_t>(calf_r_),
                static_cast<uint32_t>(foot_r_), foot_r, model[calf_r_].translation + fwd * 0.5f);
    local_to_model(s, local, model);  // children of the feet
  }
}

}  // namespace kiln::anim
