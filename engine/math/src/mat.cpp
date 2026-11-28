#include <kiln/math/mat.h>

namespace kiln::math {

// ---- Mat3 -------------------------------------------------------------------------------------

Mat3 Mat3::from_quat(const Quat& q) {
  const float xx = q.x * q.x, yy = q.y * q.y, zz = q.z * q.z;
  const float xy = q.x * q.y, xz = q.x * q.z, yz = q.y * q.z;
  const float wx = q.w * q.x, wy = q.w * q.y, wz = q.w * q.z;
  Mat3 m;
  m.cols[0] = {1 - 2 * (yy + zz), 2 * (xy + wz), 2 * (xz - wy)};
  m.cols[1] = {2 * (xy - wz), 1 - 2 * (xx + zz), 2 * (yz + wx)};
  m.cols[2] = {2 * (xz + wy), 2 * (yz - wx), 1 - 2 * (xx + yy)};
  return m;
}

Mat3 transpose(const Mat3& m) {
  Mat3 t;
  for (int c = 0; c < 3; ++c)
    for (int r = 0; r < 3; ++r) t.cols[c][r] = m.cols[r][c];
  return t;
}

float determinant(const Mat3& m) { return dot(m.cols[0], cross(m.cols[1], m.cols[2])); }

Mat3 inverse(const Mat3& m) {
  // Rows of the inverse are the cross products of column pairs divided by the determinant.
  const Vec3 r0 = cross(m.cols[1], m.cols[2]);
  const Vec3 r1 = cross(m.cols[2], m.cols[0]);
  const Vec3 r2 = cross(m.cols[0], m.cols[1]);
  const float inv_det = 1.0f / dot(m.cols[0], r0);
  Mat3 t;
  t.cols[0] = r0 * inv_det;
  t.cols[1] = r1 * inv_det;
  t.cols[2] = r2 * inv_det;
  return transpose(t);
}

// ---- Mat4 builders ----------------------------------------------------------------------------

Mat4 Mat4::from_mat3(const Mat3& r, Vec3 t) {
  Mat4 m;
  for (int i = 0; i < 3; ++i) m.cols[i] = {r.cols[i], 0};
  m.cols[3] = {t, 1};
  return m;
}

Mat4 Mat4::rotation(const Quat& q) { return from_mat3(Mat3::from_quat(q)); }

Mat4 Mat4::look_at_rh(Vec3 eye, Vec3 target, Vec3 up) {
  const Vec3 f = normalize(target - eye);
  const Vec3 s = normalize(cross(f, up));
  const Vec3 u = cross(s, f);
  Mat4 m;
  m.cols[0] = {s.x, u.x, -f.x, 0};
  m.cols[1] = {s.y, u.y, -f.y, 0};
  m.cols[2] = {s.z, u.z, -f.z, 0};
  m.cols[3] = {-dot(s, eye), -dot(u, eye), dot(f, eye), 1};
  return m;
}

Mat4 Mat4::perspective_rh_zo(float fov_y, float aspect, float near_z, float far_z) {
  const float f = 1.0f / std::tan(0.5f * fov_y);
  Mat4 m;
  m.cols[0] = {f / aspect, 0, 0, 0};
  m.cols[1] = {0, f, 0, 0};
  m.cols[2] = {0, 0, far_z / (near_z - far_z), -1};
  m.cols[3] = {0, 0, near_z * far_z / (near_z - far_z), 0};
  return m;
}

Mat4 Mat4::perspective_reversed_infinite(float fov_y, float aspect, float near_z) {
  const float f = 1.0f / std::tan(0.5f * fov_y);
  Mat4 m;
  m.cols[0] = {f / aspect, 0, 0, 0};
  m.cols[1] = {0, f, 0, 0};
  m.cols[2] = {0, 0, 0, -1};
  m.cols[3] = {0, 0, near_z, 0};
  return m;
}

Mat4 Mat4::ortho_rh_zo(float left, float right, float bottom, float top, float near_z, float far_z) {
  Mat4 m;
  m.cols[0] = {2.0f / (right - left), 0, 0, 0};
  m.cols[1] = {0, 2.0f / (top - bottom), 0, 0};
  m.cols[2] = {0, 0, -1.0f / (far_z - near_z), 0};
  m.cols[3] = {-(right + left) / (right - left), -(top + bottom) / (top - bottom), -near_z / (far_z - near_z), 1};
  return m;
}

// ---- Mat4 products (SSE) ----------------------------------------------------------------------

Vec4 operator*(const Mat4& m, const Vec4& v) {
#if KILN_MATH_SSE
  __m128 r = _mm_mul_ps(simd::load(m.cols[0]), _mm_set1_ps(v.x));
  r = _mm_add_ps(r, _mm_mul_ps(simd::load(m.cols[1]), _mm_set1_ps(v.y)));
  r = _mm_add_ps(r, _mm_mul_ps(simd::load(m.cols[2]), _mm_set1_ps(v.z)));
  r = _mm_add_ps(r, _mm_mul_ps(simd::load(m.cols[3]), _mm_set1_ps(v.w)));
  return simd::store(r);
#else
  return m.cols[0] * v.x + m.cols[1] * v.y + m.cols[2] * v.z + m.cols[3] * v.w;
#endif
}

Mat4 operator*(const Mat4& a, const Mat4& b) {
  Mat4 r;
  for (int i = 0; i < 4; ++i) r.cols[i] = a * b.cols[i];
  return r;
}

Mat4 transpose(const Mat4& m) {
  Mat4 t;
  for (int r = 0; r < 4; ++r) t.cols[r] = m.row(r);
  return t;
}

// ---- Inverse (cofactor expansion in double precision) -----------------------------------------

namespace {

struct Inverse {
  double inv[16];
  double det;
};

// `a` is column-major: a[c * 4 + r].
Inverse cofactor_inverse(const Mat4& mat) {
  double a[16];
  for (int c = 0; c < 4; ++c)
    for (int r = 0; r < 4; ++r) a[c * 4 + r] = mat.at(r, c);
  Inverse out{};
  double* inv = out.inv;
  inv[0] = a[5] * a[10] * a[15] - a[5] * a[11] * a[14] - a[9] * a[6] * a[15] + a[9] * a[7] * a[14] + a[13] * a[6] * a[11] - a[13] * a[7] * a[10];
  inv[4] = -a[4] * a[10] * a[15] + a[4] * a[11] * a[14] + a[8] * a[6] * a[15] - a[8] * a[7] * a[14] - a[12] * a[6] * a[11] + a[12] * a[7] * a[10];
  inv[8] = a[4] * a[9] * a[15] - a[4] * a[11] * a[13] - a[8] * a[5] * a[15] + a[8] * a[7] * a[13] + a[12] * a[5] * a[11] - a[12] * a[7] * a[9];
  inv[12] = -a[4] * a[9] * a[14] + a[4] * a[10] * a[13] + a[8] * a[5] * a[14] - a[8] * a[6] * a[13] - a[12] * a[5] * a[10] + a[12] * a[6] * a[9];
  inv[1] = -a[1] * a[10] * a[15] + a[1] * a[11] * a[14] + a[9] * a[2] * a[15] - a[9] * a[3] * a[14] - a[13] * a[2] * a[11] + a[13] * a[3] * a[10];
  inv[5] = a[0] * a[10] * a[15] - a[0] * a[11] * a[14] - a[8] * a[2] * a[15] + a[8] * a[3] * a[14] + a[12] * a[2] * a[11] - a[12] * a[3] * a[10];
  inv[9] = -a[0] * a[9] * a[15] + a[0] * a[11] * a[13] + a[8] * a[1] * a[15] - a[8] * a[3] * a[13] - a[12] * a[1] * a[11] + a[12] * a[3] * a[9];
  inv[13] = a[0] * a[9] * a[14] - a[0] * a[10] * a[13] - a[8] * a[1] * a[14] + a[8] * a[2] * a[13] + a[12] * a[1] * a[10] - a[12] * a[2] * a[9];
  inv[2] = a[1] * a[6] * a[15] - a[1] * a[7] * a[14] - a[5] * a[2] * a[15] + a[5] * a[3] * a[14] + a[13] * a[2] * a[7] - a[13] * a[3] * a[6];
  inv[6] = -a[0] * a[6] * a[15] + a[0] * a[7] * a[14] + a[4] * a[2] * a[15] - a[4] * a[3] * a[14] - a[12] * a[2] * a[7] + a[12] * a[3] * a[6];
  inv[10] = a[0] * a[5] * a[15] - a[0] * a[7] * a[13] - a[4] * a[1] * a[15] + a[4] * a[3] * a[13] + a[12] * a[1] * a[7] - a[12] * a[3] * a[5];
  inv[14] = -a[0] * a[5] * a[14] + a[0] * a[6] * a[13] + a[4] * a[1] * a[14] - a[4] * a[2] * a[13] - a[12] * a[1] * a[6] + a[12] * a[2] * a[5];
  inv[3] = -a[1] * a[6] * a[11] + a[1] * a[7] * a[10] + a[5] * a[2] * a[11] - a[5] * a[3] * a[10] - a[9] * a[2] * a[7] + a[9] * a[3] * a[6];
  inv[7] = a[0] * a[6] * a[11] - a[0] * a[7] * a[10] - a[4] * a[2] * a[11] + a[4] * a[3] * a[10] + a[8] * a[2] * a[7] - a[8] * a[3] * a[6];
  inv[11] = -a[0] * a[5] * a[11] + a[0] * a[7] * a[9] + a[4] * a[1] * a[11] - a[4] * a[3] * a[9] - a[8] * a[1] * a[7] + a[8] * a[3] * a[5];
  inv[15] = a[0] * a[5] * a[10] - a[0] * a[6] * a[9] - a[4] * a[1] * a[10] + a[4] * a[2] * a[9] + a[8] * a[1] * a[6] - a[8] * a[2] * a[5];
  out.det = a[0] * inv[0] + a[1] * inv[4] + a[2] * inv[8] + a[3] * inv[12];
  return out;
}

}  // namespace

float determinant(const Mat4& m) { return static_cast<float>(cofactor_inverse(m).det); }

bool try_inverse(const Mat4& m, Mat4& out) {
  const Inverse c = cofactor_inverse(m);
  if (std::fabs(c.det) < 1e-20) return false;
  const double inv_det = 1.0 / c.det;
  for (int col = 0; col < 4; ++col)
    for (int row = 0; row < 4; ++row) out.at(row, col) = static_cast<float>(c.inv[col * 4 + row] * inv_det);
  return true;
}

Mat4 inverse(const Mat4& m) {
  Mat4 out;
  if (!try_inverse(m, out)) return Mat4::identity();
  return out;
}

Mat4 inverse_affine(const Mat4& m) {
  const Mat3 inv3 = inverse(m.upper3x3());
  return Mat4::from_mat3(inv3, -(inv3 * m.cols[3].xyz()));
}

}  // namespace kiln::math
