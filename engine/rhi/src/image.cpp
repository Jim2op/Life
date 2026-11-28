#include "vma.h"

#include <kiln/rhi/image.h>

namespace kiln::rhi {

bool create_image_2d(Device& device, uint32_t width, uint32_t height, VkFormat format, VkImageUsageFlags usage,
                     Image& out, uint32_t mip_levels) {
  VkImageCreateInfo info{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
  info.imageType = VK_IMAGE_TYPE_2D;
  info.format = format;
  info.extent = {width, height, 1};
  info.mipLevels = mip_levels;
  info.arrayLayers = 1;
  info.samples = VK_SAMPLE_COUNT_1_BIT;
  info.tiling = VK_IMAGE_TILING_OPTIMAL;
  info.usage = usage;
  info.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
  VmaAllocationCreateInfo alloc{};
  alloc.usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE;
  KILN_VK_TRY(vmaCreateImage(device.allocator(), &info, &alloc, &out.image, &out.allocation, nullptr), false);

  const bool depth = format == VK_FORMAT_D32_SFLOAT || format == VK_FORMAT_D24_UNORM_S8_UINT ||
                     format == VK_FORMAT_D32_SFLOAT_S8_UINT || format == VK_FORMAT_D16_UNORM;
  VkImageViewCreateInfo view{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
  view.image = out.image;
  view.viewType = VK_IMAGE_VIEW_TYPE_2D;
  view.format = format;
  const VkImageAspectFlags aspect = depth ? VK_IMAGE_ASPECT_DEPTH_BIT : VK_IMAGE_ASPECT_COLOR_BIT;
  view.subresourceRange = {aspect, 0, mip_levels, 0, 1};
  KILN_VK_TRY(vkCreateImageView(device.device(), &view, nullptr, &out.view), false);
  out.format = format;
  out.extent = {width, height};
  out.mip_levels = mip_levels;
  return true;
}

void destroy_image(Device& device, Image& image) {
  if (image.view != VK_NULL_HANDLE) vkDestroyImageView(device.device(), image.view, nullptr);
  if (image.image != VK_NULL_HANDLE) vmaDestroyImage(device.allocator(), image.image, image.allocation);
  image = {};
}

}  // namespace kiln::rhi
