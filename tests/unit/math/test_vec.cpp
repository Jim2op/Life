#include <doctest/doctest.h>
#include "math_test_util.h"

using namespace kiln::math;
using namespace kiln::math::test;

TEST_CASE("scalar: constants and conversions") {
  CHECK(near(kPi, 3.14159265f));
  CHECK(near(radians(180.0f), kPi));
  CHECK(near(degrees(kPi / 2), 90.0f));
}

TEST_CASE("scalar: clamp, lerp, saturate, sign") {
  CHECK(clamp(5.0f, 0.0f, 1.0f) == 1.0f);
  CHECK(clamp(-5.0f, 0.0f, 1.0f) == 0.0f);
  CHECK(lerp(2.0f, 4.0f, 0.25f) == 2.5f);
  CHECK(saturate(1.5f) == 1.0f);
  CHECK(sign(-3.0f) == -1.0f);
  CHECK(sign(0.0f) == 0.0f);
}

TEST_CASE("scalar: smoothstep endpoints and midpoint") {
  CHECK(smoothstep(0.0f, 1.0f, 0.0f) == 0.0f);
  CHECK(smoothstep(0.0f, 1.0f, 1.0f) == 1.0f);
  CHECK(near(smoothstep(0.0f, 1.0f, 0.5f), 0.5f));
}

TEST_CASE("vec2: arithmetic, dot, length, perp") {
  Vec2 a{3, 4};
  CHECK(length(a) == 5.0f);
  CHECK(dot(a, Vec2{1, 0}) == 3.0f);
  CHECK((a + Vec2{1, 1}).x == 4.0f);
  CHECK((a * 2.0f).y == 8.0f);
  CHECK(dot(perp(a), a) == 0.0f);
}

TEST_CASE("vec3: arithmetic operators") {
  Vec3 a{1, 2, 3}, b{4, 5, 6};
  CHECK((a + b) == Vec3{5, 7, 9});
  CHECK((b - a) == Vec3{3, 3, 3});
  CHECK((a * 2.0f) == Vec3{2, 4, 6});
  CHECK((2.0f * a) == Vec3{2, 4, 6});
  CHECK((a * b) == Vec3{4, 10, 18});
  CHECK((b / 2.0f) == Vec3{2, 2.5f, 3});
  CHECK(-a == Vec3{-1, -2, -3});
  Vec3 c = a;
  c += b;
  c -= Vec3{1, 1, 1};
  c *= 2.0f;
  CHECK(c == Vec3{8, 12, 16});
}

TEST_CASE("vec3: dot and cross follow the right-hand rule") {
  CHECK(dot(Vec3{1, 2, 3}, Vec3{4, 5, 6}) == 32.0f);
  CHECK(cross(Vec3::unit_x(), Vec3::unit_y()) == Vec3::unit_z());
  CHECK(cross(Vec3::unit_y(), Vec3::unit_z()) == Vec3::unit_x());
  CHECK(cross(Vec3::unit_z(), Vec3::unit_x()) == Vec3::unit_y());
}

TEST_CASE("vec3: cross is perpendicular to both inputs") {
  Rng rng(1);
  for (int i = 0; i < 100; ++i) {
    Vec3 a = rng.vec3(-10, 10), b = rng.vec3(-10, 10);
    Vec3 c = cross(a, b);
    REQUIRE(near(dot(c, a), 0.0f, 1e-3f));
    REQUIRE(near(dot(c, b), 0.0f, 1e-3f));
  }
}

TEST_CASE("vec3: length and normalize") {
  Vec3 v{2, 3, 6};
  CHECK(length(v) == 7.0f);
  CHECK(length_sq(v) == 49.0f);
  CHECK(near(length(normalize(v)), 1.0f));
  CHECK(distance(Vec3{1, 0, 0}, Vec3{4, 4, 0}) == 5.0f);
}

TEST_CASE("vec3: normalize_or returns fallback for zero vector") {
  CHECK(normalize_or(Vec3{0, 0, 0}, Vec3::unit_y()) == Vec3::unit_y());
  CHECK(near(normalize_or(Vec3{0, 0, 5}, Vec3::unit_y()), Vec3::unit_z()));
}

TEST_CASE("vec3: min, max, abs, lerp") {
  CHECK(min(Vec3{1, 5, 3}, Vec3{4, 2, 6}) == Vec3{1, 2, 3});
  CHECK(max(Vec3{1, 5, 3}, Vec3{4, 2, 6}) == Vec3{4, 5, 6});
  CHECK(abs(Vec3{-1, 2, -3}) == Vec3{1, 2, 3});
  CHECK(lerp(Vec3{0, 0, 0}, Vec3{10, 20, 30}, 0.5f) == Vec3{5, 10, 15});
}

TEST_CASE("vec3: indexing") {
  Vec3 v{7, 8, 9};
  CHECK(v[0] == 7);
  CHECK(v[2] == 9);
  v[1] = 1;
  CHECK(v.y == 1);
}

TEST_CASE("vec3: reflect and project") {
  CHECK(reflect(Vec3{1, -1, 0}, Vec3::unit_y()) == Vec3{1, 1, 0});
  CHECK(near(project(Vec3{3, 4, 0}, Vec3::unit_x()), Vec3{3, 0, 0}));
}

TEST_CASE("vec3: any_orthogonal is unit length and perpendicular") {
  Rng rng(2);
  for (int i = 0; i < 100; ++i) {
    Vec3 n = rng.unit_vec3();
    Vec3 t = any_orthogonal(n);
    REQUIRE(near(length(t), 1.0f, 1e-4f));
    REQUIRE(near(dot(t, n), 0.0f, 1e-4f));
  }
  CHECK(near(dot(any_orthogonal(Vec3::unit_x()), Vec3::unit_x()), 0.0f));
}

TEST_CASE("vec4: SIMD arithmetic matches scalar results") {
  Vec4 a{1, 2, 3, 4}, b{5, 6, 7, 8};
  CHECK((a + b) == Vec4{6, 8, 10, 12});
  CHECK((b - a) == Vec4{4, 4, 4, 4});
  CHECK((a * b) == Vec4{5, 12, 21, 32});
  CHECK((a * 2.0f) == Vec4{2, 4, 6, 8});
  CHECK((b / 2.0f) == Vec4{2.5f, 3, 3.5f, 4});
  CHECK(dot(a, b) == 70.0f);
}

TEST_CASE("vec4: alignment and size") {
  CHECK(alignof(Vec4) == 16);
  CHECK(sizeof(Vec4) == 16);
  CHECK(sizeof(Vec3) == 12);
}

TEST_CASE("vec4: xyz, construction from Vec3, min/max, length") {
  Vec4 v{Vec3{1, 2, 3}, 1};
  CHECK(v.xyz() == Vec3{1, 2, 3});
  CHECK(v.w == 1.0f);
  CHECK(min(Vec4{1, 5, 3, 9}, Vec4{4, 2, 6, 0}) == Vec4{1, 2, 3, 0});
  CHECK(max(Vec4{1, 5, 3, 9}, Vec4{4, 2, 6, 0}) == Vec4{4, 5, 6, 9});
  CHECK(length(Vec4{2, 0, 0, 0}) == 2.0f);
  CHECK(near(length(normalize(Vec4{1, 2, 3, 4})), 1.0f));
}

TEST_CASE("vec4: lerp") {
  CHECK(lerp(Vec4{0, 0, 0, 0}, Vec4{4, 8, 12, 16}, 0.25f) == Vec4{1, 2, 3, 4});
}
