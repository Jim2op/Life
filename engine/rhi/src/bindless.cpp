#include <kiln/core/assert.h>
#include <kiln/rhi/bindless.h>

#include <tracy/Tracy.hpp>

namespace kiln::rhi {

BindlessHeap::BindlessHeap() = default;
BindlessHeap::~BindlessHeap() { shutdown(); }

bool BindlessHeap::init(Device& device, uint32_t max_sampled, uint32_t max_samplers, uint32_t max_storage) {
  ZoneScoped;
  device_ = &device;
  VkDevice d = device.device();

  // Clamp to what the GPU allows for update-after-bind descriptors.
  VkPhysicalDeviceVulkan12Properties p12{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_PROPERTIES};
  VkPhysicalDeviceProperties2 props{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2};
  props.pNext = &p12;
  vkGetPhysicalDeviceProperties2(device.physical(), &props);
  auto clamp = [](uint32_t want, uint32_t limit) { return want < limit ? want : limit; };
  max_sampled = clamp(max_sampled, p12.maxDescriptorSetUpdateAfterBindSampledImages);
  max_samplers = clamp(max_samplers, p12.maxDescriptorSetUpdateAfterBindSamplers);
  max_storage = clamp(max_storage, p12.maxDescriptorSetUpdateAfterBindStorageImages);
  slots_[kSampledImages].capacity = max_sampled;
  slots_[kSamplers].capacity = max_samplers;
  slots_[kStorageImages].capacity = max_storage;

  const VkDescriptorSetLayoutBinding bindings[3] = {
      {kSampledImages, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, max_sampled, VK_SHADER_STAGE_ALL, nullptr},
      {kSamplers, VK_DESCRIPTOR_TYPE_SAMPLER, max_samplers, VK_SHADER_STAGE_ALL, nullptr},
      {kStorageImages, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, max_storage, VK_SHADER_STAGE_ALL, nullptr},
  };
  const VkDescriptorBindingFlags flags = VK_DESCRIPTOR_BINDING_PARTIALLY_BOUND_BIT |
                                         VK_DESCRIPTOR_BINDING_UPDATE_AFTER_BIND_BIT;
  const VkDescriptorBindingFlags binding_flags[3] = {flags, flags, flags};
  VkDescriptorSetLayoutBindingFlagsCreateInfo flag_info{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_BINDING_FLAGS_CREATE_INFO};
  flag_info.bindingCount = 3;
  flag_info.pBindingFlags = binding_flags;
  VkDescriptorSetLayoutCreateInfo layout_info{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
  layout_info.pNext = &flag_info;
  layout_info.flags = VK_DESCRIPTOR_SET_LAYOUT_CREATE_UPDATE_AFTER_BIND_POOL_BIT;
  layout_info.bindingCount = 3;
  layout_info.pBindings = bindings;
  KILN_VK_TRY(vkCreateDescriptorSetLayout(d, &layout_info, nullptr, &set_layout_), false);

  const VkDescriptorPoolSize sizes[3] = {
      {VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, max_sampled},
      {VK_DESCRIPTOR_TYPE_SAMPLER, max_samplers},
      {VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, max_storage},
  };
  VkDescriptorPoolCreateInfo pool_info{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
  pool_info.flags = VK_DESCRIPTOR_POOL_CREATE_UPDATE_AFTER_BIND_BIT;
  pool_info.maxSets = 1;
  pool_info.poolSizeCount = 3;
  pool_info.pPoolSizes = sizes;
  KILN_VK_TRY(vkCreateDescriptorPool(d, &pool_info, nullptr, &pool_), false);

  VkDescriptorSetAllocateInfo alloc{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
  alloc.descriptorPool = pool_;
  alloc.descriptorSetCount = 1;
  alloc.pSetLayouts = &set_layout_;
  KILN_VK_TRY(vkAllocateDescriptorSets(d, &alloc, &set_), false);

  VkPushConstantRange push{VK_SHADER_STAGE_ALL, 0, kPushConstantBytes};
  VkPipelineLayoutCreateInfo pl{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
  pl.setLayoutCount = 1;
  pl.pSetLayouts = &set_layout_;
  pl.pushConstantRangeCount = 1;
  pl.pPushConstantRanges = &push;
  KILN_VK_TRY(vkCreatePipelineLayout(d, &pl, nullptr, &pipeline_layout_), false);

  // Default samplers at fixed indices 0..3 (see DefaultSampler).
  VkPhysicalDeviceFeatures features;
  vkGetPhysicalDeviceFeatures(device.physical(), &features);
  struct SamplerSpec {
    VkFilter filter;
    VkSamplerAddressMode address;
    bool aniso;
  };
  const SamplerSpec specs[4] = {{VK_FILTER_LINEAR, VK_SAMPLER_ADDRESS_MODE_REPEAT, false},
                                {VK_FILTER_LINEAR, VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE, false},
                                {VK_FILTER_NEAREST, VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE, false},
                                {VK_FILTER_LINEAR, VK_SAMPLER_ADDRESS_MODE_REPEAT, true}};
  for (uint32_t i = 0; i < 4; ++i) {
    VkSamplerCreateInfo s{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
    s.magFilter = s.minFilter = specs[i].filter;
    s.mipmapMode = specs[i].filter == VK_FILTER_LINEAR ? VK_SAMPLER_MIPMAP_MODE_LINEAR : VK_SAMPLER_MIPMAP_MODE_NEAREST;
    s.addressModeU = s.addressModeV = s.addressModeW = specs[i].address;
    s.maxLod = VK_LOD_CLAMP_NONE;
    s.anisotropyEnable = specs[i].aniso && features.samplerAnisotropy ? VK_TRUE : VK_FALSE;
    s.maxAnisotropy = s.anisotropyEnable ? 16.0f : 1.0f;
    KILN_VK_TRY(vkCreateSampler(d, &s, nullptr, &default_samplers_[i]), false);
    const BindlessIndex index = add_sampler(default_samplers_[i]);
    KILN_ASSERT(index == i);
    (void)index;
  }
  KILN_LOG_INFO("rhi", "bindless heap: %u sampled images, %u samplers, %u storage images", max_sampled, max_samplers,
                max_storage);
  return true;
}

void BindlessHeap::shutdown() {
  if (device_ == nullptr) return;
  VkDevice d = device_->device();
  vkDeviceWaitIdle(d);
  for (VkSampler& s : default_samplers_) {
    if (s != VK_NULL_HANDLE) vkDestroySampler(d, s, nullptr);
    s = VK_NULL_HANDLE;
  }
  if (pipeline_layout_ != VK_NULL_HANDLE) vkDestroyPipelineLayout(d, pipeline_layout_, nullptr);
  if (pool_ != VK_NULL_HANDLE) vkDestroyDescriptorPool(d, pool_, nullptr);
  if (set_layout_ != VK_NULL_HANDLE) vkDestroyDescriptorSetLayout(d, set_layout_, nullptr);
  pipeline_layout_ = VK_NULL_HANDLE;
  pool_ = VK_NULL_HANDLE;
  set_layout_ = VK_NULL_HANDLE;
  set_ = VK_NULL_HANDLE;
  for (Slots& s : slots_) {
    s.free.clear();
    s.retired.clear();
    s.next = s.live = 0;
  }
  device_ = nullptr;
}

BindlessIndex BindlessHeap::allocate(Binding b) {
  Slots& s = slots_[b];
  BindlessIndex i;
  if (!s.free.empty()) {
    i = s.free.back();
    s.free.pop_back();
  } else if (s.next < s.capacity) {
    i = s.next++;
  } else {
    KILN_LOG_ERROR("rhi", "bindless binding %u is full (%u)", b, s.capacity);
    return kInvalidBindless;
  }
  ++s.live;
  return i;
}

void BindlessHeap::retire(Binding b, BindlessIndex i) {
  if (i == kInvalidBindless) return;
  Slots& s = slots_[b];
  KILN_ASSERT(i < s.next);
  s.retired.push_back({i, frame_});
  --s.live;
}

void BindlessHeap::write(Binding b, BindlessIndex i, VkDescriptorType type, VkImageView view, VkSampler sampler,
                         VkImageLayout layout) {
  VkDescriptorImageInfo info{sampler, view, layout};
  VkWriteDescriptorSet w{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
  w.dstSet = set_;
  w.dstBinding = b;
  w.dstArrayElement = i;
  w.descriptorCount = 1;
  w.descriptorType = type;
  w.pImageInfo = &info;
  vkUpdateDescriptorSets(device_->device(), 1, &w, 0, nullptr);
}

BindlessIndex BindlessHeap::add_sampled_image(VkImageView view, VkImageLayout layout) {
  const BindlessIndex i = allocate(kSampledImages);
  if (i != kInvalidBindless) write(kSampledImages, i, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, view, VK_NULL_HANDLE, layout);
  return i;
}

BindlessIndex BindlessHeap::add_storage_image(VkImageView view) {
  const BindlessIndex i = allocate(kStorageImages);
  if (i != kInvalidBindless)
    write(kStorageImages, i, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, view, VK_NULL_HANDLE, VK_IMAGE_LAYOUT_GENERAL);
  return i;
}

BindlessIndex BindlessHeap::add_sampler(VkSampler sampler) {
  const BindlessIndex i = allocate(kSamplers);
  if (i != kInvalidBindless)
    write(kSamplers, i, VK_DESCRIPTOR_TYPE_SAMPLER, VK_NULL_HANDLE, sampler, VK_IMAGE_LAYOUT_UNDEFINED);
  return i;
}

void BindlessHeap::remove_sampled_image(BindlessIndex i) { retire(kSampledImages, i); }
void BindlessHeap::remove_storage_image(BindlessIndex i) { retire(kStorageImages, i); }

void BindlessHeap::begin_frame(uint64_t frame_number) {
  frame_ = frame_number;
  for (Slots& s : slots_) {
    size_t keep = 0;
    for (size_t r = 0; r < s.retired.size(); ++r) {
      const Retired& e = s.retired[r];
      if (frame_number >= e.frame + kRetireFrames) {
        s.free.push_back(e.index);
      } else {
        s.retired[keep++] = e;
      }
    }
    s.retired.resize(keep);
  }
}

void BindlessHeap::bind(VkCommandBuffer cmd) const {
  vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline_layout_, 0, 1, &set_, 0, nullptr);
  vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, pipeline_layout_, 0, 1, &set_, 0, nullptr);
}

}  // namespace kiln::rhi
