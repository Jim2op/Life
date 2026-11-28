#include <kiln/math/mat.h>
#include <kiln/math/quat.h>

namespace kiln::math {

Quat Quat::from_to(Vec3 from, Vec3 to) {
  const float d = dot(from, to);
  if (d < -0.999999f) return from_axis_angle(any_orthogonal(from), kPi);  // opposite: any perpendicular axis
  const Vec3 c = cross(from, to);
  return normalize(Quat{c.x, c.y, c.z, 1.0f + d});
}

// Shepperd's method: pick the largest diagonal term for numerical stability.
Quat Quat::from_mat3(const Mat3& m) {
  const float m00 = m.cols[0].x, m11 = m.cols[1].y, m22 = m.cols[2].z;
  const float trace = m00 + m11 + m22;
  Quat q;
  if (trace > 0.0f) {
    const float s = std::sqrt(trace + 1.0f) * 2.0f;
    q = {(m.cols[1].z - m.cols[2].y) / s, (m.cols[2].x - m.cols[0].z) / s, (m.cols[0].y - m.cols[1].x) / s, 0.25f * s};
  } else if (m00 > m11 && m00 > m22) {
    const float s = std::sqrt(1.0f + m00 - m11 - m22) * 2.0f;
    q = {0.25f * s, (m.cols[1].x + m.cols[0].y) / s, (m.cols[2].x + m.cols[0].z) / s, (m.cols[1].z - m.cols[2].y) / s};
  } else if (m11 > m22) {
    const float s = std::sqrt(1.0f + m11 - m00 - m22) * 2.0f;
    q = {(m.cols[1].x + m.cols[0].y) / s, 0.25f * s, (m.cols[2].y + m.cols[1].z) / s, (m.cols[2].x - m.cols[0].z) / s};
  } else {
    const float s = std::sqrt(1.0f + m22 - m00 - m11) * 2.0f;
    q = {(m.cols[2].x + m.cols[0].z) / s, (m.cols[2].y + m.cols[1].z) / s, 0.25f * s, (m.cols[0].y - m.cols[1].x) / s};
  }
  return normalize(q);
}

void to_axis_angle(const Quat& q_in, Vec3& axis, float& angle) {
  const Quat q = normalize(q_in);
  const float s = length(q.xyz());
  angle = 2.0f * std::atan2(s, q.w);
  axis = s > 1e-12f ? q.xyz() / s : Vec3::unit_x();
}

Quat nlerp(const Quat& a, const Quat& b_in, float t) {
  const Quat b = dot(a, b_in) < 0.0f ? Quat{-b_in.x, -b_in.y, -b_in.z, -b_in.w} : b_in;
  return normalize(Quat{lerp(a.x, b.x, t), lerp(a.y, b.y, t), lerp(a.z, b.z, t), lerp(a.w, b.w, t)});
}

Quat slerp(const Quat& a, const Quat& b_in, float t) {
  float d = dot(a, b_in);
  Quat b = b_in;
  if (d < 0.0f) {  // shortest arc
    b = {-b.x, -b.y, -b.z, -b.w};
    d = -d;
  }
  if (d > 0.9995f) return nlerp(a, b, t);  // tiny angle: nlerp is accurate and avoids 0/0
  const float theta = std::acos(d);
  const float sin_theta = std::sin(theta);
  const float wa = std::sin((1.0f - t) * theta) / sin_theta;
  const float wb = std::sin(t * theta) / sin_theta;
  return normalize(Quat{a.x * wa + b.x * wb, a.y * wa + b.y * wb, a.z * wa + b.z * wb, a.w * wa + b.w * wb});
}

}  // namespace kiln::math
