#include <kiln/asset/views.h>
#include <kiln/render/gpu_assets.h>
#include <kiln/rhi/barrier.h>

#include <ktx.h>
#include <tracy/Tracy.hpp>

#include <chrono>
#include <cstring>
#include <new>

namespace kiln::render {

using asset::AssetId;
using asset::AssetType;

struct GpuAssets::MeshEntry {
  AssetId id;
  GpuMesh mesh;
};

struct GpuAssets::TextureEntry {
  AssetId id;
  rhi::Image image;
  rhi::BindlessIndex index = rhi::kInvalidBindless;
  uint32_t version = 0;
};

// One texture being transcoded on a worker. Owns a copy of the KTX2 bytes (a hot reload may free
// the manager's blob while the job still runs).
struct GpuAssets::Transcode {
  AssetId id;
  asset::TextureKind kind = asset::TextureKind::Color;
  bool to_bc7 = true;
  core::Array<unsigned char> ktx2;
  ktxTexture2* texture = nullptr;
  bool ok = false;
  core::JobCounter counter;
  bool cancelled = false;  // unloaded while transcoding: drop the result

  static void run(void* data, uint32_t, uint32_t) {
    ZoneScopedN("TextureTranscode");
    auto* t = static_cast<Transcode*>(data);
    if (ktxTexture2_CreateFromMemory(t->ktx2.data(), t->ktx2.size(), KTX_TEXTURE_CREATE_LOAD_IMAGE_DATA_BIT, &t->texture) !=
        KTX_SUCCESS)
      return;
    if (ktxTexture2_NeedsTranscoding(t->texture) &&
        ktxTexture2_TranscodeBasis(t->texture, t->to_bc7 ? KTX_TTF_BC7_RGBA : KTX_TTF_RGBA32, 0) != KTX_SUCCESS)
      return;
    t->ok = true;
  }
};

// A mesh being validated and decoded on a worker. Reads the manager's blob in place: on_load (on
// hot reload) and on_unload wait for it before the manager frees that blob.
struct GpuAssets::MeshDecode {
  AssetId id;
  const unsigned char* data = nullptr;
  size_t size = 0;
  core::Array<GpuVertex> vertices;
  core::Array<uint32_t> indices;
  math::Vec3 aabb_min{0, 0, 0}, aabb_max{0, 0, 0};
  bool ok = false;
  bool cancelled = false;
  core::JobCounter counter;

  static void run(void* p, uint32_t, uint32_t) {
    ZoneScopedN("MeshDecode");
    auto* d = static_cast<MeshDecode*>(p);
    asset::MeshView view;
    // Bounds and references are validated; the content hash (tens of MB) is skipped: our cooker wrote it.
    if (!view.open(d->data, d->size, /*check_hash=*/false)) return;
    const uint32_t vc = view.vertex_count(), ic = view.index_count();
    const bool has_uv = !view.uvs().empty();
    d->vertices.resize(vc);
    for (uint32_t v = 0; v < vc; ++v) {
      const math::Vec3 pos = view.position(v), n = view.normal(v);
      const math::Vec2 uv = has_uv ? view.uv(v) : math::Vec2{0, 0};
      d->vertices[v] = {{pos.x, pos.y, pos.z}, {n.x, n.y, n.z}, {uv.x, uv.y}};
    }
    d->indices.resize(ic);
    for (uint32_t i = 0; i < ic; ++i) d->indices[i] = view.index(i);
    const asset::MeshHeader& h = view.header();
    d->aabb_min = {h.aabb_min[0], h.aabb_min[1], h.aabb_min[2]};
    d->aabb_max = {h.aabb_max[0], h.aabb_max[1], h.aabb_max[2]};
    d->ok = true;
  }
};

struct GpuAssets::Retired {
  rhi::Buffer buffer;
  rhi::Image image;
  uint64_t frame = 0;  // destroy once frame_ >= this
};

// A GPU copy in flight. Published (or dropped if its asset was unloaded meanwhile) when its fence
// signals.
struct GpuAssets::Upload {
  VkCommandBuffer cmd = VK_NULL_HANDLE;
  VkFence fence = VK_NULL_HANDLE;
  rhi::Buffer staging;
  AssetType type = AssetType::Unknown;
  AssetId id;
  GpuMesh mesh;      // AssetType::Mesh
  rhi::Image image;  // AssetType::Texture
  bool cancelled = false;
  bool submitted = false;
};

namespace {
template <typename T>
core::Array<T>* make_array() {
  return new (core::default_allocator().allocate(sizeof(core::Array<T>), alignof(core::Array<T>))) core::Array<T>();
}
template <typename T>
void free_array(core::Array<T>*& a) {
  if (a == nullptr) return;
  using A = core::Array<T>;
  a->~A();
  core::default_allocator().deallocate(a, sizeof(core::Array<T>));
  a = nullptr;
}
template <typename T>
void destroy_object(T* p) {
  p->~T();
  core::default_allocator().deallocate(p, sizeof(T));
}
double ms_since(std::chrono::steady_clock::time_point t0) {
  return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
}
size_t align16(size_t v) { return (v + 15) & ~size_t{15}; }
}  // namespace

GpuAssets::GpuAssets() = default;
GpuAssets::~GpuAssets() { shutdown(); }

bool GpuAssets::init(rhi::Device& device, rhi::BindlessHeap& bindless, asset::AssetManager& manager, core::JobSystem& jobs) {
  device_ = &device;
  bindless_ = &bindless;
  jobs_ = &jobs;
  meshes_ = make_array<MeshEntry>();
  textures_ = make_array<TextureEntry>();
  transcodes_ = make_array<Transcode*>();
  mesh_decodes_ = make_array<MeshDecode*>();
  retired_ = make_array<Retired>();
  uploads_ = make_array<Upload*>();
  VkCommandPoolCreateInfo pool{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
  pool.flags = VK_COMMAND_POOL_CREATE_TRANSIENT_BIT | VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
  pool.queueFamilyIndex = device.queue_family();
  KILN_VK_TRY(vkCreateCommandPool(device.device(), &pool, nullptr, &upload_pool_), false);
  asset::LoaderHooks hooks;
  hooks.on_load = &GpuAssets::on_load;
  hooks.on_unload = &GpuAssets::on_unload;
  hooks.user = this;
  manager.set_loader(AssetType::Mesh, hooks);
  manager.set_loader(AssetType::Texture, hooks);
  return true;
}

void GpuAssets::shutdown() {
  if (device_ == nullptr) return;
  vkDeviceWaitIdle(device_->device());
  for (Transcode* t : *transcodes_) {
    jobs_->wait(t->counter);
    if (t->texture != nullptr) ktxTexture_Destroy(ktxTexture(t->texture));
    destroy_object(t);
  }
  for (MeshDecode* d : *mesh_decodes_) {
    jobs_->wait(d->counter);
    destroy_object(d);
  }
  for (Upload* u : *uploads_) {
    rhi::destroy_buffer(*device_, u->staging);
    rhi::destroy_buffer(*device_, u->mesh.vertices);
    rhi::destroy_buffer(*device_, u->mesh.indices);
    rhi::destroy_image(*device_, u->image);
    vkDestroyFence(device_->device(), u->fence, nullptr);
    destroy_object(u);
  }
  for (MeshEntry& m : *meshes_) {
    rhi::destroy_buffer(*device_, m.mesh.vertices);
    rhi::destroy_buffer(*device_, m.mesh.indices);
  }
  for (TextureEntry& t : *textures_) {
    if (t.index != rhi::kInvalidBindless) bindless_->remove_sampled_image(t.index);
    rhi::destroy_image(*device_, t.image);
  }
  for (Retired& r : *retired_) {
    rhi::destroy_buffer(*device_, r.buffer);
    rhi::destroy_image(*device_, r.image);
  }
  free_array(meshes_);
  free_array(textures_);
  free_array(transcodes_);
  free_array(mesh_decodes_);
  free_array(retired_);
  free_array(uploads_);
  vkDestroyCommandPool(device_->device(), upload_pool_, nullptr);
  upload_pool_ = VK_NULL_HANDLE;
  device_ = nullptr;
}

bool GpuAssets::on_load(AssetId id, AssetType type, const core::Blob& file, void* user) {
  auto* self = static_cast<GpuAssets*>(user);
  if (self->device_ == nullptr) return false;
  return type == AssetType::Mesh ? self->load_mesh(id, file) : self->start_texture(id, file);
}

void GpuAssets::on_unload(AssetId id, AssetType type, void* user) {
  auto* self = static_cast<GpuAssets*>(user);
  if (self->device_ == nullptr) return;  // already shut down (shut the AssetManager down first)
  if (type == AssetType::Mesh) self->wait_mesh_decodes(id);  // the blob is freed after this returns
  for (Upload* u : *self->uploads_)
    if (u->id == id) u->cancelled = true;
  if (type == AssetType::Mesh) {
    for (size_t i = 0; i < self->meshes_->size(); ++i) {
      MeshEntry& m = (*self->meshes_)[i];
      if (m.id != id) continue;
      self->retire_buffer(m.mesh.vertices);
      self->retire_buffer(m.mesh.indices);
      self->meshes_->erase_swap(i);
      return;
    }
  } else {
    for (Transcode* t : *self->transcodes_)
      if (t->id == id) t->cancelled = true;
    for (size_t i = 0; i < self->textures_->size(); ++i) {
      TextureEntry& t = (*self->textures_)[i];
      if (t.id != id) continue;
      self->retire_image(t.image, t.index);
      self->textures_->erase_swap(i);
      return;
    }
  }
}

GpuAssets::Upload* GpuAssets::begin_upload(size_t staging_bytes) {
  auto* u = new (core::default_allocator().allocate(sizeof(Upload), alignof(Upload))) Upload();
  VkCommandBufferAllocateInfo ai{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
  ai.commandPool = upload_pool_;
  ai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
  ai.commandBufferCount = 1;
  VkFenceCreateInfo fi{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
  VkCommandBufferBeginInfo bi{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
  bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
  if (vkAllocateCommandBuffers(device_->device(), &ai, &u->cmd) != VK_SUCCESS ||
      vkCreateFence(device_->device(), &fi, nullptr, &u->fence) != VK_SUCCESS ||
      !rhi::create_buffer(*device_, staging_bytes, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, rhi::MemoryUsage::Upload, u->staging) ||
      vkBeginCommandBuffer(u->cmd, &bi) != VK_SUCCESS) {
    KILN_LOG_ERROR("render", "GpuAssets: cannot start an upload of %zu bytes", staging_bytes);
    if (u->cmd != VK_NULL_HANDLE) vkFreeCommandBuffers(device_->device(), upload_pool_, 1, &u->cmd);
    if (u->fence != VK_NULL_HANDLE) vkDestroyFence(device_->device(), u->fence, nullptr);
    rhi::destroy_buffer(*device_, u->staging);
    destroy_object(u);
    return nullptr;
  }
  return u;
}

bool GpuAssets::submit_upload(Upload* u) {
  // Copies are visible to every later submission on this queue.
  VkMemoryBarrier2 mb{VK_STRUCTURE_TYPE_MEMORY_BARRIER_2};
  mb.srcStageMask = VK_PIPELINE_STAGE_2_COPY_BIT;
  mb.srcAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT;
  mb.dstStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
  mb.dstAccessMask = VK_ACCESS_2_MEMORY_READ_BIT;
  VkDependencyInfo dep{VK_STRUCTURE_TYPE_DEPENDENCY_INFO};
  dep.memoryBarrierCount = 1;
  dep.pMemoryBarriers = &mb;
  vkCmdPipelineBarrier2(u->cmd, &dep);
  rhi::flush_buffer(*device_, u->staging);
  VkSubmitInfo2 submit{VK_STRUCTURE_TYPE_SUBMIT_INFO_2};
  VkCommandBufferSubmitInfo cmd{VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO};
  cmd.commandBuffer = u->cmd;
  submit.commandBufferInfoCount = 1;
  submit.pCommandBufferInfos = &cmd;
  if (vkEndCommandBuffer(u->cmd) != VK_SUCCESS || vkQueueSubmit2(device_->queue(), 1, &submit, u->fence) != VK_SUCCESS) {
    KILN_LOG_ERROR("render", "GpuAssets: upload submit failed");
    u->cancelled = true;  // still tracked so it's cleaned up
  } else {
    u->submitted = true;
  }
  uploads_->push_back(u);
  return !u->cancelled;
}

void GpuAssets::wait_mesh_decodes(AssetId id) {
  for (MeshDecode* d : *mesh_decodes_) {
    if (d->id != id) continue;
    jobs_->wait(d->counter);
    d->cancelled = true;  // superseded or unloaded: its blob is about to be freed
  }
}

bool GpuAssets::load_mesh(AssetId id, const core::Blob& file) {
  ZoneScopedN("GpuAssets::load_mesh");
  const auto t0 = std::chrono::steady_clock::now();
  wait_mesh_decodes(id);  // hot reload: the previous blob is freed as soon as we return
  auto* d = new (core::default_allocator().allocate(sizeof(MeshDecode), alignof(MeshDecode))) MeshDecode();
  d->id = id;
  d->data = file.data();
  d->size = file.size();
  mesh_decodes_->push_back(d);
  jobs_->run({&MeshDecode::run, d, 0, 1}, &d->counter);
  stats_.last_mesh_load_ms = ms_since(t0);
  return true;
}

void GpuAssets::finish_mesh(MeshDecode& d) {
  ZoneScopedN("GpuAssets::finish_mesh");
  const auto t0 = std::chrono::steady_clock::now();
  if (!d.ok || d.cancelled) {
    if (!d.ok) KILN_LOG_ERROR("render", "mesh %016llx: invalid cooked mesh", static_cast<unsigned long long>(d.id.value));
    return;
  }
  const size_t vbytes = d.vertices.size() * sizeof(GpuVertex), ibytes = d.indices.size() * 4;
  Upload* u = begin_upload(align16(vbytes) + ibytes);
  if (u == nullptr) return;
  u->type = AssetType::Mesh;
  u->id = d.id;
  std::memcpy(u->staging.mapped, d.vertices.data(), vbytes);
  std::memcpy(static_cast<unsigned char*>(u->staging.mapped) + align16(vbytes), d.indices.data(), ibytes);
  const VkBufferUsageFlags storage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT |
                                     VK_BUFFER_USAGE_TRANSFER_DST_BIT;
  if (!rhi::create_buffer(*device_, vbytes, storage, rhi::MemoryUsage::GpuOnly, u->mesh.vertices) ||
      !rhi::create_buffer(*device_, ibytes, VK_BUFFER_USAGE_INDEX_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                          rhi::MemoryUsage::GpuOnly, u->mesh.indices)) {
    u->cancelled = true;
  } else {
    const VkBufferCopy vcopy{0, 0, vbytes}, icopy{align16(vbytes), 0, ibytes};
    vkCmdCopyBuffer(u->cmd, u->staging.buffer, u->mesh.vertices.buffer, 1, &vcopy);
    vkCmdCopyBuffer(u->cmd, u->staging.buffer, u->mesh.indices.buffer, 1, &icopy);
  }
  u->mesh.index_count = static_cast<uint32_t>(d.indices.size());
  u->mesh.aabb_min = d.aabb_min;
  u->mesh.aabb_max = d.aabb_max;
  submit_upload(u);
  stats_.last_mesh_load_ms = ms_since(t0);
}

bool GpuAssets::start_texture(AssetId id, const core::Blob& file) {
  ZoneScopedN("GpuAssets::start_texture");
  asset::TextureView view;
  if (!view.open(file.data(), file.size(), /*check_hash=*/false)) {
    KILN_LOG_ERROR("render", "texture %016llx: invalid cooked texture", static_cast<unsigned long long>(id.value));
    return false;
  }
  auto* t = new (core::default_allocator().allocate(sizeof(Transcode), alignof(Transcode))) Transcode();
  t->id = id;
  t->kind = view.header().kind;
  t->to_bc7 = device_->caps().texture_bc;
  t->ktx2.resize(view.ktx2().count);
  std::memcpy(t->ktx2.data(), view.ktx2().data, view.ktx2().count);
  transcodes_->push_back(t);
  jobs_->run({&Transcode::run, t, 0, 1}, &t->counter);
  return true;
}

void GpuAssets::finish_texture(Transcode& t) {
  ZoneScopedN("GpuAssets::finish_texture");
  const auto t0 = std::chrono::steady_clock::now();
  if (!t.ok || t.cancelled) {
    if (!t.ok) KILN_LOG_ERROR("render", "texture %016llx: transcode failed", static_cast<unsigned long long>(t.id.value));
    return;
  }
  ktxTexture* k = ktxTexture(t.texture);
  const bool srgb = t.kind == asset::TextureKind::Color;
  const VkFormat format = t.to_bc7 ? (srgb ? VK_FORMAT_BC7_SRGB_BLOCK : VK_FORMAT_BC7_UNORM_BLOCK)
                                   : (srgb ? VK_FORMAT_R8G8B8A8_SRGB : VK_FORMAT_R8G8B8A8_UNORM);
  const uint32_t levels = k->numLevels < 16 ? k->numLevels : 16;
  size_t total = 0;
  for (uint32_t l = 0; l < levels; ++l) total += align16(ktxTexture_GetImageSize(k, l));
  Upload* u = begin_upload(total);
  if (u == nullptr) return;
  u->type = AssetType::Texture;
  u->id = t.id;
  if (!rhi::create_image_2d(*device_, k->baseWidth, k->baseHeight, format,
                            VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT, u->image, levels)) {
    u->cancelled = true;
  }
  VkBufferImageCopy regions[16]{};
  size_t offset = 0;
  for (uint32_t l = 0; l < levels; ++l) {
    ktx_size_t src = 0;
    ktxTexture_GetImageOffset(k, l, 0, 0, &src);
    const size_t size = ktxTexture_GetImageSize(k, l);
    std::memcpy(static_cast<unsigned char*>(u->staging.mapped) + offset, ktxTexture_GetData(k) + src, size);
    regions[l].bufferOffset = offset;
    regions[l].imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, l, 0, 1};
    const uint32_t w = k->baseWidth >> l, h = k->baseHeight >> l;
    regions[l].imageExtent = {w > 0 ? w : 1, h > 0 ? h : 1, 1};
    offset += align16(size);
  }
  if (u->image.image != VK_NULL_HANDLE) {
    rhi::transition(u->cmd, {u->image.image, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                             VK_PIPELINE_STAGE_2_NONE, VK_ACCESS_2_NONE, VK_PIPELINE_STAGE_2_COPY_BIT,
                             VK_ACCESS_2_TRANSFER_WRITE_BIT});
    vkCmdCopyBufferToImage(u->cmd, u->staging.buffer, u->image.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, levels, regions);
    rhi::transition(u->cmd, {u->image.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                             VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT,
                             VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT});
  }
  submit_upload(u);
  stats_.last_texture_upload_ms = ms_since(t0);
}

// The GPU copy is done: make the resource visible to rendering.
void GpuAssets::publish(Upload& u) {
  if (u.type == AssetType::Mesh) {
    for (MeshEntry& m : *meshes_) {
      if (m.id != u.id) continue;  // hot reload: replace, keep the old buffers until in-flight frames end
      retire_buffer(m.mesh.vertices);
      retire_buffer(m.mesh.indices);
      u.mesh.version = m.mesh.version + 1;
      m.mesh = u.mesh;
      u.mesh = {};
      return;
    }
    u.mesh.version = 1;
    meshes_->push_back({u.id, u.mesh});
    u.mesh = {};
    ++stats_.meshes;
    return;
  }
  const rhi::BindlessIndex index = bindless_->add_sampled_image(u.image.view);
  for (TextureEntry& e : *textures_) {
    if (e.id != u.id) continue;  // hot reload: swap in the new image, retire the old one
    retire_image(e.image, e.index);
    e.image = u.image;
    e.index = index;
    ++e.version;
    ++stats_.texture_reloads;
    u.image = {};
    return;
  }
  textures_->push_back({u.id, u.image, index, 1});
  u.image = {};
  ++stats_.textures;
}

void GpuAssets::update(uint64_t frame_number) {
  ZoneScopedN("GpuAssets::update");
  frame_ = frame_number;
  // Finished GPU copies: publish (or drop) and free their staging memory.
  for (size_t i = 0; i < uploads_->size();) {
    Upload* u = (*uploads_)[i];
    // Even a dropped (unloaded) upload must wait until the GPU has finished copying.
    if (u->submitted && vkGetFenceStatus(device_->device(), u->fence) != VK_SUCCESS) {
      ++i;
      continue;
    }
    if (!u->cancelled) publish(*u);
    rhi::destroy_buffer(*device_, u->staging);
    rhi::destroy_buffer(*device_, u->mesh.vertices);  // only non-null if dropped
    rhi::destroy_buffer(*device_, u->mesh.indices);
    rhi::destroy_image(*device_, u->image);
    vkFreeCommandBuffers(device_->device(), upload_pool_, 1, &u->cmd);
    vkDestroyFence(device_->device(), u->fence, nullptr);
    destroy_object(u);
    uploads_->erase(i);
  }
  // At most one finished decode/transcode per frame starts its upload: keeps the frame cost even.
  bool started = false;
  for (size_t i = 0; i < mesh_decodes_->size(); ++i) {
    MeshDecode* d = (*mesh_decodes_)[i];
    if (!d->counter.done()) continue;
    const bool live = !d->cancelled;
    finish_mesh(*d);
    destroy_object(d);
    mesh_decodes_->erase(i);
    started = live;
    break;
  }
  for (size_t i = 0; !started && i < transcodes_->size(); ++i) {
    Transcode* t = (*transcodes_)[i];
    if (!t->counter.done()) continue;
    finish_texture(*t);
    if (t->texture != nullptr) ktxTexture_Destroy(ktxTexture(t->texture));
    destroy_object(t);
    transcodes_->erase(i);
    break;
  }
  for (size_t i = 0; i < retired_->size();) {
    Retired& r = (*retired_)[i];
    if (frame_ < r.frame) {
      ++i;
      continue;
    }
    rhi::destroy_buffer(*device_, r.buffer);
    rhi::destroy_image(*device_, r.image);
    retired_->erase_swap(i);
  }
  stats_.transcodes_pending = static_cast<uint32_t>(transcodes_->size());
  stats_.uploads_pending = static_cast<uint32_t>(uploads_->size());
}

void GpuAssets::retire_buffer(rhi::Buffer& b) {
  if (b.buffer == VK_NULL_HANDLE) return;
  Retired r;
  r.buffer = b;
  r.frame = frame_ + rhi::BindlessHeap::kRetireFrames;
  retired_->push_back(r);
  b = {};
}

void GpuAssets::retire_image(rhi::Image& img, rhi::BindlessIndex index) {
  if (index != rhi::kInvalidBindless) bindless_->remove_sampled_image(index);
  if (img.image == VK_NULL_HANDLE) return;
  Retired r;
  r.image = img;
  r.frame = frame_ + rhi::BindlessHeap::kRetireFrames;
  retired_->push_back(r);
  img = {};
}

const GpuMesh* GpuAssets::mesh(AssetId id) const {
  for (const MeshEntry& m : *meshes_)
    if (m.id == id) return &m.mesh;
  return nullptr;
}

rhi::BindlessIndex GpuAssets::texture(AssetId id) const {
  for (const TextureEntry& t : *textures_)
    if (t.id == id) return t.index;
  return rhi::kInvalidBindless;
}

uint32_t GpuAssets::texture_version(AssetId id) const {
  for (const TextureEntry& t : *textures_)
    if (t.id == id) return t.version;
  return 0;
}

GpuAssetStats GpuAssets::stats() const { return stats_; }

}  // namespace kiln::render
