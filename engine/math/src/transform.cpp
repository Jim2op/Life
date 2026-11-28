#include <kiln/math/transform.h>

namespace kiln::math {

Mat4 Transform::to_mat4() const {
  const Mat3 r = Mat3::from_quat(rotation);
  Mat4 m;
  m.cols[0] = {r.cols[0] * scale.x, 0};
  m.cols[1] = {r.cols[1] * scale.y, 0};
  m.cols[2] = {r.cols[2] * scale.z, 0};
  m.cols[3] = {translation, 1};
  return m;
}

Transform combine(const Transform& parent, const Transform& child) {
  return {parent.transform_point(child.translation), normalize(parent.rotation * child.rotation),
          parent.scale * child.scale};
}

Transform inverse(const Transform& t) {
  const Quat inv_r = conjugate(t.rotation);
  const Vec3 inv_s{1.0f / t.scale.x, 1.0f / t.scale.y, 1.0f / t.scale.z};
  return {inv_s * rotate(inv_r, -t.translation), inv_r, inv_s};
}

Transform lerp(const Transform& a, const Transform& b, float t) {
  return {lerp(a.translation, b.translation, t), slerp(a.rotation, b.rotation, t), lerp(a.scale, b.scale, t)};
}

bool decompose(const Mat4& m, Transform& out) {
  const Vec3 c0 = m.cols[0].xyz(), c1 = m.cols[1].xyz(), c2 = m.cols[2].xyz();
  Vec3 s{length(c0), length(c1), length(c2)};
  if (s.x < 1e-8f || s.y < 1e-8f || s.z < 1e-8f) return false;
  if (dot(c0, cross(c1, c2)) < 0.0f) s.x = -s.x;  // mirrored: put the flip on x
  Mat3 r;
  r.cols[0] = c0 / s.x;
  r.cols[1] = c1 / s.y;
  r.cols[2] = c2 / s.z;
  out.translation = m.cols[3].xyz();
  out.rotation = Quat::from_mat3(r);
  out.scale = s;
  return true;
}

}  // namespace kiln::math
