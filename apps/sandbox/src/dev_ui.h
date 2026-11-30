#pragma once

// Developer UI (Dear ImGui, sub-plan 01 §1 "Debug/dev UI"). ImGui core + its SDL3 input backend;
// drawing goes through the engine's own bindless pipeline (shaders/ui.*.hlsl: vertices pulled by
// buffer device address, textures as bindless indices), so it needs no extra Vulkan loader or
// descriptor pools and runs wherever the engine runs. Dev builds and tools only.

#include <kiln/core/array.h>
#include <kiln/platform/window.h>
#include <kiln/rhi/bindless.h>
#include <kiln/rhi/buffer.h>
#include <kiln/rhi/image.h>
#include <kiln/rhi/uploader.h>

#include <cstdint>

namespace kiln::sandbox {

class DevUi {
 public:
  static constexpr uint32_t kSlots = 3;  // per-frame geometry copies (frames in flight)

  bool init(platform::Window& window, rhi::Device& device, rhi::BindlessHeap& bindless, VkFormat color_format,
            VkFormat depth_format, const char* shader_dir, VkPipelineCache cache);
  void shutdown();

  void begin_frame();             // starts the ImGui frame (call before building windows)
  void end_frame(uint64_t frame);  // finishes it: texture requests, geometry into this frame's buffers
  // Records the draws (inside the scene's rendering scope, after the scene).
  void draw(VkCommandBuffer cmd, VkExtent2D extent, uint64_t frame) const;

  bool wants_mouse() const;
  bool wants_keyboard() const;

 private:
  void update_textures();
  rhi::Device* device_ = nullptr;
  rhi::BindlessHeap* bindless_ = nullptr;
  platform::Window* window_ = nullptr;
  rhi::Uploader uploader_;
  core::Array<uint32_t> vs_code_, ps_code_;
  VkPipeline pipeline_ = VK_NULL_HANDLE;
  rhi::Buffer vertices_[kSlots], indices_[kSlots];
  struct Draw {
    uint32_t index_offset, index_count, vertex_offset, texture;
    VkRect2D clip;
  };
  core::Array<Draw> draws_[kSlots];
  float display_[2] = {1, 1};
  bool ready_ = false;
};

}  // namespace kiln::sandbox
