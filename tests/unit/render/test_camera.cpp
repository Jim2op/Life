#include <doctest/doctest.h>
#include <kiln/render/camera.h>

#include <cmath>

using namespace kiln::render;
using namespace kiln::math;

namespace {
bool near3(Vec3 a, Vec3 b, float eps = 1e-4f) {
  return std::fabs(a.x - b.x) < eps && std::fabs(a.y - b.y) < eps && std::fabs(a.z - b.z) < eps;
}
}  // namespace

TEST_CASE("camera: default orientation looks down -Z with +X to the right") {
  Camera c;
  c.yaw = c.pitch = 0;
  CHECK(near3(c.forward(), {0, 0, -1}));
  CHECK(near3(c.right(), {1, 0, 0}));
}

TEST_CASE("camera: positive yaw turns left, positive pitch looks up") {
  Camera c;
  c.yaw = kHalfPi;
  c.pitch = 0;
  CHECK(near3(c.forward(), {-1, 0, 0}));
  c.yaw = 0;
  c.pitch = radians(45.0f);
  CHECK(c.forward().y > 0.7f);
}

TEST_CASE("camera: view matrix puts the camera at the origin and forward on -Z") {
  Camera c;
  c.position = {3, 2, 1};
  c.yaw = 0.4f;
  c.pitch = -0.2f;
  const Mat4 v = c.view();
  CHECK(near3(transform_point(v, c.position), {0, 0, 0}));
  const Vec3 ahead = transform_point(v, c.position + c.forward() * 5.0f);
  CHECK(near3(ahead, {0, 0, -5}));
}

TEST_CASE("camera: look_at aims at the target") {
  Camera c;
  c.position = {2, 3, 4};
  c.look_at({-1, 0.5f, -2});
  CHECK(near3(c.forward(), normalize(Vec3{-1, 0.5f, -2} - c.position)));
}

TEST_CASE("fly camera: moves along its axes at the configured speed") {
  Camera c;
  c.position = {0, 0, 0};
  c.yaw = c.pitch = 0;
  FlyInput in;
  in.move = {0, 0, 1};
  update_fly_camera(c, in, 0.5f, {2.0f, 4.0f, 0.0f});
  CHECK(near3(c.position, {0, 0, -1}));
  in.move = {1, 0, 0};
  in.boost = true;
  update_fly_camera(c, in, 0.25f, {2.0f, 4.0f, 0.0f});
  CHECK(near3(c.position, {2, 0, -1}));
}

TEST_CASE("fly camera: mouse look turns and pitch is clamped short of vertical") {
  Camera c;
  c.yaw = c.pitch = 0;
  FlyInput in;
  in.look_x = -100;  // mouse left -> turn left
  update_fly_camera(c, in, 0.016f, {3, 4, 0.01f});
  CHECK(c.yaw == doctest::Approx(1.0f));
  in = {};
  in.look_y = -100000;  // way up
  update_fly_camera(c, in, 0.016f, {3, 4, 0.01f});
  CHECK(c.pitch == doctest::Approx(radians(89.0f)));
}

TEST_CASE("camera presets: known names resolve, unknown names fail") {
  Camera c;
  CHECK(camera_preset("face", c));
  CHECK(c.fov_y < radians(40.0f));
  CHECK(c.forward().z < -0.9f);  // looking at the face from the front
  CHECK(camera_preset("body", c));
  CHECK(camera_preset("profile", c));
  CHECK(camera_preset("top", c));
  CHECK(c.forward().y < -0.99f);
  CHECK(camera_preset("default", c));
  CHECK_FALSE(camera_preset("nope", c));
}

TEST_CASE("camera: reversed-Z projection maps near plane to depth 1") {
  Camera c;
  const Mat4 p = c.projection(16.0f / 9.0f);
  const Vec4 clip = p * Vec4{0, 0, -c.near_z, 1};
  CHECK(clip.z / clip.w == doctest::Approx(1.0f));
}
