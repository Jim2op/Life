#include <kiln/render/camera.h>

namespace kiln::render {

using namespace math;

Vec3 Camera::forward() const {
  const float cp = std::cos(pitch);
  return {-std::sin(yaw) * cp, std::sin(pitch), -std::cos(yaw) * cp};
}

Vec3 Camera::right() const { return {std::cos(yaw), 0.0f, -std::sin(yaw)}; }

Mat4 Camera::view() const { return Mat4::look_at_rh(position, position + forward(), Vec3::unit_y()); }

Mat4 Camera::projection(float aspect) const { return Mat4::perspective_reversed_infinite(fov_y, aspect, near_z); }

void Camera::look_at(Vec3 target) {
  const Vec3 d = normalize_or(target - position, Vec3{0, 0, -1});
  pitch = std::asin(clamp(d.y, -1.0f, 1.0f));
  yaw = std::atan2(-d.x, -d.z);
}

void update_fly_camera(Camera& camera, const FlyInput& input, float dt, const FlySettings& settings) {
  camera.yaw -= input.look_x * settings.sensitivity;
  camera.pitch -= input.look_y * settings.sensitivity;
  const float limit = radians(89.0f);
  camera.pitch = clamp(camera.pitch, -limit, limit);
  if (camera.yaw > kPi) camera.yaw -= kTwoPi;
  if (camera.yaw < -kPi) camera.yaw += kTwoPi;

  const float speed = settings.speed * (input.boost ? settings.boost_factor : 1.0f);
  const Vec3 move = camera.right() * input.move.x + Vec3::unit_y() * input.move.y + camera.forward() * input.move.z;
  camera.position += move * (speed * dt);
}

bool camera_preset(std::string_view name, Camera& out) {
  Camera c;
  if (name == "default" || name.empty()) {
    c.position = {0.0f, 1.5f, 3.5f};
    c.fov_y = radians(50.0f);
    c.look_at({0.0f, 1.0f, 0.0f});
  } else if (name == "face") {
    c.position = {0.0f, 1.65f, 0.55f};
    c.fov_y = radians(30.0f);
    c.look_at({0.0f, 1.63f, 0.0f});
  } else if (name == "body") {
    c.position = {0.0f, 1.0f, 3.2f};
    c.fov_y = radians(40.0f);
    c.look_at({0.0f, 0.9f, 0.0f});
  } else if (name == "profile") {
    c.position = {0.6f, 1.65f, 0.0f};
    c.fov_y = radians(30.0f);
    c.look_at({0.0f, 1.63f, 0.0f});
  } else if (name == "top") {
    c.position = {0.0f, 4.0f, 0.01f};
    c.fov_y = radians(50.0f);
    c.look_at({0.0f, 0.0f, 0.0f});
  } else {
    return false;
  }
  out = c;
  return true;
}

}  // namespace kiln::render
