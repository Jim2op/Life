#pragma once

#include <kiln/math/math.h>

#include <string_view>

namespace kiln::render {

// Perspective camera. yaw 0 / pitch 0 looks down -Z; positive yaw turns left (counter-clockwise
// seen from above); positive pitch looks up. Uses the reversed-Z infinite projection.
struct Camera {
  math::Vec3 position{0, 1.6f, 3.0f};
  float yaw = 0.0f;
  float pitch = 0.0f;
  float fov_y = math::radians(50.0f);
  float near_z = 0.05f;

  math::Vec3 forward() const;
  math::Vec3 right() const;
  math::Mat4 view() const;
  math::Mat4 projection(float aspect) const;
  void look_at(math::Vec3 target);
};

struct FlyInput {
  math::Vec3 move{0, 0, 0};  // x = right, y = up, z = forward; each -1..1
  float look_x = 0.0f;       // mouse delta in pixels (right = positive)
  float look_y = 0.0f;       // mouse delta in pixels (down = positive)
  bool boost = false;
};

struct FlySettings {
  float speed = 3.0f;         // m/s
  float boost_factor = 4.0f;
  float sensitivity = 0.0025f;  // radians per pixel
};

void update_fly_camera(Camera& camera, const FlyInput& input, float dt, const FlySettings& settings = {});

// Named camera presets for screenshots (`--camera <name>`): default, face, body, profile, top.
// Positions assume a human about 1.75 m tall standing at the origin facing +Z.
bool camera_preset(std::string_view name, Camera& out);

}  // namespace kiln::render
