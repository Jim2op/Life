#include <kiln/character/jiggle.h>
#include <kiln/core/string_id.h>

#include <tracy/Tracy.hpp>

#include <cmath>

namespace kiln::character {

using namespace math;

namespace {

constexpr float kStep = 1.0f / 120.0f;

struct RegionDef {
  const char* parent;
  Vec3 offset;  // attachment point in the parent bone's space (rest pose, 1.75 m body)
};
const RegionDef kRegionDefs[static_cast<int>(JiggleRegion::Count)] = {
    {"spine_03", {0.06f, 0.02f, 0.10f}},    {"spine_03", {-0.06f, 0.02f, 0.10f}},   {"spine_01", {0.0f, 0.0f, 0.12f}},
    {"pelvis", {0.07f, -0.06f, -0.10f}},    {"pelvis", {-0.07f, -0.06f, -0.10f}},   {"thigh_l", {0.0f, -0.15f, 0.05f}},
    {"thigh_r", {0.0f, -0.15f, 0.05f}},     {"upperarm_l", {0.12f, -0.03f, 0.0f}},  {"upperarm_r", {-0.12f, -0.03f, 0.0f}},
    {"head", {0.04f, 0.04f, 0.07f}},        {"head", {-0.04f, 0.04f, 0.07f}},
};

float lerpf(float a, float b, float t) { return a + (b - a) * clamp(t, 0.0f, 1.0f); }

}  // namespace

void jiggle_params(const JiggleBody& b, const JiggleSupport& s, JiggleParams out[static_cast<int>(JiggleRegion::Count)]) {
  const float age = clamp((b.age - 30.0f) / 40.0f, 0.0f, 1.0f);
  auto region = [&](JiggleRegion r, float softness, float size, float f_firm, float f_soft, float lim_small, float lim_big,
                    bool enabled) {
    softness = clamp(softness + 0.2f * age - 0.3f * b.muscle, 0.0f, 1.0f);
    const float support = s.region[static_cast<int>(r)];
    JiggleParams p;
    p.frequency = lerpf(f_firm, f_soft, softness) * (1.0f + 1.5f * support);
    p.damping = lerpf(0.35f, 0.12f, softness) + 0.3f * support;
    p.limit = lerpf(lim_small, lim_big, size) * (1.0f - 0.6f * support) * b.height_scale;
    p.enabled = enabled;
    out[static_cast<int>(r)] = p;
  };
  const float chest_soft = 0.6f * b.fat + 0.4f * b.chest_size, chest_size = 0.6f * b.chest_size + 0.4f * b.fat;
  region(JiggleRegion::ChestL, chest_soft, chest_size, 5.0f, 2.2f, 0.006f, 0.05f, b.chest_size > 0.05f || b.fat > 0.3f);
  region(JiggleRegion::ChestR, chest_soft, chest_size, 5.0f, 2.2f, 0.006f, 0.05f, b.chest_size > 0.05f || b.fat > 0.3f);
  region(JiggleRegion::Belly, b.fat, 0.5f * b.belly_size + 0.5f * b.fat, 5.5f, 2.5f, 0.004f, 0.05f, true);
  region(JiggleRegion::GluteL, 0.6f * b.fat + 0.4f * b.glute_size, 0.5f * b.glute_size + 0.5f * b.fat, 5.0f, 2.5f, 0.004f, 0.04f, true);
  region(JiggleRegion::GluteR, 0.6f * b.fat + 0.4f * b.glute_size, 0.5f * b.glute_size + 0.5f * b.fat, 5.0f, 2.5f, 0.004f, 0.04f, true);
  region(JiggleRegion::ThighL, b.fat, b.fat, 7.0f, 3.0f, 0.003f, 0.025f, true);
  region(JiggleRegion::ThighR, b.fat, b.fat, 7.0f, 3.0f, 0.003f, 0.025f, true);
  region(JiggleRegion::UpperArmL, b.fat, b.fat, 7.0f, 3.2f, 0.002f, 0.02f, true);
  region(JiggleRegion::UpperArmR, b.fat, b.fat, 7.0f, 3.2f, 0.002f, 0.02f, true);
  region(JiggleRegion::CheekL, b.fat, 0.5f * b.fat + 0.5f * age, 9.0f, 5.0f, 0.001f, 0.008f, true);
  region(JiggleRegion::CheekR, b.fat, 0.5f * b.fat + 0.5f * age, 9.0f, 5.0f, 0.001f, 0.008f, true);
}

JiggleSystem::JiggleSystem(core::Allocator& a)
    : parent_bone_(a), rest_local_(a), anchor_(a), anchor_prev_(a), pos_(a), vel_(a), k_(a), c_(a), limit_(a), fade_(a),
      enabled_(a), lod_(a), body_(a) {}

JiggleHandle JiggleSystem::add(const anim::Skeleton& skel, const JiggleBody& body, const JiggleSupport& support,
                               const Transform* model) {
  const JiggleHandle h = characters_++;
  lod_.push_back(JiggleLod::Full);
  body_.push_back(body);
  JiggleParams params[kRegions];
  jiggle_params(body, support, params);
  for (uint32_t r = 0; r < kRegions; ++r) {
    const int32_t bone = skel.find(core::StringId{kRegionDefs[r].parent}.value());
    parent_bone_.push_back(bone);
    rest_local_.push_back(kRegionDefs[r].offset * body.height_scale);
    const Vec3 a = bone >= 0 ? model[bone].transform_point(rest_local_.back()) : Vec3{0, 0, 0};
    anchor_.push_back(a);
    anchor_prev_.push_back(a);
    pos_.push_back(a);
    vel_.push_back({0, 0, 0});
    const float w = kTwoPi * params[r].frequency;
    k_.push_back(w * w);
    c_.push_back(2.0f * params[r].damping * w);
    limit_.push_back(params[r].limit);
    fade_.push_back(1.0f);
    enabled_.push_back(params[r].enabled && bone >= 0 ? 1 : 0);
  }
  return h;
}

void JiggleSystem::set_lod(JiggleHandle h, JiggleLod lod) { lod_[h] = lod; }

void JiggleSystem::set_support(JiggleHandle h, const JiggleSupport& support) {
  JiggleParams params[kRegions];
  jiggle_params(body_[h], support, params);
  for (uint32_t r = 0; r < kRegions; ++r) {
    const uint32_t i = h * kRegions + r;
    const float w = kTwoPi * params[r].frequency;
    k_[i] = w * w;
    c_[i] = 2.0f * params[r].damping * w;
    limit_[i] = params[r].limit;
  }
}

void JiggleSystem::set_pose(JiggleHandle h, const Transform* model) {
  for (uint32_t r = 0; r < kRegions; ++r) {
    const uint32_t i = h * kRegions + r;
    if (parent_bone_[i] >= 0) anchor_[i] = model[parent_bone_[i]].transform_point(rest_local_[i]);
  }
}

void JiggleSystem::update(float dt) {
  ZoneScoped;
  accumulator_ += dt;
  uint32_t n = static_cast<uint32_t>(accumulator_ / kStep);
  if (n > 12) n = 12;  // far behind (hitch, breakpoint): don't spiral
  accumulator_ -= static_cast<float>(n) * kStep;
  if (accumulator_ > kStep) accumulator_ = 0.0f;
  // The anchors move from last frame's to this frame's positions across the substeps.
  const uint32_t points = static_cast<uint32_t>(pos_.size());
  for (uint32_t s = 1; s <= n; ++s) {
    const float t0 = static_cast<float>(s - 1) / static_cast<float>(n), t1 = static_cast<float>(s) / static_cast<float>(n);
    for (uint32_t i = 0; i < points; ++i) {
      const Vec3 a0 = lerp(anchor_prev_[i], anchor_[i], t0), a1 = lerp(anchor_prev_[i], anchor_[i], t1);
      const Vec3 anchor_vel = (a1 - a0) * (1.0f / kStep);
      const JiggleLod lod = lod_[i / kRegions];
      if (!enabled_[i]) {
        pos_[i] = a1;
        vel_[i] = anchor_vel;
        continue;
      }
      if (lod == JiggleLod::Off) {  // fade the current offset out (time constant ~0.2 s: no visible pop)
        const Vec3 off = (pos_[i] - a0) * 0.96f;
        pos_[i] = a1 + off;
        vel_[i] = anchor_vel;
        continue;
      }
      // Damped spring towards the moving anchor (semi-implicit Euler).
      const Vec3 acc = (a1 - pos_[i]) * k_[i] - (vel_[i] - anchor_vel) * c_[i];
      vel_[i] += acc * kStep;
      pos_[i] += vel_[i] * kStep;
      Vec3 off = pos_[i] - a1;
      if (lod == JiggleLod::Mid) {  // vertical only: side motion fades
        off.x *= 0.9f;
        off.z *= 0.9f;
        vel_[i].x = anchor_vel.x;
        vel_[i].z = anchor_vel.z;
      }
      const float len = length(off);
      if (len > limit_[i]) {  // travel limit: clamp and remove the outward velocity
        const Vec3 dir = off / len;
        off = dir * limit_[i];
        const float out = dot(vel_[i] - anchor_vel, dir);
        if (out > 0) vel_[i] -= dir * out;
      }
      pos_[i] = a1 + off;
    }
  }
  for (uint32_t i = 0; i < points; ++i) anchor_prev_[i] = anchor_[i];
}

Vec3 JiggleSystem::offset(JiggleHandle h, JiggleRegion r) const {
  const uint32_t i = h * kRegions + static_cast<uint32_t>(r);
  return pos_[i] - anchor_prev_[i];
}

float JiggleSystem::limit(JiggleHandle h, JiggleRegion r) const { return limit_[h * kRegions + static_cast<uint32_t>(r)]; }

}  // namespace kiln::character
