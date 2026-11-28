#pragma once

#include <kiln/rhi/vulkan.h>

#include <atomic>
#include <cstdint>

struct VmaAllocator_T;

namespace kiln::rhi {

// Native window for surface creation. The RHI does not depend on SDL; the platform layer fills this.
struct NativeWindow {
  void* hwnd = nullptr;
  void* hinstance = nullptr;
};

struct DeviceDesc {
  const char* app_name = "Kiln";
  bool validation = true;              // request Khronos validation + sync validation if installed
  const NativeWindow* window = nullptr;  // nullptr = headless device (no surface, no swapchain)
};

// Optional hardware features detected at start-up (Phase 3 uses them; not enabled yet).
struct DeviceCaps {
  bool ray_query = false;
  bool acceleration_structure = false;
  bool mesh_shader = false;
  uint32_t api_version = 0;
  char device_name[256] = {};
  bool discrete_gpu = false;
};

// Owns the Vulkan instance, debug messenger, surface, physical/logical device, the single
// graphics+present queue, and the VMA allocator. Requires Vulkan 1.3 with dynamic rendering,
// synchronization2, descriptor indexing, buffer device address and timeline semaphores.
class Device {
 public:
  Device() = default;
  ~Device();
  Device(const Device&) = delete;
  Device& operator=(const Device&) = delete;

  bool init(const DeviceDesc& desc);
  void shutdown();

  VkInstance instance() const { return instance_; }
  VkPhysicalDevice physical() const { return physical_; }
  VkDevice device() const { return device_; }
  VkQueue queue() const { return queue_; }
  uint32_t queue_family() const { return queue_family_; }
  VkSurfaceKHR surface() const { return surface_; }
  VmaAllocator_T* allocator() const { return allocator_; }
  const DeviceCaps& caps() const { return caps_; }

  // True when the validation layer is loaded (it may be missing if the Vulkan SDK isn't installed).
  bool validation_active() const { return validation_active_; }
  // Validation errors reported so far (warnings are logged but not counted).
  uint32_t validation_errors() const { return validation_errors_.load(); }

  // Records `fn(cmd)` into a one-off command buffer, submits it and waits. For uploads/readbacks
  // at load time, never per frame.
  template <typename F>
  bool immediate(F&& fn) {
    VkCommandBuffer cmd = begin_immediate();
    if (cmd == VK_NULL_HANDLE) return false;
    fn(cmd);
    return end_immediate(cmd);
  }

 private:
  static VKAPI_ATTR VkBool32 VKAPI_CALL debug_callback(VkDebugUtilsMessageSeverityFlagBitsEXT severity,
                                                      VkDebugUtilsMessageTypeFlagsEXT types,
                                                      const VkDebugUtilsMessengerCallbackDataEXT* data, void* user);
  bool create_instance(const DeviceDesc& desc);
  bool create_surface(const NativeWindow& window);
  bool pick_physical_device();
  bool create_device();
  VkCommandBuffer begin_immediate();
  bool end_immediate(VkCommandBuffer cmd);

  VkInstance instance_ = VK_NULL_HANDLE;
  VkDebugUtilsMessengerEXT messenger_ = VK_NULL_HANDLE;
  VkSurfaceKHR surface_ = VK_NULL_HANDLE;
  VkPhysicalDevice physical_ = VK_NULL_HANDLE;
  VkDevice device_ = VK_NULL_HANDLE;
  VkQueue queue_ = VK_NULL_HANDLE;
  uint32_t queue_family_ = 0;
  VmaAllocator_T* allocator_ = nullptr;
  VkCommandPool immediate_pool_ = VK_NULL_HANDLE;
  VkFence immediate_fence_ = VK_NULL_HANDLE;
  DeviceCaps caps_;
  bool validation_active_ = false;
  bool debug_utils_ = false;
  std::atomic<uint32_t> validation_errors_{0};
};

}  // namespace kiln::rhi
