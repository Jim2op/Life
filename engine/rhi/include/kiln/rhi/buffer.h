#pragma once

#include <kiln/rhi/device.h>

#include <cstddef>

struct VmaAllocation_T;

namespace kiln::rhi {

enum class MemoryUsage : uint8_t {
  GpuOnly,     // device-local; fill through a staging copy
  Upload,      // host-visible, persistently mapped, CPU writes sequentially
  Readback,    // host-visible, cached, persistently mapped, CPU reads
};

struct Buffer {
  VkBuffer buffer = VK_NULL_HANDLE;
  VmaAllocation_T* allocation = nullptr;
  void* mapped = nullptr;  // non-null for Upload/Readback
  size_t size = 0;
  VkDeviceAddress address = 0;  // set when usage includes SHADER_DEVICE_ADDRESS
};

bool create_buffer(Device& device, size_t size, VkBufferUsageFlags usage, MemoryUsage memory, Buffer& out);
void destroy_buffer(Device& device, Buffer& buffer);

// Makes CPU writes visible to the GPU / GPU writes visible to the CPU for non-coherent memory.
void flush_buffer(Device& device, const Buffer& buffer);
void invalidate_buffer(Device& device, const Buffer& buffer);

}  // namespace kiln::rhi
