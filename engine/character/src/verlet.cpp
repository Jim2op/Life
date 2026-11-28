#include <kiln/character/verlet.h>

#include <tracy/Tracy.hpp>

namespace kiln::character {

using namespace math;

VerletChain::VerletChain(core::Allocator& a) : pos_(a), prev_(a) {}

void VerletChain::init(const ChainSettings& s, Vec3 root, Vec3 direction) {
  settings_ = s;
  const Vec3 dir = normalize_or(direction, Vec3{0, -1, 0});
  pos_.resize(s.particles);
  prev_.resize(s.particles);
  for (uint32_t i = 0; i < s.particles; ++i) pos_[i] = prev_[i] = root + dir * (s.segment * static_cast<float>(i));
  last_root_ = root;
  accumulator_ = 0.0f;
}

float VerletChain::length() const {
  float l = 0;
  for (uint32_t i = 1; i < pos_.size(); ++i) l += distance(pos_[i], pos_[i - 1]);
  return l;
}

void VerletChain::update(float dt, Vec3 root, const CapsuleCollider* colliders, uint32_t n, float ground_y, Vec3 gravity) {
  ZoneScoped;
  if (pos_.empty()) return;
  if (distance(root, last_root_) > settings_.teleport_distance) {  // respawn/cut: move everything along
    const Vec3 d = root - last_root_;
    for (uint32_t i = 0; i < pos_.size(); ++i) pos_[i] += d, prev_[i] += d;
    last_root_ = root;
  }
  accumulator_ += dt;
  uint32_t steps = 0;
  const Vec3 from = last_root_;
  const float total = accumulator_;
  while (accumulator_ >= settings_.step && steps < 16) {
    accumulator_ -= settings_.step;
    ++steps;
    // Root moves smoothly across the substeps of this frame.
    const float t = (total - accumulator_) / total;
    substep(settings_.step, lerp(from, root, t), colliders, n, ground_y, gravity);
  }
  if (accumulator_ >= settings_.step) accumulator_ = 0.0f;  // too far behind: drop the backlog
  last_root_ = root;
}

void VerletChain::substep(float h, Vec3 root, const CapsuleCollider* colliders, uint32_t n, float ground_y, Vec3 gravity) {
  const uint32_t count = static_cast<uint32_t>(pos_.size());
  const Vec3 g = gravity * (settings_.gravity_scale * h * h);
  pos_[0] = prev_[0] = root;
  for (uint32_t i = 1; i < count; ++i) {
    const Vec3 v = (pos_[i] - prev_[i]) * (1.0f - settings_.damping);
    prev_[i] = pos_[i];
    pos_[i] += v + g;
  }
  for (uint32_t it = 0; it < settings_.iterations; ++it) {
    // Distance constraints (root pinned: the first segment moves only the child).
    for (uint32_t i = 1; i < count; ++i) {
      const Vec3 d = pos_[i] - pos_[i - 1];
      const float len = math::length(d);
      if (len < 1e-9f) continue;
      const Vec3 corr = d * ((len - settings_.segment) / len);
      if (i == 1) {
        pos_[i] -= corr;
      } else {
        pos_[i - 1] += corr * 0.5f;
        pos_[i] -= corr * 0.5f;
      }
    }
    // Bend: pull i+1 towards the straight continuation of (i-1 -> i).
    if (settings_.bend_stiffness > 0) {
      for (uint32_t i = 1; i + 1 < count; ++i) {
        const Vec3 straight = pos_[i] + (pos_[i] - pos_[i - 1]);
        pos_[i + 1] += (straight - pos_[i + 1]) * (settings_.bend_stiffness * 0.5f);
      }
    }
    // Collisions: capsules and the ground.
    for (uint32_t i = 1; i < count; ++i) {
      for (uint32_t c = 0; c < n; ++c) {
        const CapsuleCollider& cap = colliders[c];
        const Vec3 ab = cap.b - cap.a;
        const float denom = dot(ab, ab);
        const float t = denom > 1e-12f ? clamp(dot(pos_[i] - cap.a, ab) / denom, 0.0f, 1.0f) : 0.0f;
        const Vec3 closest = cap.a + ab * t;
        const Vec3 d = pos_[i] - closest;
        const float min_d = cap.radius + settings_.radius;
        const float l2 = length_sq(d);
        if (l2 < min_d * min_d) pos_[i] = closest + normalize_or(d, Vec3::unit_y()) * min_d;
      }
      if (pos_[i].y < ground_y + settings_.radius) pos_[i].y = ground_y + settings_.radius;
    }
  }
  // Follow-the-leader (Mueller et al. 2012): walk out from the root restoring each segment's exact
  // length, so long chains never stretch. The removed motion is taken out of the previous position
  // too, keeping velocities consistent.
  for (uint32_t i = 1; i < count; ++i) {
    const Vec3 d = pos_[i] - pos_[i - 1];
    const float len = math::length(d);
    if (len < 1e-9f) continue;
    const Vec3 fixed = pos_[i - 1] + d * (settings_.segment / len);
    prev_[i] += fixed - pos_[i];
    pos_[i] = fixed;
  }
}

}  // namespace kiln::character
