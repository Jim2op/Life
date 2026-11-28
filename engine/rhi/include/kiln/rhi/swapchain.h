#pragma once

#include <kiln/rhi/device.h>

#include <cstdint>

namespace kiln::rhi {

enum class SwapResult : uint8_t { Ok, OutOfDate, Error };

// Window swapchain. Images are created with COLOR_ATTACHMENT and, when supported, TRANSFER_SRC
// (screenshots). Each image has its own "render finished" semaphore so a semaphore is never
// reused while the presentation engine may still hold it.
class Swapchain {
 public:
  static constexpr uint32_t kMaxImages = 8;

  Swapchain() = default;
  ~Swapchain();
  Swapchain(const Swapchain&) = delete;
  Swapchain& operator=(const Swapchain&) = delete;

  bool init(Device& device, uint32_t width, uint32_t height, bool vsync);
  bool recreate(uint32_t width, uint32_t height);
  void shutdown();

  SwapResult acquire(VkSemaphore image_available, uint32_t& image_index);
  SwapResult present(uint32_t image_index);

  VkImage image(uint32_t i) const { return images_[i]; }
  VkImageView view(uint32_t i) const { return views_[i]; }
  VkSemaphore render_finished(uint32_t i) const { return render_finished_[i]; }
  uint32_t image_count() const { return count_; }
  VkFormat format() const { return format_; }
  VkExtent2D extent() const { return extent_; }
  bool can_copy_from() const { return transfer_src_; }

 private:
  bool build(uint32_t width, uint32_t height, VkSwapchainKHR old);
  void destroy_views();

  Device* device_ = nullptr;
  VkSwapchainKHR swapchain_ = VK_NULL_HANDLE;
  VkImage images_[kMaxImages] = {};
  VkImageView views_[kMaxImages] = {};
  VkSemaphore render_finished_[kMaxImages] = {};
  uint32_t count_ = 0;
  VkFormat format_ = VK_FORMAT_UNDEFINED;
  VkExtent2D extent_{0, 0};
  bool vsync_ = true;
  bool transfer_src_ = false;
};

// Per-frame-in-flight command buffer, fence and acquire semaphore.
class FrameRing {
 public:
  static constexpr uint32_t kFramesInFlight = 2;

  struct Frame {
    VkCommandPool pool = VK_NULL_HANDLE;
    VkCommandBuffer cmd = VK_NULL_HANDLE;
    VkFence fence = VK_NULL_HANDLE;
    VkSemaphore image_available = VK_NULL_HANDLE;
  };

  bool init(Device& device);
  void shutdown();

  // Waits for this frame slot's previous submission, then resets and begins its command buffer.
  Frame* begin();
  // Ends the command buffer and submits it: waits on image_available, signals `signal`.
  bool submit(Frame& frame, VkSemaphore signal);
  uint64_t frame_number() const { return frame_number_; }

 private:
  Device* device_ = nullptr;
  Frame frames_[kFramesInFlight];
  uint64_t frame_number_ = 0;
};

}  // namespace kiln::rhi
