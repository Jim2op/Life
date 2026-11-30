#pragma once

#include <cstdint>

namespace kiln::platform {

// Keys the engine tools use. Game input (rebinding, gamepad) gets its own system later.
enum class Key : uint8_t { W, A, S, D, Q, E, Space, LeftShift, LeftCtrl, Escape, F1, F2, F3, F12, Num1, Num2, Num3, Num4, Num5, R, O, L, H, Count };
enum class MouseButton : uint8_t { Left, Right, Middle, Count };

// Snapshot of keyboard and mouse for the current frame. *_pressed and deltas cover only the
// events pumped this frame.
struct InputState {
  bool key_down[static_cast<int>(Key::Count)] = {};
  bool key_pressed[static_cast<int>(Key::Count)] = {};
  bool mouse_down[static_cast<int>(MouseButton::Count)] = {};
  float mouse_dx = 0.0f;
  float mouse_dy = 0.0f;
  float wheel = 0.0f;

  bool down(Key k) const { return key_down[static_cast<int>(k)]; }
  bool pressed(Key k) const { return key_pressed[static_cast<int>(k)]; }
  bool down(MouseButton b) const { return mouse_down[static_cast<int>(b)]; }
};

}  // namespace kiln::platform
