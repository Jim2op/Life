#pragma once

#include <kiln/math/vec.h>

namespace kiln::math {

struct Mat3;

// Rotation quaternion (x, y, z, w). Hamilton product: (a * b) applies b first, then a.
struct Quat {
  float x = 0, y = 0, z = 0, w = 1;

  constexpr Quat() = default;
  constexpr Quat(float x_, float y_, float z_, float w_) : x(x_), y(y_), z(z_), w(w_) {}

  static constexpr Quat identity() { return {0, 0, 0, 1}; }
  // `axis` must be unit length.
  static Quat from_axis_angle(Vec3 axis, float angle) {
    const float h = 0.5f * angle;
    const float s = std::sin(h);
    return {axis.x * s, axis.y * s, axis.z * s, std::cos(h)};
  }
  // Shortest rotation taking unit vector `from` onto unit vector `to`.
  static Quat from_to(Vec3 from, Vec3 to);
  // Yaw about +Y, then pitch about the rotated +X, then roll about the rotated +Z: Qy * Qx * Qz.
  static Quat from_euler_yxz(float yaw, float pitch, float roll) {
    return from_axis_angle(Vec3::unit_y(), yaw) * from_axis_angle(Vec3::unit_x(), pitch) *
           from_axis_angle(Vec3::unit_z(), roll);
  }
  // Rotation part of an orthonormal (pure rotation) matrix.
  static Quat from_mat3(const Mat3& m);

  constexpr Vec3 xyz() const { return {x, y, z}; }

  constexpr Quat operator*(const Quat& b) const {
    return {w * b.x + x * b.w + y * b.z - z * b.y,  //
            w * b.y - x * b.z + y * b.w + z * b.x,  //
            w * b.z + x * b.y - y * b.x + z * b.w,  //
            w * b.w - x * b.x - y * b.y - z * b.z};
  }
  constexpr bool operator==(const Quat&) const = default;
};

constexpr float dot(const Quat& a, const Quat& b) { return a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w; }
inline float length(const Quat& q) { return std::sqrt(dot(q, q)); }
inline Quat normalize(const Quat& q) {
  const float inv = 1.0f / length(q);
  return {q.x * inv, q.y * inv, q.z * inv, q.w * inv};
}
constexpr Quat conjugate(const Quat& q) { return {-q.x, -q.y, -q.z, q.w}; }
inline Quat inverse(const Quat& q) {
  const float inv = 1.0f / dot(q, q);
  return {-q.x * inv, -q.y * inv, -q.z * inv, q.w * inv};
}

// Rotates v by unit quaternion q.
constexpr Vec3 rotate(const Quat& q, Vec3 v) {
  const Vec3 u = q.xyz();
  const Vec3 t = cross(u, v) * 2.0f;
  return v + t * q.w + cross(u, t);
}

// Angle in [0, pi] of the rotation taking a to b (q and -q are treated as equal). Uses atan2,
// which stays accurate for tiny angles where acos does not.
inline float angle_between(const Quat& a, const Quat& b) {
  const Quat d = conjugate(a) * b;
  return 2.0f * std::atan2(length(d.xyz()), std::fabs(d.w));
}

void to_axis_angle(const Quat& q, Vec3& axis, float& angle);

// Normalized linear interpolation along the shortest arc. Cheap; non-constant speed.
Quat nlerp(const Quat& a, const Quat& b, float t);
// Spherical interpolation along the shortest arc at constant angular speed.
Quat slerp(const Quat& a, const Quat& b, float t);

}  // namespace kiln::math
