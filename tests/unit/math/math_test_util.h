#pragma once

#include <kiln/math/math.h>

#include <cmath>
#include <random>

namespace kiln::math::test {

inline bool near(float a, float b, float eps = 1e-5f) { return std::fabs(a - b) <= eps; }
inline bool near(Vec3 a, Vec3 b, float eps = 1e-5f) { return near(a.x, b.x, eps) && near(a.y, b.y, eps) && near(a.z, b.z, eps); }
inline bool near(Vec4 a, Vec4 b, float eps = 1e-5f) {
  return near(a.x, b.x, eps) && near(a.y, b.y, eps) && near(a.z, b.z, eps) && near(a.w, b.w, eps);
}
// Quaternions q and -q are the same rotation.
inline bool same_rotation(Quat a, Quat b, float eps = 1e-5f) { return std::fabs(std::fabs(dot(a, b)) - 1.0f) <= eps; }

inline float max_abs_diff(const Mat4& a, const Mat4& b) {
  float m = 0;
  for (int c = 0; c < 4; ++c)
    for (int r = 0; r < 4; ++r) m = std::fmax(m, std::fabs(a.at(r, c) - b.at(r, c)));
  return m;
}

struct Rng {
  std::mt19937 gen;
  explicit Rng(uint32_t seed) : gen(seed) {}
  float uniform(float lo, float hi) { return std::uniform_real_distribution<float>(lo, hi)(gen); }
  Vec3 vec3(float lo, float hi) { return {uniform(lo, hi), uniform(lo, hi), uniform(lo, hi)}; }
  Vec3 unit_vec3() {
    Vec3 v;
    do v = vec3(-1, 1); while (length_sq(v) < 0.01f || length_sq(v) > 1.0f);
    return normalize(v);
  }
  Quat rotation() { return Quat::from_axis_angle(unit_vec3(), uniform(-kPi, kPi)); }
};

}  // namespace kiln::math::test
