#pragma once

#include <kiln/core/array.h>
#include <kiln/rhi/device.h>

#include <cstdint>

namespace kiln::rhi {

// Index into one of the bindless arrays. Shaders receive these through push constants or buffers.
using BindlessIndex = uint32_t;
inline constexpr BindlessIndex kInvalidBindless = ~uint32_t{0};

// The engine's single descriptor set: large arrays of sampled images, samplers and storage
// images, all UPDATE_AFTER_BIND + PARTIALLY_BOUND. Buffers are accessed through buffer device
// addresses, so they need no descriptors. Every pipeline uses layout() (set 0 + 128 bytes of push
// constants), so binding the set once per command buffer is enough.
//
// Shader side (HLSL, added with the DXC step):
//   [[vk::binding(0, 0)]] Texture2D g_textures[];
//   [[vk::binding(1, 0)]] SamplerState g_samplers[];
//   [[vk::binding(2, 0)]] RWTexture2D<float4> g_storage[];
class BindlessHeap {
 public:
  enum Binding : uint32_t { kSampledImages = 0, kSamplers = 1, kStorageImages = 2 };
  enum DefaultSampler : uint32_t { kLinearRepeat = 0, kLinearClamp = 1, kNearestClamp = 2, kAnisoRepeat = 3 };
  static constexpr uint32_t kPushConstantBytes = 128;
  // Freed indices are reused only after this many frames, so in-flight GPU work never sees a
  // descriptor change under it.
  static constexpr uint32_t kRetireFrames = 3;

  BindlessHeap();
  ~BindlessHeap();
  BindlessHeap(const BindlessHeap&) = delete;
  BindlessHeap& operator=(const BindlessHeap&) = delete;

  bool init(Device& device, uint32_t max_sampled = 16384, uint32_t max_samplers = 64, uint32_t max_storage = 4096);
  void shutdown();

  BindlessIndex add_sampled_image(VkImageView view, VkImageLayout layout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
  BindlessIndex add_storage_image(VkImageView view);
  BindlessIndex add_sampler(VkSampler sampler);
  void remove_sampled_image(BindlessIndex i);
  void remove_storage_image(BindlessIndex i);

  // Advances the frame counter and recycles indices freed kRetireFrames or more frames ago.
  void begin_frame(uint64_t frame_number);
  // Binds set 0 for graphics and compute.
  void bind(VkCommandBuffer cmd) const;

  VkDescriptorSetLayout set_layout() const { return set_layout_; }
  VkPipelineLayout layout() const { return pipeline_layout_; }
  VkDescriptorSet set() const { return set_; }
  BindlessIndex default_sampler(DefaultSampler s) const { return s; }

  uint32_t capacity(Binding b) const { return slots_[b].capacity; }
  uint32_t live(Binding b) const { return slots_[b].live; }

 private:
  struct Retired {
    BindlessIndex index;
    uint64_t frame;
  };
  struct Slots {
    uint32_t capacity = 0;
    uint32_t next = 0;  // never-used indices start here
    uint32_t live = 0;
    core::Array<BindlessIndex> free;
    core::Array<Retired> retired;
  };

  BindlessIndex allocate(Binding b);
  void retire(Binding b, BindlessIndex i);
  void write(Binding b, BindlessIndex i, VkDescriptorType type, VkImageView view, VkSampler sampler, VkImageLayout layout);

  Device* device_ = nullptr;
  VkDescriptorSetLayout set_layout_ = VK_NULL_HANDLE;
  VkDescriptorPool pool_ = VK_NULL_HANDLE;
  VkDescriptorSet set_ = VK_NULL_HANDLE;
  VkPipelineLayout pipeline_layout_ = VK_NULL_HANDLE;
  VkSampler default_samplers_[4] = {};
  Slots slots_[3];
  uint64_t frame_ = 0;
};

}  // namespace kiln::rhi
