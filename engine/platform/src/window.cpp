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
  width_ = desc.width;
  height_ = desc.height;
  return true;
}

void Window::close() {
  if (window_ == nullptr) return;
  SDL_DestroyWindow(window_);
  window_ = nullptr;
  SDL_QuitSubSystem(SDL_INIT_VIDEO);
  SDL_Quit();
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
