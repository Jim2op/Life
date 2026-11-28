#pragma once

// GPU side of asset streaming (sub-plan 01, M3). Registers mesh and texture loaders with the
// AssetManager; the manager reads files in the background and calls the loaders inside its
// per-frame time budget.
//  - Meshes: validated and decoded (positions, normals, UVs) into the shader vertex layout on a
//    job-system worker, then uploaded.
//  - Textures: the KTX2/Basis bytes are copied and transcoded on a job-system worker (BC7 on GPUs
//    with BC support, RGBA8 otherwise); update() uploads finished transcodes with their full mip
//    chain and publishes a bindless index. Transcoding never runs on the frame thread.
//  - Uploads are asynchronous: each goes through its own staging buffer and command buffer with a
//    fence; the resource is published in a later update() once the GPU copy has finished, so the
//    frame thread never waits for the GPU (a blocking upload waited behind the frames in flight).
//  - Hot reload replaces resources in place; the old ones are destroyed only after the frames
//    that might still use them have finished (BindlessHeap::kRetireFrames).
// Client-only (needs the GPU).

#include <kiln/asset/manager.h>
#include <kiln/core/jobs.h>
#include <kiln/math/math.h>
#include <kiln/rhi/bindless.h>
#include <kiln/rhi/buffer.h>
#include <kiln/rhi/image.h>

#include <cstdint>

namespace kiln::render {

// Matches shaders/mesh.hlsli `Vertex` (scalar layout).
struct GpuVertex {
  float position[3];
  float normal[3];
  float uv[2];
};
static_assert(sizeof(GpuVertex) == 32);

struct GpuMesh {
  rhi::Buffer vertices;  // GpuVertex[], storage + device address
  rhi::Buffer indices;   // uint32
  uint32_t index_count = 0;
  math::Vec3 aabb_min{0, 0, 0}, aabb_max{0, 0, 0};
  uint32_t version = 0;  // increments on every (re)load
};

struct GpuAssetStats {
  uint32_t meshes = 0, textures = 0;
  uint32_t texture_reloads = 0;
  uint32_t transcodes_pending = 0;
  double last_mesh_load_ms = 0, last_texture_upload_ms = 0;  // frame-thread cost of starting the upload
  uint32_t uploads_pending = 0;
};

class GpuAssets {
 public:
  GpuAssets();
  ~GpuAssets();
  GpuAssets(const GpuAssets&) = delete;
  GpuAssets& operator=(const GpuAssets&) = delete;

  bool init(rhi::Device& device, rhi::BindlessHeap& bindless, asset::AssetManager& manager, core::JobSystem& jobs);
  // Shut the AssetManager down first (it calls the unload hooks), then this.
  void shutdown();

  // Once per frame (after AssetManager::update): uploads finished transcodes, destroys retired
  // resources whose frames are done.
  void update(uint64_t frame_number);

  const GpuMesh* mesh(asset::AssetId id) const;            // nullptr until loaded
  rhi::BindlessIndex texture(asset::AssetId id) const;     // kInvalidBindless until loaded
  uint32_t texture_version(asset::AssetId id) const;       // 0 until loaded; +1 per reload
  GpuAssetStats stats() const;

 private:
  struct MeshEntry;
  struct TextureEntry;
  struct Transcode;
  struct Retired;
  struct Upload;
  struct MeshDecode;

  static bool on_load(asset::AssetId id, asset::AssetType type, const core::Blob& file, void* user);
  static void on_unload(asset::AssetId id, asset::AssetType type, void* user);
  bool load_mesh(asset::AssetId id, const core::Blob& file);
  void finish_mesh(MeshDecode& d);
  void wait_mesh_decodes(asset::AssetId id);  // the manager frees a blob after on_load/on_unload
  bool start_texture(asset::AssetId id, const core::Blob& file);
  void finish_texture(Transcode& t);
  Upload* begin_upload(size_t staging_bytes);
  bool submit_upload(Upload* u);
  void publish(Upload& u);
  void retire_buffer(rhi::Buffer& b);
  void retire_image(rhi::Image& img, rhi::BindlessIndex index);

  rhi::Device* device_ = nullptr;
  rhi::BindlessHeap* bindless_ = nullptr;
  core::JobSystem* jobs_ = nullptr;
  VkCommandPool upload_pool_ = VK_NULL_HANDLE;
  core::Array<Upload*>* uploads_ = nullptr;
  core::Array<MeshEntry>* meshes_ = nullptr;
  core::Array<TextureEntry>* textures_ = nullptr;
  core::Array<Transcode*>* transcodes_ = nullptr;
  core::Array<MeshDecode*>* mesh_decodes_ = nullptr;
  core::Array<Retired>* retired_ = nullptr;
  uint64_t frame_ = 0;
  GpuAssetStats stats_;
};

}  // namespace kiln::render
