#pragma once

#include <kiln/rhi/device.h>

struct VmaAllocation_T;

namespace kiln::rhi {

struct Image {
  VkImage image = VK_NULL_HANDLE;
  VkImageView view = VK_NULL_HANDLE;
  VmaAllocation_T* allocation = nullptr;
  VkFormat format = VK_FORMAT_UNDEFINED;
  VkExtent2D extent{0, 0};
};

// Device-local 2D image with one mip and a matching view.
bool create_image_2d(Device& device, uint32_t width, uint32_t height, VkFormat format, VkImageUsageFlags usage,
                     Image& out);
void destroy_image(Device& device, Image& image);

}  // namespace kiln::rhi
