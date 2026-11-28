#pragma once

#include <kiln/platform/input.h>

#include <cstdint>

struct SDL_Window;  // SDL3 type, kept out of the public header

namespace kiln::platform {

struct WindowDesc {
  const char* title = "Kiln";
  uint32_t width = 1280;
  uint32_t height = 720;
  bool resizable = true;
  bool hidden = false;  // for automated runs that need no visible window
};

// One OS window. Owns the SDL video subsystem while open. Not copyable.
class Window {
 public:
  Window() = default;
  ~Window();
  Window(const Window&) = delete;
  Window& operator=(const Window&) = delete;

  // Returns false (and logs the SDL error to stderr) if the window could not be created.
  bool open(const WindowDesc& desc);
  void close();

  // Pumps OS events. Returns false once the user asked to quit (window close, Alt+F4).
  bool pump_events();

  bool is_open() const { return window_ != nullptr; }

  // OS handles for graphics surface creation (Win32: HWND and HINSTANCE).
  struct Native {
    void* window = nullptr;
    void* instance = nullptr;
  };
  Native native() const;

  // Requests a new client size. The change arrives through pump_events() as a pixel-size update.
  void set_size(uint32_t width, uint32_t height);
  bool minimized() const { return width_ == 0 || height_ == 0; }

  const InputState& input() const { return input_; }
  // Hides the cursor and reports raw mouse motion (for camera look while a button is held).
  void set_relative_mouse(bool enabled);
  uint32_t width() const { return width_; }
  uint32_t height() const { return height_; }

 private:
  SDL_Window* window_ = nullptr;
  uint32_t width_ = 0;
  uint32_t height_ = 0;
  InputState input_;
  bool relative_mouse_ = false;
};

}  // namespace kiln::platform
