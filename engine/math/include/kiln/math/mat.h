#pragma once

#include <kiln/math/quat.h>
#include <kiln/math/vec.h>

namespace kiln::math {

// ---- Mat3 (columns) ---------------------------------------------------------------------------

struct Mat3 {
  Vec3 cols[3] = {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}};

  static constexpr Mat3 identity() { return {}; }
  static Mat3 from_quat(const Quat& q);
  static constexpr Mat3 scale(Vec3 s) {
    Mat3 m;
    m.cols[0] = {s.x, 0, 0};
    m.cols[1] = {0, s.y, 0};
    m.cols[2] = {0, 0, s.z};
    return m;
  }

  constexpr Vec3 operator*(Vec3 v) const { return cols[0] * v.x + cols[1] * v.y + cols[2] * v.z; }
  constexpr Mat3 operator*(const Mat3& b) const {
    Mat3 r;
    for (int i = 0; i < 3; ++i) r.cols[i] = *this * b.cols[i];
    return r;
  }
};

Mat3 transpose(const Mat3& m);
float determinant(const Mat3& m);
Mat3 inverse(const Mat3& m);

// ---- Mat4 (columns, SSE-friendly) -------------------------------------------------------------

struct alignas(16) Mat4 {
  Vec4 cols[4] = {{1, 0, 0, 0}, {0, 1, 0, 0}, {0, 0, 1, 0}, {0, 0, 0, 1}};

  float& at(int row, int col) { return cols[col][row]; }
  float at(int row, int col) const { return cols[col][row]; }

  static constexpr Mat4 identity() { return {}; }
  static Mat4 translation(Vec3 t) {
    Mat4 m;
    m.cols[3] = {t, 1};
    return m;
  }
  static Mat4 scale(Vec3 s) {
    Mat4 m;
    m.cols[0].x = s.x;
    m.cols[1].y = s.y;
    m.cols[2].z = s.z;
    return m;
  }
  static Mat4 rotation(const Quat& q);
  static Mat4 from_mat3(const Mat3& r, Vec3 t = {});

  // View matrix: camera at `eye` looking at `target` (target ends up on -Z).
  static Mat4 look_at_rh(Vec3 eye, Vec3 target, Vec3 up);
  // Perspective, depth 0 at near and 1 at far. `fov_y` in radians.
  static Mat4 perspective_rh_zo(float fov_y, float aspect, float near_z, float far_z);
  // Reversed-Z infinite perspective: depth 1 at near, approaching 0 at infinity. Best precision.
  static Mat4 perspective_reversed_infinite(float fov_y, float aspect, float near_z);
  static Mat4 ortho_rh_zo(float left, float right, float bottom, float top, float near_z, float far_z);

  Vec4 row(int r) const { return {cols[0][r], cols[1][r], cols[2][r], cols[3][r]}; }
  Mat3 upper3x3() const {
    Mat3 m;
    for (int i = 0; i < 3; ++i) m.cols[i] = cols[i].xyz();
    return m;
  }
};

Vec4 operator*(const Mat4& m, const Vec4& v);
Mat4 operator*(const Mat4& a, const Mat4& b);

inline Vec3 transform_point(const Mat4& m, Vec3 p) { return (m * Vec4{p, 1}).xyz(); }
inline Vec3 transform_vector(const Mat4& m, Vec3 v) { return (m * Vec4{v, 0}).xyz(); }

Mat4 transpose(const Mat4& m);
float determinant(const Mat4& m);
// General inverse (computed in double precision). try_inverse returns false for singular input.
bool try_inverse(const Mat4& m, Mat4& out);
Mat4 inverse(const Mat4& m);
// Inverse of an affine matrix (last row 0,0,0,1), handling non-uniform scale. Faster than inverse().
Mat4 inverse_affine(const Mat4& m);

}  // namespace kiln::math
