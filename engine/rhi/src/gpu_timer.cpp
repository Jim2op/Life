#include <kiln/rhi/device.h>
#include <kiln/rhi/gpu_timer.h>

namespace kiln::rhi {

bool GpuTimer::init(Device& device) {
  device_ = &device;
  VkPhysicalDeviceProperties props;
  vkGetPhysicalDeviceProperties(device.physical(), &props);
  uint32_t family_count = 0;
  vkGetPhysicalDeviceQueueFamilyProperties(device.physical(), &family_count, nullptr);
  VkQueueFamilyProperties families[32];
  if (family_count > 32) family_count = 32;
  vkGetPhysicalDeviceQueueFamilyProperties(device.physical(), &family_count, families);
  const uint32_t bits = device.queue_family() < family_count ? families[device.queue_family()].timestampValidBits : 0;
  if (bits == 0 || props.limits.timestampPeriod <= 0.0f) return false;
  period_ns_ = static_cast<double>(props.limits.timestampPeriod);
  mask_ = bits >= 64 ? ~uint64_t{0} : (uint64_t{1} << bits) - 1;
  VkQueryPoolCreateInfo info{VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO};
  info.queryType = VK_QUERY_TYPE_TIMESTAMP;
  info.queryCount = kSlots * 2;
  if (vkCreateQueryPool(device.device(), &info, nullptr, &pool_) != VK_SUCCESS) {
    pool_ = VK_NULL_HANDLE;
    return false;
  }
  return true;
}

void GpuTimer::shutdown() {
  if (pool_ != VK_NULL_HANDLE) vkDestroyQueryPool(device_->device(), pool_, nullptr);
  pool_ = VK_NULL_HANDLE;
}

void GpuTimer::begin(VkCommandBuffer cmd, uint64_t frame) {
  if (pool_ == VK_NULL_HANDLE) return;
  const uint32_t slot = static_cast<uint32_t>(frame % kSlots);
  vkCmdResetQueryPool(cmd, pool_, slot * 2, 2);
  vkCmdWriteTimestamp(cmd, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, pool_, slot * 2);
}

void GpuTimer::end(VkCommandBuffer cmd, uint64_t frame) {
  if (pool_ == VK_NULL_HANDLE) return;
  const uint32_t slot = static_cast<uint32_t>(frame % kSlots);
  vkCmdWriteTimestamp(cmd, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, pool_, slot * 2 + 1);
  written_[slot] = true;
}

bool GpuTimer::read(uint64_t frame, double& ms) const {
  if (pool_ == VK_NULL_HANDLE) return false;
  const uint32_t slot = static_cast<uint32_t>(frame % kSlots);
  if (!written_[slot]) return false;
  uint64_t t[2] = {0, 0};
  if (vkGetQueryPoolResults(device_->device(), pool_, slot * 2, 2, sizeof(t), t, sizeof(uint64_t), VK_QUERY_RESULT_64_BIT) !=
      VK_SUCCESS)
    return false;  // VK_NOT_READY: still in flight
  ms = static_cast<double>((t[1] - t[0]) & mask_) * period_ns_ * 1e-6;
  return true;
}

}  // namespace kiln::rhi
