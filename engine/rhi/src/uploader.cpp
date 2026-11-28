#include <kiln/core/allocator.h>
#include <kiln/core/assert.h>
#include <kiln/rhi/barrier.h>
#include <kiln/rhi/uploader.h>

#include <tracy/Tracy.hpp>

#include <cstring>

namespace kiln::rhi {

Uploader::~Uploader() { shutdown(); }

bool Uploader::init(Device& device, size_t staging_bytes) {
  device_ = &device;
  if (!create_buffer(device, staging_bytes, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, MemoryUsage::Upload, staging_)) return false;
  VkCommandPoolCreateInfo pool{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
  pool.flags = VK_COMMAND_POOL_CREATE_TRANSIENT_BIT;
  pool.queueFamilyIndex = device.queue_family();
  KILN_VK_TRY(vkCreateCommandPool(device.device(), &pool, nullptr, &pool_), false);
  VkCommandBufferAllocateInfo alloc{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
  alloc.commandPool = pool_;
  alloc.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
  alloc.commandBufferCount = 1;
  KILN_VK_TRY(vkAllocateCommandBuffers(device.device(), &alloc, &cmd_), false);
  VkFenceCreateInfo fence{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
  KILN_VK_TRY(vkCreateFence(device.device(), &fence, nullptr, &fence_), false);
  return true;
}

void Uploader::shutdown() {
  if (device_ == nullptr) return;
  if (recording_) flush();
  VkDevice d = device_->device();
  if (fence_ != VK_NULL_HANDLE) vkDestroyFence(d, fence_, nullptr);
  if (pool_ != VK_NULL_HANDLE) vkDestroyCommandPool(d, pool_, nullptr);
  destroy_buffer(*device_, staging_);
  fence_ = VK_NULL_HANDLE;
  pool_ = VK_NULL_HANDLE;
  cmd_ = VK_NULL_HANDLE;
  device_ = nullptr;
}

bool Uploader::ensure_recording() {
  if (recording_) return true;
  KILN_VK_TRY(vkResetCommandPool(device_->device(), pool_, 0), false);
  VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
  begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
  KILN_VK_TRY(vkBeginCommandBuffer(cmd_, &begin), false);
  recording_ = true;
  return true;
}

// Returns the staging offset for `size` bytes, flushing first if they don't fit. ~0 on failure.
size_t Uploader::reserve(size_t size, size_t align) {
  size_t offset = core::align_up(used_, align);
  if (offset + size > staging_.size) {
    if (!flush()) return ~size_t{0};
    offset = 0;
  }
  if (!ensure_recording()) return ~size_t{0};
  used_ = offset + size;
  return offset;
}

bool Uploader::upload_buffer(VkBuffer dst, size_t dst_offset, const void* data, size_t size) {
  ZoneScoped;
  const auto* bytes = static_cast<const unsigned char*>(data);
  while (size > 0) {
    // Use whatever room is left; a fresh staging buffer is used whole.
    size_t room = staging_.size - core::align_up(used_, 16);
    if (used_ != 0 && room < 64 * 1024 && room < size) room = 0;  // tiny tail: flush instead
    size_t chunk = size < staging_.size ? size : staging_.size;
    if (room != 0 && room < chunk) chunk = room;
    const size_t offset = reserve(chunk, 16);
    if (offset == ~size_t{0}) return false;
    std::memcpy(static_cast<unsigned char*>(staging_.mapped) + offset, bytes, chunk);
    const VkBufferCopy region{offset, dst_offset, chunk};
    vkCmdCopyBuffer(cmd_, staging_.buffer, dst, 1, &region);
    bytes += chunk;
    dst_offset += chunk;
    size -= chunk;
  }
  return true;
}

bool Uploader::upload_image(const Image& image, const void* pixels, size_t size) {
  ZoneScoped;
  KILN_ASSERT_MSG(size <= staging_.size, "image (%zu bytes) larger than the staging buffer", size);
  if (size > staging_.size) return false;
  const size_t offset = reserve(size, 16);
  if (offset == ~size_t{0}) return false;
  std::memcpy(static_cast<unsigned char*>(staging_.mapped) + offset, pixels, size);

  transition(cmd_, {image.image, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                    VK_PIPELINE_STAGE_2_NONE, VK_ACCESS_2_NONE, VK_PIPELINE_STAGE_2_COPY_BIT,
                    VK_ACCESS_2_TRANSFER_WRITE_BIT});
  VkBufferImageCopy region{};
  region.bufferOffset = offset;
  region.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
  region.imageExtent = {image.extent.width, image.extent.height, 1};
  vkCmdCopyBufferToImage(cmd_, staging_.buffer, image.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);
  transition(cmd_, {image.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                    VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT,
                    VK_ACCESS_2_SHADER_SAMPLED_READ_BIT | VK_ACCESS_2_TRANSFER_READ_BIT});
  return true;
}

bool Uploader::upload_image_mips(const Image& image, const void* const* level_data, const size_t* level_size) {
  ZoneScoped;
  size_t total = 0;
  for (uint32_t l = 0; l < image.mip_levels; ++l) total += core::align_up(level_size[l], 16);
  KILN_ASSERT_MSG(total <= staging_.size, "image (%zu bytes) larger than the staging buffer", total);
  if (total > staging_.size) return false;
  const size_t base = reserve(total, 16);
  if (base == ~size_t{0}) return false;
  VkBufferImageCopy regions[16]{};
  const uint32_t levels = image.mip_levels < 16 ? image.mip_levels : 16;
  size_t offset = base;
  for (uint32_t l = 0; l < levels; ++l) {
    std::memcpy(static_cast<unsigned char*>(staging_.mapped) + offset, level_data[l], level_size[l]);
    regions[l].bufferOffset = offset;
    regions[l].imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, l, 0, 1};
    const uint32_t w = image.extent.width >> l, h = image.extent.height >> l;
    regions[l].imageExtent = {w > 0 ? w : 1, h > 0 ? h : 1, 1};
    offset += core::align_up(level_size[l], 16);
  }
  transition(cmd_, {image.image, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                    VK_PIPELINE_STAGE_2_NONE, VK_ACCESS_2_NONE, VK_PIPELINE_STAGE_2_COPY_BIT,
                    VK_ACCESS_2_TRANSFER_WRITE_BIT});
  vkCmdCopyBufferToImage(cmd_, staging_.buffer, image.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, levels, regions);
  transition(cmd_, {image.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                    VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT,
                    VK_ACCESS_2_SHADER_SAMPLED_READ_BIT | VK_ACCESS_2_TRANSFER_READ_BIT});
  return true;
}

bool Uploader::flush() {
  if (!recording_) return true;
  ZoneScoped;
  // Make every copy visible to any later GPU work on this queue.
  VkMemoryBarrier2 mb{VK_STRUCTURE_TYPE_MEMORY_BARRIER_2};
  mb.srcStageMask = VK_PIPELINE_STAGE_2_COPY_BIT;
  mb.srcAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT;
  mb.dstStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
  mb.dstAccessMask = VK_ACCESS_2_MEMORY_READ_BIT;
  VkDependencyInfo dep{VK_STRUCTURE_TYPE_DEPENDENCY_INFO};
  dep.memoryBarrierCount = 1;
  dep.pMemoryBarriers = &mb;
  vkCmdPipelineBarrier2(cmd_, &dep);

  KILN_VK_TRY(vkEndCommandBuffer(cmd_), false);
  flush_buffer(*device_, staging_);
  VkCommandBufferSubmitInfo cmd{VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO};
  cmd.commandBuffer = cmd_;
  VkSubmitInfo2 submit{VK_STRUCTURE_TYPE_SUBMIT_INFO_2};
  submit.commandBufferInfoCount = 1;
  submit.pCommandBufferInfos = &cmd;
  KILN_VK_TRY(vkQueueSubmit2(device_->queue(), 1, &submit, fence_), false);
  KILN_VK_TRY(vkWaitForFences(device_->device(), 1, &fence_, VK_TRUE, UINT64_MAX), false);
  vkResetFences(device_->device(), 1, &fence_);
  recording_ = false;
  used_ = 0;
  ++flushes_;
  return true;
}

}  // namespace kiln::rhi
