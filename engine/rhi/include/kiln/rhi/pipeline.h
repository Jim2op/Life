#pragma once

// Shader modules, graphics/compute pipelines and the on-disk pipeline cache.
//
// Every pipeline uses the bindless pipeline layout (BindlessHeap::layout(): set 0 + 128 bytes of
// push constants). Rendering is dynamic (no render passes); viewport and scissor are dynamic state.
// SPIR-V comes from the DXC build step (cmake/KilnShaders.cmake), written to <build>/shaders.

#include <kiln/core/array.h>
#include <kiln/rhi/device.h>

#include <cstddef>
#include <cstdint>

namespace kiln::rhi {

// Loads a .spv file. Fails (and logs) if missing or not valid SPIR-V (magic number, size).
bool load_spirv(const char* path, core::Array<uint32_t>& out);

struct ShaderBytes {
  const uint32_t* words = nullptr;
  size_t count = 0;  // in 32-bit words
};
inline ShaderBytes shader_bytes(const core::Array<uint32_t>& a) { return {a.data(), a.size()}; }

enum class BlendMode : uint8_t { Opaque, Alpha, Additive };

struct GraphicsPipelineDesc {
  ShaderBytes vs, ps;
  VkFormat color_format = VK_FORMAT_UNDEFINED;  // one color target (more later: G-buffer, M9)
  VkFormat depth_format = VK_FORMAT_UNDEFINED;
  VkPrimitiveTopology topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
  VkCullModeFlags cull = VK_CULL_MODE_BACK_BIT;
  VkFrontFace front_face = VK_FRONT_FACE_COUNTER_CLOCKWISE;
  bool depth_test = false;
  bool depth_write = false;
  VkCompareOp depth_compare = VK_COMPARE_OP_GREATER;  // reverse Z (camera.h)
  BlendMode blend = BlendMode::Opaque;
  const char* name = nullptr;  // debug name (RenderDoc, validation messages)
};

// VkPipelineCache persisted to a file. A cache written by another driver/GPU is ignored (the
// header's vendor, device and cache UUID must match), so a stale file never causes a failure.
class PipelineCache {
 public:
  PipelineCache() = default;
  ~PipelineCache() { shutdown(); }
  PipelineCache(const PipelineCache&) = delete;
  PipelineCache& operator=(const PipelineCache&) = delete;

  bool init(Device& device, const char* path);  // path may be nullptr (memory only)
  bool save() const;                              // writes atomically; no-op without a path
  void shutdown();

  VkPipelineCache handle() const { return cache_; }
  bool loaded_from_disk() const { return loaded_; }

 private:
  Device* device_ = nullptr;
  VkPipelineCache cache_ = VK_NULL_HANDLE;
  char path_[512] = {};
  bool loaded_ = false;
};

// Returns VK_NULL_HANDLE (and logs) on failure.
VkPipeline create_graphics_pipeline(Device& device, VkPipelineLayout layout, const GraphicsPipelineDesc& desc,
                                    VkPipelineCache cache = VK_NULL_HANDLE);
VkPipeline create_compute_pipeline(Device& device, VkPipelineLayout layout, ShaderBytes cs,
                                   VkPipelineCache cache = VK_NULL_HANDLE, const char* name = nullptr);
void destroy_pipeline(Device& device, VkPipeline& pipeline);

// Debug names for any Vulkan object (no-op without VK_EXT_debug_utils).
void set_debug_name(Device& device, VkObjectType type, uint64_t handle, const char* name);

}  // namespace kiln::rhi
