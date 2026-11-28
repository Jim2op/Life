#pragma once

#include <kiln/rhi/buffer.h>
#include <kiln/rhi/image.h>

#include <cstddef>

namespace kiln::rhi {

// Synchronous load-time uploads through one persistently mapped staging buffer. Large buffer
// uploads are split into chunks; the staging buffer is flushed (submit + wait) whenever it fills.
// Not for per-frame data: the async streaming manager (M3) handles background loads.
class Uploader {
 public:
  Uploader() = default;
  ~Uploader();
  Uploader(const Uploader&) = delete;
  Uploader& operator=(const Uploader&) = delete;

  bool init(Device& device, size_t staging_bytes = 64u << 20);
  void shutdown();

  // Copies `size` bytes into `dst` at `dst_offset`. dst needs TRANSFER_DST usage.
  bool upload_buffer(VkBuffer dst, size_t dst_offset, const void* data, size_t size);
  // Fills mip 0 of `image` (tightly packed rows) and leaves it in SHADER_READ_ONLY_OPTIMAL.
  // The whole image must fit in the staging buffer.
  bool upload_image(const Image& image, const void* pixels, size_t size);
  // Fills every mip level (any format, including block-compressed) from `level_data[i]` /
  // `level_size[i]` and leaves the image in SHADER_READ_ONLY_OPTIMAL. All levels together must fit
  // in the staging buffer.
  bool upload_image_mips(const Image& image, const void* const* level_data, const size_t* level_size);
  // Submits pending copies and waits. Results are visible to all later GPU work.
  bool flush();

  size_t staging_capacity() const { return staging_.size; }
  uint32_t flush_count() const { return flushes_; }

 private:
  bool ensure_recording();
  size_t reserve(size_t size, size_t align);

  Device* device_ = nullptr;
  Buffer staging_;
  size_t used_ = 0;
  VkCommandPool pool_ = VK_NULL_HANDLE;
  VkCommandBuffer cmd_ = VK_NULL_HANDLE;
  VkFence fence_ = VK_NULL_HANDLE;
  bool recording_ = false;
  uint32_t flushes_ = 0;
};

}  // namespace kiln::rhi
