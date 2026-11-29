#pragma once

// Sandbox test scenes (`--scene NAME`):
//   clear      just the clear colour (M2 swapchain / validation test)
//   triangle   the first triangle (M2)
//   pbr        metal/rough sphere grid, a textured ground plane through the bindless heap, and the
//              cooked test mesh if one was given with --mesh (M2 "mesh with basic PBR")
//   character  the active-ragdoll character demo (character_demo.h)
//   body       the cooked MakeHuman body + skin, streamed through AssetManager/GpuAssets (M3)
//   creator    the character pipeline: DNA -> shaped body + fitted skeleton -> GPU skinning (creator_preview.h)

#include "character_demo.h"
#include "creator_preview.h"

#include <kiln/render/camera.h>
#include <kiln/render/gpu_assets.h>
#include <kiln/rhi/bindless.h>
#include <kiln/rhi/buffer.h>
#include <kiln/rhi/image.h>
#include <kiln/rhi/pipeline.h>

#include <string_view>

namespace kiln::sandbox {

enum class SceneKind { Clear, Triangle, Pbr, Character, Body, Creator };
bool parse_scene(std::string_view name, SceneKind& out);

struct SceneInit {
  rhi::Device* device = nullptr;
  rhi::BindlessHeap* bindless = nullptr;
  VkPipelineCache cache = VK_NULL_HANDLE;
  VkFormat color_format = VK_FORMAT_UNDEFINED;
  VkFormat depth_format = VK_FORMAT_D32_SFLOAT;
  const char* shader_dir = nullptr;
  const char* mesh_path = nullptr;  // optional cooked .kmesh for the pbr scene
  CharacterDemo* character = nullptr;  // required for SceneKind::Character
  render::GpuAssets* gpu = nullptr;    // required for SceneKind::Body and Creator (skin texture)
  CreatorPreview* creator = nullptr;   // required for SceneKind::Creator
  asset::AssetId body_mesh, body_texture;
};

class Scene {
 public:
  static constexpr uint32_t kMaxDraws = 32;
  static constexpr uint32_t kSlots = 2;  // per-frame dynamic instance copies (frames in flight)

  bool init(const SceneInit& init, SceneKind kind);
  void shutdown();
  SceneKind kind() const { return kind_; }
  bool needs_depth() const {
    return kind_ == SceneKind::Pbr || kind_ == SceneKind::Character || kind_ == SceneKind::Body || kind_ == SceneKind::Creator;
  }
  // Writes this frame's moving instances (the character's body parts) into slot `slot`.
  void update(uint32_t slot);
  // Records the scene's draws inside an already begun rendering scope.
  void draw(VkCommandBuffer cmd, VkExtent2D extent, const render::Camera& camera) const;
  // Default view for this scene when the camera preset is "default".
  void frame_camera(render::Camera& camera) const;

 private:
  struct Draw {
    uint32_t first_index, index_count, vertex_offset_bytes, first_instance, instance_count;
    bool dynamic;  // instances come from the per-frame buffer
  };
  bool load_shader_pair(const char* name, rhi::ShaderBytes* vs, rhi::ShaderBytes* ps);
  bool build_meshes(const SceneInit& init);

  rhi::Device* device_ = nullptr;
  rhi::BindlessHeap* bindless_ = nullptr;
  CharacterDemo* character_ = nullptr;
  CreatorPreview* creator_ = nullptr;
  render::GpuAssets* gpu_ = nullptr;
  asset::AssetId body_mesh_, body_texture_;
  const char* shader_dir_ = ".";
  SceneKind kind_ = SceneKind::Clear;
  VkPipeline pipeline_ = VK_NULL_HANDLE;
  core::Array<uint32_t> vs_code_, ps_code_;
  rhi::Buffer vertices_, indices_, instances_, dynamic_;
  rhi::Image checker_;
  rhi::BindlessIndex checker_index_ = rhi::kInvalidBindless;
  Draw draws_[kMaxDraws] = {};
  uint32_t draw_count_ = 0;
  uint32_t dynamic_count_ = 0;  // instances per slot
  uint32_t slot_ = 0;
};

}  // namespace kiln::sandbox
