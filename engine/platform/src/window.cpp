#include <kiln/platform/window.h>

#include <SDL3/SDL.h>
#include <tracy/Tracy.hpp>

#include <cstdio>

namespace kiln::platform {

Window::~Window() { close(); }

bool Window::open(const WindowDesc& desc) {
  ZoneScoped;
  if (window_ != nullptr) return true;
  if (!SDL_InitSubSystem(SDL_INIT_VIDEO)) {
    std::fprintf(stderr, "[platform] SDL_InitSubSystem(VIDEO) failed: %s\n", SDL_GetError());
    return false;
  }
  SDL_WindowFlags flags = SDL_WINDOW_HIGH_PIXEL_DENSITY;
  if (desc.resizable) flags |= SDL_WINDOW_RESIZABLE;
  if (desc.hidden) flags |= SDL_WINDOW_HIDDEN;
  window_ = SDL_CreateWindow(desc.title, static_cast<int>(desc.width), static_cast<int>(desc.height), flags);
  if (window_ == nullptr) {
    std::fprintf(stderr, "[platform] SDL_CreateWindow failed: %s\n", SDL_GetError());
    SDL_QuitSubSystem(SDL_INIT_VIDEO);
    return false;
  }
  int pw = 0, ph = 0;
  SDL_GetWindowSizeInPixels(window_, &pw, &ph);
  width_ = static_cast<uint32_t>(pw);
  height_ = static_cast<uint32_t>(ph);
  return true;
}

void Window::close() {
  if (window_ == nullptr) return;
  SDL_DestroyWindow(window_);
  window_ = nullptr;
  SDL_QuitSubSystem(SDL_INIT_VIDEO);
  SDL_Quit();
}

Window::Native Window::native() const {
  Native n;
  if (window_ == nullptr) return n;
  const SDL_PropertiesID props = SDL_GetWindowProperties(window_);
#if defined(_WIN32)
  n.window = SDL_GetPointerProperty(props, SDL_PROP_WINDOW_WIN32_HWND_POINTER, nullptr);
  n.instance = SDL_GetPointerProperty(props, SDL_PROP_WINDOW_WIN32_INSTANCE_POINTER, nullptr);
#endif
  return n;
}

void Window::set_size(uint32_t width, uint32_t height) {
  if (window_ != nullptr) SDL_SetWindowSize(window_, static_cast<int>(width), static_cast<int>(height));
}

bool Window::pump_events() {
  ZoneScoped;
  bool keep_running = true;
  SDL_Event event;
  while (SDL_PollEvent(&event)) {
    switch (event.type) {
      case SDL_EVENT_QUIT:
      case SDL_EVENT_WINDOW_CLOSE_REQUESTED:
        keep_running = false;
        break;
      case SDL_EVENT_WINDOW_MINIMIZED:
        width_ = height_ = 0;
        break;
      case SDL_EVENT_WINDOW_RESTORED: {
        int pw = 0, ph = 0;
        SDL_GetWindowSizeInPixels(window_, &pw, &ph);
        width_ = static_cast<uint32_t>(pw);
        height_ = static_cast<uint32_t>(ph);
        break;
      }
      case SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED:
        width_ = static_cast<uint32_t>(event.window.data1);
        height_ = static_cast<uint32_t>(event.window.data2);
        break;
      default:
        break;
    }
  }
  return keep_running;
}

}  // namespace kiln::platform
