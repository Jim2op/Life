#include "vma.h"

#include <kiln/rhi/buffer.h>

namespace kiln::rhi {

bool create_buffer(Device& device, size_t size, VkBufferUsageFlags usage, MemoryUsage memory, Buffer& out) {
  VkBufferCreateInfo info{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
  info.size = size;
  info.usage = usage;
  info.sharingMode = VK_SHARING_MODE_EXCLUSIVE;

  VmaAllocationCreateInfo alloc{};
  alloc.usage = VMA_MEMORY_USAGE_AUTO;
  switch (memory) {
    case MemoryUsage::GpuOnly: alloc.usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE; break;
    case MemoryUsage::Upload:
      alloc.flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT | VMA_ALLOCATION_CREATE_MAPPED_BIT;
      break;
    case MemoryUsage::Readback:
      alloc.flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_RANDOM_BIT | VMA_ALLOCATION_CREATE_MAPPED_BIT;
      break;
  }
  VmaAllocationInfo result{};
  KILN_VK_TRY(vmaCreateBuffer(device.allocator(), &info, &alloc, &out.buffer, &out.allocation, &result), false);
  out.mapped = result.pMappedData;
  out.size = size;
  if (usage & VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT) {
    VkBufferDeviceAddressInfo addr{VK_STRUCTURE_TYPE_BUFFER_DEVICE_ADDRESS_INFO};
    addr.buffer = out.buffer;
    out.address = vkGetBufferDeviceAddress(device.device(), &addr);
  }
  return true;
}

void destroy_buffer(Device& device, Buffer& buffer) {
  if (buffer.buffer != VK_NULL_HANDLE) vmaDestroyBuffer(device.allocator(), buffer.buffer, buffer.allocation);
  buffer = {};
}

void flush_buffer(Device& device, const Buffer& buffer) {
  vmaFlushAllocation(device.allocator(), buffer.allocation, 0, VK_WHOLE_SIZE);
}

void invalidate_buffer(Device& device, const Buffer& buffer) {
  vmaInvalidateAllocation(device.allocator(), buffer.allocation, 0, VK_WHOLE_SIZE);
}

}  // namespace kiln::rhi
