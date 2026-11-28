#pragma once

#include <kiln/core/platform_defs.h>
#include <kiln/math/scalar.h>

#define KILN_FORCEINLINE_MATH KILN_FORCEINLINE

#if defined(_M_X64) || defined(__SSE2__)
#define KILN_MATH_SSE 1
#include <xmmintrin.h>
#else
#define KILN_MATH_SSE 0
#endif

namespace kiln::math {

// ---- Vec2 -------------------------------------------------------------------------------------

struct Vec2 {
  float x = 0, y = 0;

  constexpr Vec2() = default;
  constexpr Vec2(float x_, float y_) : x(x_), y(y_) {}

  constexpr Vec2 operator+(Vec2 o) const { return {x + o.x, y + o.y}; }
  constexpr Vec2 operator-(Vec2 o) const { return {x - o.x, y - o.y}; }
  constexpr Vec2 operator*(float s) const { return {x * s, y * s}; }
  constexpr Vec2 operator-() const { return {-x, -y}; }
  constexpr bool operator==(const Vec2&) const = default;
};

constexpr float dot(Vec2 a, Vec2 b) { return a.x * b.x + a.y * b.y; }
inline float length(Vec2 v) { return std::sqrt(dot(v, v)); }
constexpr Vec2 perp(Vec2 v) { return {-v.y, v.x}; }  // rotated +90 degrees

// ---- Vec3 (scalar; 12 bytes for compact storage) ----------------------------------------------

struct Vec3 {
  float x = 0, y = 0, z = 0;

  constexpr Vec3() = default;
  constexpr Vec3(float x_, float y_, float z_) : x(x_), y(y_), z(z_) {}
  static constexpr Vec3 splat(float s) { return {s, s, s}; }
  static constexpr Vec3 unit_x() { return {1, 0, 0}; }
  static constexpr Vec3 unit_y() { return {0, 1, 0}; }
  static constexpr Vec3 unit_z() { return {0, 0, 1}; }

  float& operator[](int i) { return (&x)[i]; }
  float operator[](int i) const { return (&x)[i]; }

  constexpr Vec3 operator+(Vec3 o) const { return {x + o.x, y + o.y, z + o.z}; }
  constexpr Vec3 operator-(Vec3 o) const { return {x - o.x, y - o.y, z - o.z}; }
  constexpr Vec3 operator*(Vec3 o) const { return {x * o.x, y * o.y, z * o.z}; }
  constexpr Vec3 operator/(Vec3 o) const { return {x / o.x, y / o.y, z / o.z}; }
  constexpr Vec3 operator*(float s) const { return {x * s, y * s, z * s}; }
  constexpr Vec3 operator/(float s) const { return {x / s, y / s, z / s}; }
  constexpr Vec3 operator-() const { return {-x, -y, -z}; }
  constexpr Vec3& operator+=(Vec3 o) { return *this = *this + o; }
  constexpr Vec3& operator-=(Vec3 o) { return *this = *this - o; }
  constexpr Vec3& operator*=(float s) { return *this = *this * s; }
  constexpr bool operator==(const Vec3&) const = default;
};

constexpr Vec3 operator*(float s, Vec3 v) { return v * s; }
constexpr float dot(Vec3 a, Vec3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
constexpr Vec3 cross(Vec3 a, Vec3 b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
constexpr float length_sq(Vec3 v) { return dot(v, v); }
inline float length(Vec3 v) { return std::sqrt(length_sq(v)); }
inline float distance(Vec3 a, Vec3 b) { return length(a - b); }
inline Vec3 normalize(Vec3 v) { return v / length(v); }
inline Vec3 normalize_or(Vec3 v, Vec3 fallback) {
  const float l2 = length_sq(v);
  return l2 > 1e-20f ? v / std::sqrt(l2) : fallback;
}
constexpr Vec3 min(Vec3 a, Vec3 b) { return {min(a.x, b.x), min(a.y, b.y), min(a.z, b.z)}; }
constexpr Vec3 max(Vec3 a, Vec3 b) { return {max(a.x, b.x), max(a.y, b.y), max(a.z, b.z)}; }
inline Vec3 abs(Vec3 v) { return {std::fabs(v.x), std::fabs(v.y), std::fabs(v.z)}; }
constexpr Vec3 lerp(Vec3 a, Vec3 b, float t) { return a + (b - a) * t; }
constexpr Vec3 reflect(Vec3 v, Vec3 n) { return v - n * (2.0f * dot(v, n)); }
constexpr Vec3 project(Vec3 v, Vec3 onto) { return onto * (dot(v, onto) / dot(onto, onto)); }

// A unit vector perpendicular to unit vector n (stable for every direction).
inline Vec3 any_orthogonal(Vec3 n) {
  const Vec3 axis = std::fabs(n.x) < 0.57735f ? Vec3::unit_x() : Vec3::unit_y();
  return normalize(cross(n, axis));
}

// ---- Vec4 (16-byte aligned, SSE where available) ----------------------------------------------

struct alignas(16) Vec4 {
  float x = 0, y = 0, z = 0, w = 0;

  constexpr Vec4() = default;
  constexpr Vec4(float x_, float y_, float z_, float w_) : x(x_), y(y_), z(z_), w(w_) {}
  constexpr Vec4(Vec3 v, float w_) : x(v.x), y(v.y), z(v.z), w(w_) {}
  static constexpr Vec4 splat(float s) { return {s, s, s, s}; }

  constexpr Vec3 xyz() const { return {x, y, z}; }
  float& operator[](int i) { return (&x)[i]; }
  float operator[](int i) const { return (&x)[i]; }
  constexpr bool operator==(const Vec4&) const = default;
};

#if KILN_MATH_SSE
namespace simd {
KILN_FORCEINLINE_MATH __m128 load(const Vec4& v) { return _mm_load_ps(&v.x); }
KILN_FORCEINLINE_MATH Vec4 store(__m128 m) {
  Vec4 v;
  _mm_store_ps(&v.x, m);
  return v;
}
}  // namespace simd
inline Vec4 operator+(const Vec4& a, const Vec4& b) { return simd::store(_mm_add_ps(simd::load(a), simd::load(b))); }
inline Vec4 operator-(const Vec4& a, const Vec4& b) { return simd::store(_mm_sub_ps(simd::load(a), simd::load(b))); }
inline Vec4 operator*(const Vec4& a, const Vec4& b) { return simd::store(_mm_mul_ps(simd::load(a), simd::load(b))); }
inline Vec4 operator*(const Vec4& a, float s) { return simd::store(_mm_mul_ps(simd::load(a), _mm_set1_ps(s))); }
inline Vec4 operator/(const Vec4& a, float s) { return simd::store(_mm_div_ps(simd::load(a), _mm_set1_ps(s))); }
inline Vec4 min(const Vec4& a, const Vec4& b) { return simd::store(_mm_min_ps(simd::load(a), simd::load(b))); }
inline Vec4 max(const Vec4& a, const Vec4& b) { return simd::store(_mm_max_ps(simd::load(a), simd::load(b))); }
#else
inline Vec4 operator+(const Vec4& a, const Vec4& b) { return {a.x + b.x, a.y + b.y, a.z + b.z, a.w + b.w}; }
inline Vec4 operator-(const Vec4& a, const Vec4& b) { return {a.x - b.x, a.y - b.y, a.z - b.z, a.w - b.w}; }
inline Vec4 operator*(const Vec4& a, const Vec4& b) { return {a.x * b.x, a.y * b.y, a.z * b.z, a.w * b.w}; }
inline Vec4 operator*(const Vec4& a, float s) { return {a.x * s, a.y * s, a.z * s, a.w * s}; }
inline Vec4 operator/(const Vec4& a, float s) { return {a.x / s, a.y / s, a.z / s, a.w / s}; }
inline Vec4 min(const Vec4& a, const Vec4& b) { return {min(a.x, b.x), min(a.y, b.y), min(a.z, b.z), min(a.w, b.w)}; }
inline Vec4 max(const Vec4& a, const Vec4& b) { return {max(a.x, b.x), max(a.y, b.y), max(a.z, b.z), max(a.w, b.w)}; }
#endif

inline float dot(const Vec4& a, const Vec4& b) { return a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w; }
inline float length(const Vec4& v) { return std::sqrt(dot(v, v)); }
inline Vec4 normalize(const Vec4& v) { return v / length(v); }
inline Vec4 lerp(const Vec4& a, const Vec4& b, float t) { return a + (b - a) * t; }

}  // namespace kiln::math
