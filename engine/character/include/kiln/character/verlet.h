#pragma once

// Verlet chains for secondary motion (ponytails, braids, coat tails, straps): sub-plan 01 M7.
// Particles with distance + bend constraints, gravity and damping, a pinned root that follows a
// bone, and collision against body capsules and the ground. Fixed internal step (frame-rate
// independent) and deterministic.

#include <kiln/core/array.h>
#include <kiln/math/math.h>

#include <cstdint>

namespace kiln::character {

using math::Vec3;

struct CapsuleCollider {
  Vec3 a, b;  // segment end points (world)
  float radius;
};

struct ChainSettings {
  uint32_t particles = 8;
  float segment = 0.05f;      // rest length between particles (m)
  float damping = 0.02f;      // velocity loss per internal step
  float bend_stiffness = 0.3f;  // 0 = rope, 1 = stiff rod
  float radius = 0.01f;       // particle thickness for collisions
  float gravity_scale = 1.0f;
  uint32_t iterations = 4;
  float step = 1.0f / 120.0f; // internal fixed step
  float teleport_distance = 1.0f;  // root jumps further than this reset the chain
};

class VerletChain {
 public:
  explicit VerletChain(core::Allocator& allocator = core::default_allocator());

  // Lays the chain out straight from `root` along `direction`.
  void init(const ChainSettings& settings, Vec3 root, Vec3 direction);
  // Advances by `dt` (any frame rate) with the root at `root`, colliding with `colliders` and a
  // ground plane at `ground_y`.
  void update(float dt, Vec3 root, const CapsuleCollider* colliders, uint32_t collider_count, float ground_y,
              Vec3 gravity = {0, -9.81f, 0});

  uint32_t size() const { return static_cast<uint32_t>(pos_.size()); }
  Vec3 position(uint32_t i) const { return pos_[i]; }
  const ChainSettings& settings() const { return settings_; }
  // Total length along the particles (for tests: should stay near (particles - 1) * segment).
  float length() const;

 private:
  void substep(float h, Vec3 root, const CapsuleCollider* colliders, uint32_t n, float ground_y, Vec3 gravity);
  ChainSettings settings_;
  core::Array<Vec3> pos_;
  core::Array<Vec3> prev_;
  Vec3 last_root_{0, 0, 0};
  float accumulator_ = 0.0f;
};

}  // namespace kiln::character
