#pragma once

#include <cmath>

// Conventions for all of kiln::math:
//   right-handed, +Y up, -Z forward (camera looks down -Z); column vectors (v' = M * v);
//   matrices stored column-major; angles in radians; quaternions (x, y, z, w), Hamilton product.
//   Projection helpers target Vulkan clip space with depth in [0, 1].

namespace kiln::math {

inline constexpr float kPi = 3.14159265358979323846f;
inline constexpr float kTwoPi = 2.0f * kPi;
inline constexpr float kHalfPi = 0.5f * kPi;

constexpr float radians(float degrees) { return degrees * (kPi / 180.0f); }
constexpr float degrees(float radians) { return radians * (180.0f / kPi); }

constexpr float clamp(float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }
constexpr float saturate(float v) { return clamp(v, 0.0f, 1.0f); }
constexpr float lerp(float a, float b, float t) { return a + (b - a) * t; }
constexpr float sign(float v) { return v > 0.0f ? 1.0f : (v < 0.0f ? -1.0f : 0.0f); }
constexpr float min(float a, float b) { return a < b ? a : b; }
constexpr float max(float a, float b) { return a > b ? a : b; }

constexpr float smoothstep(float edge0, float edge1, float x) {
  const float t = saturate((x - edge0) / (edge1 - edge0));
  return t * t * (3.0f - 2.0f * t);
}

}  // namespace kiln::math
