#pragma once

#include <kiln/math/mat.h>

namespace kiln::math {

// Translation-rotation-scale. Matrix form is T * R * S.
// combine() and inverse() are exact for uniform scale. With non-uniform scale plus rotation, the
// product of two TRS transforms can contain shear, which a Transform cannot represent; use Mat4.
struct Transform {
  Vec3 translation{0, 0, 0};
  Quat rotation = Quat::identity();
  Vec3 scale{1, 1, 1};

  static constexpr Transform identity() { return {}; }

  Vec3 transform_point(Vec3 p) const { return translation + rotate(rotation, scale * p); }
  Vec3 transform_vector(Vec3 v) const { return rotate(rotation, scale * v); }
  Mat4 to_mat4() const;
};

// parent * child: child expressed in parent's space.
Transform combine(const Transform& parent, const Transform& child);
Transform inverse(const Transform& t);
Transform lerp(const Transform& a, const Transform& b, float t);  // lerp T/S, slerp R

// Splits an affine matrix into TRS. Returns false if a scale axis is (near) zero. A mirrored
// matrix (negative determinant) gets a negative x scale.
bool decompose(const Mat4& m, Transform& out);

}  // namespace kiln::math
