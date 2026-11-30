#include <kiln/platform/window.h>

#include <SDL3/SDL.h>
#include <SDL3/SDL_vulkan.h>
#include <tracy/Tracy.hpp>

#include <cstdio>

namespace kiln::platform {

namespace {
int key_index(SDL_Scancode sc) {
  switch (sc) {
    case SDL_SCANCODE_W: return static_cast<int>(Key::W);
    case SDL_SCANCODE_A: return static_cast<int>(Key::A);
    case SDL_SCANCODE_S: return static_cast<int>(Key::S);
    case SDL_SCANCODE_D: return static_cast<int>(Key::D);
    case SDL_SCANCODE_Q: return static_cast<int>(Key::Q);
    case SDL_SCANCODE_E: return static_cast<int>(Key::E);
    case SDL_SCANCODE_SPACE: return static_cast<int>(Key::Space);
    case SDL_SCANCODE_LSHIFT: return static_cast<int>(Key::LeftShift);
    case SDL_SCANCODE_LCTRL: return static_cast<int>(Key::LeftCtrl);
    case SDL_SCANCODE_ESCAPE: return static_cast<int>(Key::Escape);
    case SDL_SCANCODE_F1: return static_cast<int>(Key::F1);
    case SDL_SCANCODE_F2: return static_cast<int>(Key::F2);
    case SDL_SCANCODE_F3: return static_cast<int>(Key::F3);
    case SDL_SCANCODE_F12: return static_cast<int>(Key::F12);
    case SDL_SCANCODE_1: return static_cast<int>(Key::Num1);
    case SDL_SCANCODE_2: return static_cast<int>(Key::Num2);
    case SDL_SCANCODE_3: return static_cast<int>(Key::Num3);
    case SDL_SCANCODE_4: return static_cast<int>(Key::Num4);
    case SDL_SCANCODE_5: return static_cast<int>(Key::Num5);
    case SDL_SCANCODE_R: return static_cast<int>(Key::R);
    case SDL_SCANCODE_O: return static_cast<int>(Key::O);
    case SDL_SCANCODE_L: return static_cast<int>(Key::L);
    case SDL_SCANCODE_H: return static_cast<int>(Key::H);
    default: return -1;
  }
}

int button_index(uint8_t b) {
  switch (b) {
    case SDL_BUTTON_LEFT: return static_cast<int>(MouseButton::Left);
    case SDL_BUTTON_RIGHT: return static_cast<int>(MouseButton::Right);
    case SDL_BUTTON_MIDDLE: return static_cast<int>(MouseButton::Middle);
    default: return -1;
  }
}
}  // namespace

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
  if (desc.vulkan) flags |= SDL_WINDOW_VULKAN;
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

const char* const* Window::vulkan_instance_extensions(uint32_t* count) {
  Uint32 n = 0;
  const char* const* names = SDL_Vulkan_GetInstanceExtensions(&n);
  *count = names != nullptr ? n : 0;
  if (names == nullptr) std::fprintf(stderr, "[platform] SDL_Vulkan_GetInstanceExtensions failed: %s\n", SDL_GetError());
  return names;
}

bool Window::create_vulkan_surface(void* vk_instance, void* vk_surface_out) const {
  if (window_ == nullptr) return false;
  if (!SDL_Vulkan_CreateSurface(window_, static_cast<VkInstance>(vk_instance), nullptr,
                                static_cast<VkSurfaceKHR*>(vk_surface_out))) {
    std::fprintf(stderr, "[platform] SDL_Vulkan_CreateSurface failed: %s\n", SDL_GetError());
    return false;
  }
  return true;
}

void Window::set_size(uint32_t width, uint32_t height) {
  if (window_ != nullptr) SDL_SetWindowSize(window_, static_cast<int>(width), static_cast<int>(height));
}

void Window::set_relative_mouse(bool enabled) {
  if (window_ == nullptr || enabled == relative_mouse_) return;
  SDL_SetWindowRelativeMouseMode(window_, enabled);
  relative_mouse_ = enabled;
}

bool Window::pump_events() {
  ZoneScoped;
  bool keep_running = true;
  for (bool& p : input_.key_pressed) p = false;
  input_.mouse_dx = input_.mouse_dy = input_.wheel = 0.0f;
  SDL_Event event;
  while (SDL_PollEvent(&event)) {
    if (hook_) hook_(&event, hook_user_);
    switch (event.type) {
      case SDL_EVENT_KEY_DOWN:
      case SDL_EVENT_KEY_UP: {
        const int k = key_index(event.key.scancode);
        if (k >= 0) {
          const bool down = event.type == SDL_EVENT_KEY_DOWN;
          if (down && !event.key.repeat) input_.key_pressed[k] = true;
          input_.key_down[k] = down;
        }
        break;
      }
      case SDL_EVENT_MOUSE_BUTTON_DOWN:
      case SDL_EVENT_MOUSE_BUTTON_UP: {
        const int b = button_index(event.button.button);
        if (b >= 0) input_.mouse_down[b] = event.type == SDL_EVENT_MOUSE_BUTTON_DOWN;
        break;
      }
      case SDL_EVENT_MOUSE_MOTION:
        input_.mouse_dx += event.motion.xrel;
        input_.mouse_dy += event.motion.yrel;
        break;
      case SDL_EVENT_MOUSE_WHEEL:
        input_.wheel += event.wheel.y;
        break;
      case SDL_EVENT_WINDOW_FOCUS_LOST:
        input_ = {};  // don't keep keys "held" after alt-tab
        break;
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
