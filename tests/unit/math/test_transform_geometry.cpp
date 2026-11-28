#include <doctest/doctest.h>
#include "math_test_util.h"

using namespace kiln::math;
using namespace kiln::math::test;

// ---- Transform --------------------------------------------------------------------------------

TEST_CASE("transform: identity") {
  const Transform t = Transform::identity();
  CHECK(near(t.transform_point({1, 2, 3}), Vec3{1, 2, 3}));
  CHECK(max_abs_diff(t.to_mat4(), Mat4::identity()) == 0.0f);
}

TEST_CASE("transform: to_mat4 equals T * R * S") {
  Rng rng(20);
  for (int i = 0; i < 100; ++i) {
    Transform t{rng.vec3(-5, 5), rng.rotation(), {rng.uniform(0.5f, 2), rng.uniform(0.5f, 2), rng.uniform(0.5f, 2)}};
    const Mat4 ref = Mat4::translation(t.translation) * Mat4::rotation(t.rotation) * Mat4::scale(t.scale);
    REQUIRE(max_abs_diff(t.to_mat4(), ref) < 1e-5f);
  }
}

TEST_CASE("transform: point transform matches the matrix") {
  Rng rng(21);
  for (int i = 0; i < 100; ++i) {
    Transform t{rng.vec3(-5, 5), rng.rotation(), {rng.uniform(0.5f, 2), rng.uniform(0.5f, 2), rng.uniform(0.5f, 2)}};
    const Vec3 p = rng.vec3(-3, 3);
    REQUIRE(near(t.transform_point(p), transform_point(t.to_mat4(), p), 1e-4f));
  }
}

TEST_CASE("transform: combine with uniform scale equals matrix product") {
  Rng rng(22);
  for (int i = 0; i < 100; ++i) {
    const float sa = rng.uniform(0.5f, 2), sb = rng.uniform(0.5f, 2);
    Transform parent{rng.vec3(-5, 5), rng.rotation(), {sa, sa, sa}};
    Transform child{rng.vec3(-5, 5), rng.rotation(), {sb, sb, sb}};
    REQUIRE(max_abs_diff(combine(parent, child).to_mat4(), parent.to_mat4() * child.to_mat4()) < 1e-4f);
  }
}

TEST_CASE("transform: inverse undoes the transform (uniform scale)") {
  Rng rng(23);
  for (int i = 0; i < 100; ++i) {
    const float s = rng.uniform(0.5f, 2);
    Transform t{rng.vec3(-5, 5), rng.rotation(), {s, s, s}};
    const Vec3 p = rng.vec3(-3, 3);
    REQUIRE(near(inverse(t).transform_point(t.transform_point(p)), p, 1e-4f));
  }
}

TEST_CASE("transform: decomposition accuracy on random TRS matrices") {
  Rng rng(24);
  float worst_t = 0, worst_s = 0, worst_r = 0;
  for (int i = 0; i < 2000; ++i) {
    Transform in{rng.vec3(-100, 100), rng.rotation(),
                 {rng.uniform(0.1f, 5), rng.uniform(0.1f, 5), rng.uniform(0.1f, 5)}};
    Transform out;
    REQUIRE(decompose(in.to_mat4(), out));
    worst_t = std::fmax(worst_t, length(out.translation - in.translation));
    worst_s = std::fmax(worst_s, length(out.scale - in.scale));
    worst_r = std::fmax(worst_r, angle_between(out.rotation, in.rotation));
  }
  MESSAGE("decompose worst errors: translation " << worst_t << ", scale " << worst_s << ", rotation " << worst_r);
  CHECK(worst_t < 1e-4f);  // translations up to 100 units: ~1e-6 relative
  CHECK(worst_s < 1e-5f);
  CHECK(worst_r < 1e-4f);
}

TEST_CASE("transform: decompose rebuilds the same matrix (< 1e-5)") {
  Rng rng(25);
  float worst = 0;
  for (int i = 0; i < 1000; ++i) {
    Transform in{rng.vec3(-10, 10), rng.rotation(), {rng.uniform(0.5f, 2), rng.uniform(0.5f, 2), rng.uniform(0.5f, 2)}};
    Transform out;
    REQUIRE(decompose(in.to_mat4(), out));
    worst = std::fmax(worst, max_abs_diff(out.to_mat4(), in.to_mat4()));
  }
  MESSAGE("decompose rebuild worst = " << worst);
  CHECK(worst < 1e-5f);
}

TEST_CASE("transform: decompose handles a mirrored (negative) scale") {
  Transform in{{1, 2, 3}, Quat::from_axis_angle(Vec3::unit_y(), 0.5f), {-2, 1, 1}};
  Transform out;
  REQUIRE(decompose(in.to_mat4(), out));
  CHECK(max_abs_diff(out.to_mat4(), in.to_mat4()) < 1e-5f);
  CHECK(out.scale.x * out.scale.y * out.scale.z < 0.0f);
}

TEST_CASE("transform: decompose rejects degenerate scale") {
  Transform out;
  CHECK_FALSE(decompose(Mat4::scale({1, 0, 1}), out));
}

TEST_CASE("transform: lerp blends components") {
  Transform a{{0, 0, 0}, Quat::identity(), {1, 1, 1}};
  Transform b{{10, 0, 0}, Quat::from_axis_angle(Vec3::unit_y(), 1.0f), {3, 3, 3}};
  Transform m = lerp(a, b, 0.5f);
  CHECK(near(m.translation, Vec3{5, 0, 0}));
  CHECK(near(m.scale, Vec3{2, 2, 2}));
  CHECK(near(angle_between(m.rotation, a.rotation), 0.5f, 1e-4f));
}

// ---- AABB -------------------------------------------------------------------------------------

TEST_CASE("aabb: empty, expand, contains") {
  AABB box = AABB::empty();
  CHECK_FALSE(box.valid());
  box.expand({1, 2, 3});
  box.expand({-1, 0, 5});
  CHECK(box.valid());
  CHECK(box.min == Vec3{-1, 0, 3});
  CHECK(box.max == Vec3{1, 2, 5});
  CHECK(box.contains({0, 1, 4}));
  CHECK_FALSE(box.contains({0, 3, 4}));
}

TEST_CASE("aabb: center, extents, surface area, volume") {
  AABB box{{0, 0, 0}, {2, 4, 6}};
  CHECK(box.center() == Vec3{1, 2, 3});
  CHECK(box.extents() == Vec3{1, 2, 3});
  CHECK(box.surface_area() == 2 * (2 * 4 + 4 * 6 + 6 * 2));
  CHECK(box.volume() == 48.0f);
}

TEST_CASE("aabb: intersects and merge") {
  AABB a{{0, 0, 0}, {1, 1, 1}}, b{{0.5f, 0.5f, 0.5f}, {2, 2, 2}}, c{{3, 3, 3}, {4, 4, 4}};
  CHECK(intersects(a, b));
  CHECK_FALSE(intersects(a, c));
  CHECK(intersects(a, AABB{{1, 0, 0}, {2, 1, 1}}));  // touching faces count
  const AABB m = merge(a, c);
  CHECK(m.min == Vec3{0, 0, 0});
  CHECK(m.max == Vec3{4, 4, 4});
}

TEST_CASE("aabb: transform by a rotation contains all transformed corners") {
  Rng rng(26);
  const AABB box{{-1, -2, -3}, {1, 2, 3}};
  for (int i = 0; i < 100; ++i) {
    const Mat4 m = Mat4::translation(rng.vec3(-5, 5)) * Mat4::rotation(rng.rotation());
    const AABB t = transform(box, m);
    for (int c = 0; c < 8; ++c) {
      const Vec3 corner{c & 1 ? box.max.x : box.min.x, c & 2 ? box.max.y : box.min.y, c & 4 ? box.max.z : box.min.z};
      const Vec3 p = transform_point(m, corner);
      REQUIRE(t.contains(p, 1e-4f));
    }
  }
}

TEST_CASE("aabb: closest point and distance") {
  AABB box{{0, 0, 0}, {1, 1, 1}};
  CHECK(box.closest_point({2, 0.5f, 0.5f}) == Vec3{1, 0.5f, 0.5f});
  CHECK(near(box.distance_sq({2, 2, 0.5f}), 2.0f));
  CHECK(box.distance_sq({0.5f, 0.5f, 0.5f}) == 0.0f);
}

// ---- Sphere / Plane / Ray ---------------------------------------------------------------------

TEST_CASE("sphere: contains and intersects") {
  Sphere s{{0, 0, 0}, 1};
  CHECK(s.contains({0.5f, 0, 0}));
  CHECK_FALSE(s.contains({1.5f, 0, 0}));
  CHECK(intersects(s, Sphere{{1.5f, 0, 0}, 0.6f}));
  CHECK_FALSE(intersects(s, Sphere{{3, 0, 0}, 1}));
  CHECK(intersects(s, AABB{{0.9f, -1, -1}, {2, 1, 1}}));
  CHECK_FALSE(intersects(s, AABB{{1.1f, 1.1f, 1.1f}, {2, 2, 2}}));
}

TEST_CASE("plane: from point and normal, signed distance") {
  const Plane p = Plane::from_point_normal({0, 2, 0}, Vec3::unit_y());
  CHECK(p.distance({0, 5, 0}) == 3.0f);
  CHECK(p.distance({7, -1, 3}) == -3.0f);
}

TEST_CASE("plane: from three points is counter-clockwise front facing") {
  const Plane p = Plane::from_points({0, 0, 0}, {1, 0, 0}, {0, 1, 0});
  CHECK(near(p.normal, Vec3::unit_z()));
  CHECK(near(p.distance({0, 0, 2}), 2.0f));
}

TEST_CASE("plane: normalize scales normal and d together") {
  Plane p{{0, 2, 0}, -4};  // y = 2
  p = normalize(p);
  CHECK(near(p.normal, Vec3::unit_y()));
  CHECK(near(p.distance({0, 3, 0}), 1.0f));
}

TEST_CASE("ray: hits a plane in front, misses one behind or parallel") {
  const Plane ground = Plane::from_point_normal({0, 0, 0}, Vec3::unit_y());
  float t = 0;
  CHECK(intersect(Ray{{0, 5, 0}, {0, -1, 0}}, ground, t));
  CHECK(near(t, 5.0f));
  CHECK_FALSE(intersect(Ray{{0, 5, 0}, {0, 1, 0}}, ground, t));
  CHECK_FALSE(intersect(Ray{{0, 5, 0}, {1, 0, 0}}, ground, t));
}

TEST_CASE("ray: sphere hit distance, inside start, miss") {
  const Sphere s{{0, 0, -10}, 2};
  float t = 0;
  CHECK(intersect(Ray{{0, 0, 0}, {0, 0, -1}}, s, t));
  CHECK(near(t, 8.0f));
  CHECK(intersect(Ray{{0, 0, -10}, {0, 0, -1}}, s, t));  // origin inside
  CHECK(near(t, 0.0f));
  CHECK_FALSE(intersect(Ray{{0, 5, 0}, {0, 0, -1}}, s, t));
}

TEST_CASE("ray: AABB slab test including axis-parallel rays") {
  const AABB box{{-1, -1, -1}, {1, 1, 1}};
  float t = 0;
  CHECK(intersect(Ray{{-5, 0, 0}, {1, 0, 0}}, box, t));
  CHECK(near(t, 4.0f));
  CHECK_FALSE(intersect(Ray{{-5, 2, 0}, {1, 0, 0}}, box, t));
  CHECK_FALSE(intersect(Ray{{5, 0, 0}, {1, 0, 0}}, box, t));  // pointing away
  CHECK(intersect(Ray{{0, 0, 0}, normalize(Vec3{1, 1, 1})}, box, t));
  CHECK(t == 0.0f);  // starts inside
}

TEST_CASE("ray: at() walks along the direction") {
  Ray r{{1, 0, 0}, {0, 1, 0}};
  CHECK(r.at(3) == Vec3{1, 3, 0});
}

// ---- Frustum ----------------------------------------------------------------------------------

TEST_CASE("frustum: planes from view-projection cull correctly") {
  const Mat4 view = Mat4::look_at_rh({0, 0, 0}, {0, 0, -1}, Vec3::unit_y());
  const Mat4 proj = Mat4::perspective_rh_zo(radians(90.0f), 1.0f, 0.1f, 100.0f);
  const Frustum f = Frustum::from_view_proj(proj * view);
  CHECK(f.contains(Sphere{{0, 0, -10}, 1}));
  CHECK_FALSE(f.contains(Sphere{{0, 0, 10}, 1}));      // behind
  CHECK_FALSE(f.contains(Sphere{{0, 0, -200}, 1}));    // past far
  CHECK_FALSE(f.contains(Sphere{{30, 0, -10}, 1}));    // right of the 45-degree side plane
  CHECK(f.contains(Sphere{{10.5f, 0, -10}, 1}));       // straddles the side plane
  CHECK(f.contains(AABB{{-1, -1, -11}, {1, 1, -9}}));
  CHECK_FALSE(f.contains(AABB{{-1, -1, 5}, {1, 1, 6}}));
}

TEST_CASE("frustum: planes are normalized and face inward") {
  const Mat4 proj = Mat4::perspective_rh_zo(radians(60.0f), 1.5f, 0.1f, 50.0f);
  const Frustum f = Frustum::from_view_proj(proj);
  for (const Plane& p : f.planes) {
    REQUIRE(near(length(p.normal), 1.0f, 1e-5f));
    REQUIRE(p.distance({0, 0, -5}) > 0.0f);
  }
}
