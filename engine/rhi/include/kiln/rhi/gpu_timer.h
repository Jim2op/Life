#pragma once

// GPU frame timing with timestamp queries (sub-plan 01 M9: the face close-up GPU budget). One
// begin/end pair per frame in flight; results are read back a few frames later without stalling.
// Plain Vulkan 1.0 queries: works on every desktop and mobile driver that reports timestamp support.

#include <kiln/rhi/vulkan.h>

#include <cstdint>

namespace kiln::rhi {

class Device;

class GpuTimer {
 public:
  static constexpr uint32_t kSlots = 4;  // more than the frames in flight, so a slot is done when reused

  // False (and the timer stays inert) if the graphics queue has no timestamp support.
  bool init(Device& device);
  void shutdown();
  bool valid() const { return pool_ != VK_NULL_HANDLE; }

  // Brackets the GPU work of frame `frame` in `cmd` (outside render passes).
  void begin(VkCommandBuffer cmd, uint64_t frame);
  void end(VkCommandBuffer cmd, uint64_t frame);
  // The GPU time of an earlier frame (`frame` - kSlots + 1 or older that used the same slot), in
  // milliseconds; false if that slot has no finished result yet. Call before begin() for `frame`.
  bool read(uint64_t frame, double& ms) const;

 private:
  Device* device_ = nullptr;
  VkQueryPool pool_ = VK_NULL_HANDLE;
  double period_ns_ = 1.0;
  uint64_t mask_ = ~uint64_t{0};
  bool written_[kSlots] = {};
};

}  // namespace kiln::rhi
