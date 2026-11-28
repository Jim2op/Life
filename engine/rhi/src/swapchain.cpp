#include <kiln/core/assert.h>
#include <kiln/rhi/swapchain.h>

#include <tracy/Tracy.hpp>

namespace kiln::rhi {

Swapchain::~Swapchain() { shutdown(); }

bool Swapchain::init(Device& device, uint32_t width, uint32_t height, bool vsync) {
  KILN_ASSERT(device.surface() != VK_NULL_HANDLE);
  device_ = &device;
  vsync_ = vsync;
  VkSemaphoreCreateInfo info{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
  for (VkSemaphore& s : render_finished_) KILN_VK_TRY(vkCreateSemaphore(device.device(), &info, nullptr, &s), false);
  return build(width, height, VK_NULL_HANDLE);
}

bool Swapchain::recreate(uint32_t width, uint32_t height) {
  ZoneScoped;
  vkDeviceWaitIdle(device_->device());
  destroy_views();
  const VkSwapchainKHR old = swapchain_;
  const bool ok = build(width, height, old);
  vkDestroySwapchainKHR(device_->device(), old, nullptr);
  return ok;
}

bool Swapchain::build(uint32_t width, uint32_t height, VkSwapchainKHR old) {
  VkPhysicalDevice pd = device_->physical();
  VkSurfaceKHR surface = device_->surface();

  VkSurfaceCapabilitiesKHR caps;
  KILN_VK_TRY(vkGetPhysicalDeviceSurfaceCapabilitiesKHR(pd, surface, &caps), false);

  uint32_t format_count = 0;
  vkGetPhysicalDeviceSurfaceFormatsKHR(pd, surface, &format_count, nullptr);
  VkSurfaceFormatKHR formats[64];
  if (format_count > 64) format_count = 64;
  vkGetPhysicalDeviceSurfaceFormatsKHR(pd, surface, &format_count, formats);
  VkSurfaceFormatKHR chosen = formats[0];
  for (uint32_t i = 0; i < format_count; ++i) {
    if (formats[i].format == VK_FORMAT_B8G8R8A8_SRGB && formats[i].colorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR) {
      chosen = formats[i];
      break;
    }
  }

  uint32_t mode_count = 0;
  vkGetPhysicalDeviceSurfacePresentModesKHR(pd, surface, &mode_count, nullptr);
  VkPresentModeKHR modes[16];
  if (mode_count > 16) mode_count = 16;
  vkGetPhysicalDeviceSurfacePresentModesKHR(pd, surface, &mode_count, modes);
  VkPresentModeKHR mode = VK_PRESENT_MODE_FIFO_KHR;  // always available; vsync
  if (!vsync_) {
    for (uint32_t i = 0; i < mode_count; ++i) {
      if (modes[i] == VK_PRESENT_MODE_MAILBOX_KHR) mode = modes[i];
    }
    if (mode == VK_PRESENT_MODE_FIFO_KHR) {
      for (uint32_t i = 0; i < mode_count; ++i) {
        if (modes[i] == VK_PRESENT_MODE_IMMEDIATE_KHR) mode = modes[i];
      }
    }
  }

  VkExtent2D extent = caps.currentExtent;
  if (extent.width == UINT32_MAX) {
    extent.width = width < caps.minImageExtent.width ? caps.minImageExtent.width
                   : width > caps.maxImageExtent.width ? caps.maxImageExtent.width : width;
    extent.height = height < caps.minImageExtent.height ? caps.minImageExtent.height
                    : height > caps.maxImageExtent.height ? caps.maxImageExtent.height : height;
  }
  if (extent.width == 0 || extent.height == 0) {  // minimized: keep the old swapchain, render nothing
    extent_ = {0, 0};
    swapchain_ = old;
    return true;
  }

  uint32_t image_count = caps.minImageCount + 1;
  if (caps.maxImageCount != 0 && image_count > caps.maxImageCount) image_count = caps.maxImageCount;
  if (image_count > kMaxImages) image_count = kMaxImages;

  transfer_src_ = (caps.supportedUsageFlags & VK_IMAGE_USAGE_TRANSFER_SRC_BIT) != 0;
  VkSwapchainCreateInfoKHR info{VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR};
  info.surface = surface;
  info.minImageCount = image_count;
  info.imageFormat = chosen.format;
  info.imageColorSpace = chosen.colorSpace;
  info.imageExtent = extent;
  info.imageArrayLayers = 1;
  info.imageUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | (transfer_src_ ? VK_IMAGE_USAGE_TRANSFER_SRC_BIT : 0u);
  info.imageSharingMode = VK_SHARING_MODE_EXCLUSIVE;
  info.preTransform = caps.currentTransform;
  info.compositeAlpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
  info.presentMode = mode;
  info.clipped = VK_TRUE;
  info.oldSwapchain = old;
  KILN_VK_TRY(vkCreateSwapchainKHR(device_->device(), &info, nullptr, &swapchain_), false);

  count_ = 0;
  vkGetSwapchainImagesKHR(device_->device(), swapchain_, &count_, nullptr);
  if (count_ > kMaxImages) count_ = kMaxImages;
  vkGetSwapchainImagesKHR(device_->device(), swapchain_, &count_, images_);
  for (uint32_t i = 0; i < count_; ++i) {
    VkImageViewCreateInfo view{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
    view.image = images_[i];
    view.viewType = VK_IMAGE_VIEW_TYPE_2D;
    view.format = chosen.format;
    view.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    KILN_VK_TRY(vkCreateImageView(device_->device(), &view, nullptr, &views_[i]), false);
  }
  format_ = chosen.format;
  extent_ = extent;
  KILN_LOG_INFO("rhi", "swapchain %ux%u, %u images, %s", extent.width, extent.height, count_,
                mode == VK_PRESENT_MODE_FIFO_KHR ? "vsync" : (mode == VK_PRESENT_MODE_MAILBOX_KHR ? "mailbox" : "immediate"));
  return true;
}

SwapResult Swapchain::acquire(VkSemaphore image_available, uint32_t& image_index) {
  ZoneScoped;
  if (extent_.width == 0) return SwapResult::OutOfDate;
  const VkResult r = vkAcquireNextImageKHR(device_->device(), swapchain_, UINT64_MAX, image_available, VK_NULL_HANDLE,
                                           &image_index);
  if (r == VK_SUCCESS || r == VK_SUBOPTIMAL_KHR) return SwapResult::Ok;
  if (r == VK_ERROR_OUT_OF_DATE_KHR) return SwapResult::OutOfDate;
  KILN_LOG_ERROR("rhi", "vkAcquireNextImageKHR: %s", vk_result_name(r));
  return SwapResult::Error;
}

SwapResult Swapchain::present(uint32_t image_index) {
  ZoneScoped;
  VkPresentInfoKHR info{VK_STRUCTURE_TYPE_PRESENT_INFO_KHR};
  info.waitSemaphoreCount = 1;
  info.pWaitSemaphores = &render_finished_[image_index];
  info.swapchainCount = 1;
  info.pSwapchains = &swapchain_;
  info.pImageIndices = &image_index;
  const VkResult r = vkQueuePresentKHR(device_->queue(), &info);
  if (r == VK_SUCCESS) return SwapResult::Ok;
  if (r == VK_SUBOPTIMAL_KHR || r == VK_ERROR_OUT_OF_DATE_KHR) return SwapResult::OutOfDate;
  KILN_LOG_ERROR("rhi", "vkQueuePresentKHR: %s", vk_result_name(r));
  return SwapResult::Error;
}

void Swapchain::destroy_views() {
  for (uint32_t i = 0; i < count_; ++i) {
    if (views_[i] != VK_NULL_HANDLE) vkDestroyImageView(device_->device(), views_[i], nullptr);
    views_[i] = VK_NULL_HANDLE;
  }
}

void Swapchain::shutdown() {
  if (device_ == nullptr) return;
  vkDeviceWaitIdle(device_->device());
  destroy_views();
  if (swapchain_ != VK_NULL_HANDLE) vkDestroySwapchainKHR(device_->device(), swapchain_, nullptr);
  for (VkSemaphore& s : render_finished_) {
    if (s != VK_NULL_HANDLE) vkDestroySemaphore(device_->device(), s, nullptr);
    s = VK_NULL_HANDLE;
  }
  swapchain_ = VK_NULL_HANDLE;
  count_ = 0;
  device_ = nullptr;
}

// ---- FrameRing --------------------------------------------------------------------------------

bool FrameRing::init(Device& device) {
  device_ = &device;
  for (Frame& f : frames_) {
    VkCommandPoolCreateInfo pool{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
    pool.flags = VK_COMMAND_POOL_CREATE_TRANSIENT_BIT;
    pool.queueFamilyIndex = device.queue_family();
    KILN_VK_TRY(vkCreateCommandPool(device.device(), &pool, nullptr, &f.pool), false);
    VkCommandBufferAllocateInfo alloc{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
    alloc.commandPool = f.pool;
    alloc.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    alloc.commandBufferCount = 1;
    KILN_VK_TRY(vkAllocateCommandBuffers(device.device(), &alloc, &f.cmd), false);
    VkFenceCreateInfo fence{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
    fence.flags = VK_FENCE_CREATE_SIGNALED_BIT;
    KILN_VK_TRY(vkCreateFence(device.device(), &fence, nullptr, &f.fence), false);
    VkSemaphoreCreateInfo sem{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
    KILN_VK_TRY(vkCreateSemaphore(device.device(), &sem, nullptr, &f.image_available), false);
  }
  return true;
}

void FrameRing::shutdown() {
  if (device_ == nullptr) return;
  vkDeviceWaitIdle(device_->device());
  for (Frame& f : frames_) {
    if (f.image_available != VK_NULL_HANDLE) vkDestroySemaphore(device_->device(), f.image_available, nullptr);
    if (f.fence != VK_NULL_HANDLE) vkDestroyFence(device_->device(), f.fence, nullptr);
    if (f.pool != VK_NULL_HANDLE) vkDestroyCommandPool(device_->device(), f.pool, nullptr);
    f = {};
  }
  device_ = nullptr;
}

FrameRing::Frame* FrameRing::begin() {
  ZoneScoped;
  Frame& f = frames_[frame_number_ % kFramesInFlight];
  KILN_VK_TRY(vkWaitForFences(device_->device(), 1, &f.fence, VK_TRUE, UINT64_MAX), nullptr);
  KILN_VK_TRY(vkResetCommandPool(device_->device(), f.pool, 0), nullptr);
  VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
  begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
  KILN_VK_TRY(vkBeginCommandBuffer(f.cmd, &begin), nullptr);
  return &f;
}

bool FrameRing::submit(Frame& f, VkSemaphore signal) {
  ZoneScoped;
  KILN_VK_TRY(vkEndCommandBuffer(f.cmd), false);
  // Reset the fence only now: if acquire failed earlier this frame, the fence stays signalled.
  KILN_VK_TRY(vkResetFences(device_->device(), 1, &f.fence), false);

  VkSemaphoreSubmitInfo wait{VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO};
  wait.semaphore = f.image_available;
  wait.stageMask = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT;
  VkSemaphoreSubmitInfo sig{VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO};
  sig.semaphore = signal;
  sig.stageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
  VkCommandBufferSubmitInfo cmd{VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO};
  cmd.commandBuffer = f.cmd;
  VkSubmitInfo2 submit{VK_STRUCTURE_TYPE_SUBMIT_INFO_2};
  submit.waitSemaphoreInfoCount = 1;
  submit.pWaitSemaphoreInfos = &wait;
  submit.commandBufferInfoCount = 1;
  submit.pCommandBufferInfos = &cmd;
  submit.signalSemaphoreInfoCount = 1;
  submit.pSignalSemaphoreInfos = &sig;
  KILN_VK_TRY(vkQueueSubmit2(device_->queue(), 1, &submit, f.fence), false);
  ++frame_number_;
  return true;
}

}  // namespace kiln::rhi
