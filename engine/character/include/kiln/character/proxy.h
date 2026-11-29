#pragma once

// Physics proxy builder (sub-plan 01 §4 "Physics proxy", M8). Headless-safe and deterministic:
// the server builds the same proxy from the same DNA.
//
// 17 rigid bodies fitted to the character's shaped mesh: pelvis, spine x3, head + neck (one body),
// upper arms, forearms, hands, thighs, calves, feet. Every body-mesh vertex is assigned to its nearest body
// segment; capsule radii and box/sphere sizes come from those vertices, so a heavier or more
// muscular body gets thicker bodies. Total mass = enclosed mesh volume x tissue density (fat is
// lighter than muscle), split by body volume. Joints get human range-of-motion limits; motor
// strength scales with mass and muscle (active ragdoll). The result is a RagdollProxy (M7) plus a
// stable physics.json text form.

#include <kiln/anim/skeleton.h>
#include <kiln/character/ragdoll.h>
#include <kiln/core/array.h>
#include <kiln/math/math.h>

#include <cstdint>

namespace kiln::character {

struct ProxyInput {
  const anim::Skeleton* skeleton = nullptr;  // fitted skeleton (SkeletonFitter::build_skeleton)
  const math::Vec3* body = nullptr;          // shaped body positions (BodyBuilder::build)
  uint32_t vertex_count = 0;
  const uint32_t* triangles = nullptr;       // body index buffer (for the volume)
  uint32_t triangle_count = 0;
  float muscle = 0.5f;  // 0..1 (MakeHuman macro muscle): denser and stronger
  float fat = 0.5f;     // 0..1 (MakeHuman macro weight): lighter tissue, weaker per kg
  float sex = 0.0f;     // DNA sex (0 male .. 1 female): blends the segment mass tables
};

struct ProxyStats {
  float volume = 0.0f;   // m^3, enclosed by the body mesh
  float density = 0.0f;  // kg/m^3 used
  uint32_t unassigned = 0;  // vertices no segment claimed (0 expected)
};

bool build_physics_proxy(const ProxyInput& input, RagdollProxy& out, ProxyStats* stats = nullptr);

// physics.json (sub-plan 01 §4): parts with bone names, parent, shape, mass, joint limits, motor
// torque and the body offset. Stable text: the same proxy always gives the same bytes.
bool proxy_to_json(const RagdollProxy& proxy, const anim::Skeleton& skeleton, const char* const* bone_names,
                   core::Array<char>& out);

}  // namespace kiln::character
