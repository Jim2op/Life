#include <doctest/doctest.h>
#include "math_test_util.h"

using namespace kiln::math;
using namespace kiln::math::test;

// ---- Quat -------------------------------------------------------------------------------------

TEST_CASE("quat: identity leaves vectors unchanged") {
  CHECK(near(rotate(Quat::identity(), Vec3{1, 2, 3}), Vec3{1, 2, 3}));
}

TEST_CASE("quat: axis-angle rotates by the right-hand rule") {
  const Quat q = Quat::from_axis_angle(Vec3::unit_z(), kPi / 2);
  CHECK(near(rotate(q, Vec3::unit_x()), Vec3::unit_y()));
  CHECK(near(rotate(Quat::from_axis_angle(Vec3::unit_y(), kPi / 2), Vec3::unit_z()), Vec3::unit_x()));
}

TEST_CASE("quat: composition applies right-hand side first") {
  const Quat a = Quat::from_axis_angle(Vec3::unit_z(), kPi / 2);
  const Quat b = Quat::from_axis_angle(Vec3::unit_x(), kPi / 2);
  const Vec3 v{0, 1, 0};
  CHECK(near(rotate(a * b, v), rotate(a, rotate(b, v))));
}

TEST_CASE("quat: rotation preserves length") {
  Rng rng(3);
  for (int i = 0; i < 200; ++i) {
    Quat q = rng.rotation();
    Vec3 v = rng.vec3(-5, 5);
    REQUIRE(near(length(rotate(q, v)), length(v), 1e-4f));
  }
}

TEST_CASE("quat: conjugate and inverse undo the rotation") {
  Rng rng(4);
  for (int i = 0; i < 100; ++i) {
    Quat q = rng.rotation();
    Vec3 v = rng.vec3(-5, 5);
    REQUIRE(near(rotate(inverse(q), rotate(q, v)), v, 1e-4f));
    REQUIRE(same_rotation(q * conjugate(q), Quat::identity()));
  }
}

TEST_CASE("quat: inverse of non-unit quaternion") {
  Quat q{0.5f, 1.0f, -2.0f, 3.0f};
  CHECK(same_rotation(normalize(q * inverse(q)), Quat::identity()));
}

TEST_CASE("quat: normalize gives unit length") {
  CHECK(near(length(normalize(Quat{1, 2, 3, 4})), 1.0f));
}

TEST_CASE("quat: to_axis_angle round trip") {
  const Vec3 axis = normalize(Vec3{1, 2, 3});
  const Quat q = Quat::from_axis_angle(axis, 1.25f);
  Vec3 out_axis;
  float out_angle;
  to_axis_angle(q, out_axis, out_angle);
  CHECK(near(out_angle, 1.25f, 1e-5f));
  CHECK(near(out_axis, axis, 1e-5f));
}

TEST_CASE("quat: angle_between") {
  const Quat a = Quat::from_axis_angle(Vec3::unit_y(), 0.3f);
  const Quat b = Quat::from_axis_angle(Vec3::unit_y(), 1.0f);
  CHECK(near(angle_between(a, b), 0.7f, 1e-5f));
  CHECK(near(angle_between(a, Quat{-a.x, -a.y, -a.z, -a.w}), 0.0f, 1e-3f));  // q and -q
}

TEST_CASE("quat: from_to rotates one direction onto another") {
  Rng rng(5);
  for (int i = 0; i < 100; ++i) {
    Vec3 a = rng.unit_vec3(), b = rng.unit_vec3();
    REQUIRE(near(rotate(Quat::from_to(a, b), a), b, 1e-4f));
  }
  // Opposite vectors pick any perpendicular axis.
  CHECK(near(rotate(Quat::from_to(Vec3::unit_x(), -Vec3::unit_x()), Vec3::unit_x()), -Vec3::unit_x(), 1e-5f));
  CHECK(same_rotation(Quat::from_to(Vec3::unit_y(), Vec3::unit_y()), Quat::identity()));
}

TEST_CASE("quat: from_euler applies yaw (Y), then pitch (X), then roll (Z) in that order of intrinsic axes") {
  const Quat q = Quat::from_euler_yxz(kPi / 2, 0, 0);
  CHECK(near(rotate(q, Vec3::unit_z()), Vec3::unit_x()));
  const Quat full = Quat::from_euler_yxz(0.3f, 0.2f, 0.1f);
  const Quat manual = Quat::from_axis_angle(Vec3::unit_y(), 0.3f) * Quat::from_axis_angle(Vec3::unit_x(), 0.2f) *
                      Quat::from_axis_angle(Vec3::unit_z(), 0.1f);
  CHECK(same_rotation(full, manual));
}

TEST_CASE("slerp: endpoints are exact") {
  Rng rng(6);
  for (int i = 0; i < 50; ++i) {
    Quat a = rng.rotation(), b = rng.rotation();
    REQUIRE(same_rotation(slerp(a, b, 0.0f), a));
    REQUIRE(same_rotation(slerp(a, b, 1.0f), b));
  }
}

TEST_CASE("slerp: constant angular velocity (accuracy)") {
  Rng rng(7);
  float worst = 0;
  for (int i = 0; i < 200; ++i) {
    Quat a = rng.rotation(), b = rng.rotation();
    const float total = angle_between(a, b);
    for (int s = 1; s < 10; ++s) {
      const float t = s / 10.0f;
      const Quat q = slerp(a, b, t);
      worst = std::fmax(worst, std::fabs(angle_between(a, q) - t * total));
      REQUIRE(near(length(q), 1.0f, 1e-5f));
    }
  }
  CHECK(worst < 1e-4f);  // radians
}

TEST_CASE("slerp: takes the shortest path") {
  const Quat a = Quat::identity();
  Quat b = Quat::from_axis_angle(Vec3::unit_y(), 0.5f);
  b = Quat{-b.x, -b.y, -b.z, -b.w};  // same rotation, opposite hemisphere
  const Quat mid = slerp(a, b, 0.5f);
  CHECK(near(angle_between(a, mid), 0.25f, 1e-5f));
}

TEST_CASE("slerp: nearly identical rotations stay stable") {
  const Quat a = Quat::from_axis_angle(Vec3::unit_x(), 1.0f);
  const Quat b = Quat::from_axis_angle(Vec3::unit_x(), 1.0f + 1e-6f);
  const Quat q = slerp(a, b, 0.5f);
  CHECK(near(length(q), 1.0f, 1e-6f));
  CHECK(same_rotation(q, a, 1e-6f));
}

TEST_CASE("nlerp: normalized and close to slerp for small angles") {
  const Quat a = Quat::from_axis_angle(Vec3::unit_y(), 0.0f);
  const Quat b = Quat::from_axis_angle(Vec3::unit_y(), 0.2f);
  CHECK(near(length(nlerp(a, b, 0.5f)), 1.0f));
  CHECK(angle_between(nlerp(a, b, 0.5f), slerp(a, b, 0.5f)) < 1e-3f);
}

// ---- Mat3 / Mat4 ------------------------------------------------------------------------------

TEST_CASE("mat3: quaternion round trip is accurate") {
  Rng rng(8);
  for (int i = 0; i < 500; ++i) {
    const Quat q = rng.rotation();
    REQUIRE(same_rotation(Quat::from_mat3(Mat3::from_quat(q)), q, 1e-5f));
  }
}

TEST_CASE("mat3: rotation matrix matches quaternion rotate") {
  Rng rng(9);
  for (int i = 0; i < 100; ++i) {
    const Quat q = rng.rotation();
    const Vec3 v = rng.vec3(-3, 3);
    REQUIRE(near(Mat3::from_quat(q) * v, rotate(q, v), 1e-4f));
  }
}

TEST_CASE("mat3: transpose, determinant, inverse") {
  const Mat3 m = Mat3::from_quat(Quat::from_axis_angle(normalize(Vec3{1, 1, 0}), 0.7f)) * Mat3::scale({2, 3, 4});
  CHECK(near(determinant(m), 24.0f, 1e-4f));
  const Mat3 inv = inverse(m);
  const Mat3 id = m * inv;
  for (int c = 0; c < 3; ++c)
    for (int r = 0; r < 3; ++r) REQUIRE(near(id.cols[c][r], c == r ? 1.0f : 0.0f, 1e-5f));
  const Mat3 t = transpose(m);
  CHECK(t.cols[0].y == m.cols[1].x);
}

TEST_CASE("mat4: identity and element access are column-major") {
  const Mat4 m = Mat4::translation({1, 2, 3});
  CHECK(m.at(0, 3) == 1.0f);  // row 0, column 3
  CHECK(m.at(1, 3) == 2.0f);
  CHECK(m.cols[3].z == 3.0f);
  CHECK(max_abs_diff(Mat4::identity() * m, m) == 0.0f);
}

TEST_CASE("mat4: multiply matches a scalar reference") {
  Rng rng(10);
  Mat4 a, b;
  for (int c = 0; c < 4; ++c)
    for (int r = 0; r < 4; ++r) {
      a.at(r, c) = rng.uniform(-2, 2);
      b.at(r, c) = rng.uniform(-2, 2);
    }
  const Mat4 p = a * b;
  for (int r = 0; r < 4; ++r)
    for (int c = 0; c < 4; ++c) {
      float ref = 0;
      for (int k = 0; k < 4; ++k) ref += a.at(r, k) * b.at(k, c);
      REQUIRE(near(p.at(r, c), ref, 1e-5f));
    }
}

TEST_CASE("mat4: transform_point vs transform_vector") {
  const Mat4 m = Mat4::translation({10, 0, 0}) * Mat4::scale({2, 2, 2});
  CHECK(transform_point(m, Vec3{1, 1, 1}) == Vec3{12, 2, 2});
  CHECK(transform_vector(m, Vec3{1, 1, 1}) == Vec3{2, 2, 2});
  CHECK((m * Vec4{1, 1, 1, 1}) == Vec4{12, 2, 2, 1});
}

TEST_CASE("mat4: transpose twice is identity") {
  Mat4 m = Mat4::rotation(Quat::from_axis_angle(Vec3::unit_x(), 0.4f)) * Mat4::translation({1, 2, 3});
  CHECK(max_abs_diff(transpose(transpose(m)), m) == 0.0f);
  CHECK(transpose(m).at(3, 0) == m.at(0, 3));
}

TEST_CASE("mat4: determinant of TRS equals the scale product") {
  const Mat4 m = Mat4::translation({4, 5, 6}) * Mat4::rotation(Quat::from_axis_angle(Vec3::unit_y(), 1.1f)) *
                 Mat4::scale({2, 0.5f, 3});
  CHECK(near(determinant(m), 3.0f, 1e-5f));
}

TEST_CASE("mat4: general inverse error < 1e-5 on random TRS matrices") {
  Rng rng(11);
  float worst = 0;
  for (int i = 0; i < 1000; ++i) {
    const Mat4 m = Mat4::translation(rng.vec3(-10, 10)) * Mat4::rotation(rng.rotation()) *
                   Mat4::scale({rng.uniform(0.5f, 2), rng.uniform(0.5f, 2), rng.uniform(0.5f, 2)});
    worst = std::fmax(worst, max_abs_diff(m * inverse(m), Mat4::identity()));
  }
  MESSAGE("worst |M * inverse(M) - I| = " << worst);
  CHECK(worst < 1e-5f);
}

TEST_CASE("mat4: general inverse error < 1e-5 on well-conditioned dense matrices") {
  Rng rng(12);
  float worst = 0;
  for (int i = 0; i < 1000; ++i) {
    Mat4 m;
    for (int c = 0; c < 4; ++c)
      for (int r = 0; r < 4; ++r) m.at(r, c) = rng.uniform(-0.25f, 0.25f) + (r == c ? 1.0f : 0.0f);
    worst = std::fmax(worst, max_abs_diff(m * inverse(m), Mat4::identity()));
  }
  MESSAGE("worst dense |M * inverse(M) - I| = " << worst);
  CHECK(worst < 1e-5f);
}

TEST_CASE("mat4: inverse of a perspective matrix") {
  const Mat4 p = Mat4::perspective_rh_zo(radians(60.0f), 16.0f / 9.0f, 0.1f, 100.0f);
  CHECK(max_abs_diff(p * inverse(p), Mat4::identity()) < 1e-5f);
}

TEST_CASE("mat4: affine inverse matches general inverse") {
  Rng rng(13);
  for (int i = 0; i < 100; ++i) {
    const Mat4 m = Mat4::translation(rng.vec3(-5, 5)) * Mat4::rotation(rng.rotation()) *
                   Mat4::scale({rng.uniform(0.5f, 2), rng.uniform(0.5f, 2), rng.uniform(0.5f, 2)});
    REQUIRE(max_abs_diff(inverse_affine(m), inverse(m)) < 1e-4f);
  }
}

TEST_CASE("mat4: singular matrix inverse reports failure") {
  Mat4 m = Mat4::scale({1, 0, 1});
  Mat4 out;
  CHECK_FALSE(try_inverse(m, out));
}

TEST_CASE("mat4: perspective_rh_zo maps near to 0 and far to 1") {
  const Mat4 p = Mat4::perspective_rh_zo(radians(90.0f), 1.0f, 0.5f, 50.0f);
  Vec4 n = p * Vec4{0, 0, -0.5f, 1};
  Vec4 f = p * Vec4{0, 0, -50.0f, 1};
  CHECK(near(n.z / n.w, 0.0f));
  CHECK(near(f.z / f.w, 1.0f));
  Vec4 edge = p * Vec4{1, 0, -1, 1};  // 45 degrees right at distance 1 -> NDC x = 1
  CHECK(near(edge.x / edge.w, 1.0f));
}

TEST_CASE("mat4: reversed-Z infinite perspective maps near to 1 and far towards 0") {
  const Mat4 p = Mat4::perspective_reversed_infinite(radians(60.0f), 1.0f, 0.1f);
  Vec4 n = p * Vec4{0, 0, -0.1f, 1};
  Vec4 f = p * Vec4{0, 0, -1e6f, 1};
  CHECK(near(n.z / n.w, 1.0f));
  CHECK(f.z / f.w < 1e-6f);
  CHECK(f.z / f.w >= 0.0f);
}

TEST_CASE("mat4: orthographic zero-to-one depth") {
  const Mat4 o = Mat4::ortho_rh_zo(-2, 2, -1, 1, 0.0f, 10.0f);
  CHECK(near((o * Vec4{2, 1, 0, 1}).x, 1.0f));
  CHECK(near((o * Vec4{0, 0, -10, 1}).z, 1.0f));
  CHECK(near((o * Vec4{0, 0, 0, 1}).z, 0.0f));
}

TEST_CASE("mat4: look_at puts the target on the -Z axis") {
  const Vec3 eye{3, 2, 5}, target{0, 1, 0};
  const Mat4 v = Mat4::look_at_rh(eye, target, Vec3::unit_y());
  const Vec3 t = transform_point(v, target);
  CHECK(near(t.x, 0.0f, 1e-5f));
  CHECK(near(t.y, 0.0f, 1e-5f));
  CHECK(near(t.z, -length(target - eye), 1e-5f));
  CHECK(near(transform_point(v, eye), Vec3{0, 0, 0}, 1e-5f));
}
