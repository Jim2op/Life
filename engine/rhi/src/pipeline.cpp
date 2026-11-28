#include <kiln/core/file.h>
#include <kiln/rhi/pipeline.h>

#include <tracy/Tracy.hpp>

#include <cstring>

namespace kiln::rhi {

namespace {

constexpr uint32_t kSpirvMagic = 0x07230203u;

VkShaderModule make_module(Device& device, ShaderBytes code, const char* name) {
  if (code.words == nullptr || code.count < 5 || code.words[0] != kSpirvMagic) {
    KILN_LOG_ERROR("rhi", "pipeline %s: missing or invalid SPIR-V", name != nullptr ? name : "?");
    return VK_NULL_HANDLE;
  }
  VkShaderModuleCreateInfo info{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
  info.codeSize = code.count * sizeof(uint32_t);
  info.pCode = code.words;
  VkShaderModule m = VK_NULL_HANDLE;
  KILN_VK_TRY(vkCreateShaderModule(device.device(), &info, nullptr, &m), VK_NULL_HANDLE);
  return m;
}

}  // namespace

bool load_spirv(const char* path, core::Array<uint32_t>& out) {
  core::Blob blob;
  const core::FileError e = core::read_file(path, core::default_allocator(), blob);
  if (e != core::FileError::None) {
    KILN_LOG_ERROR("rhi", "shader %s: %s (build the shaders: they come from the DXC step)", path, core::file_error_name(e));
    return false;
  }
  if (blob.size() < 20 || blob.size() % 4 != 0) {
    KILN_LOG_ERROR("rhi", "shader %s: not SPIR-V (size %zu)", path, blob.size());
    return false;
  }
  out.resize(blob.size() / 4);
  std::memcpy(out.data(), blob.data(), blob.size());
  if (out[0] != kSpirvMagic) {
    KILN_LOG_ERROR("rhi", "shader %s: bad SPIR-V magic", path);
    return false;
  }
  return true;
}

void set_debug_name(Device& device, VkObjectType type, uint64_t handle, const char* name) {
  if (!device.debug_utils() || name == nullptr || handle == 0) return;
  VkDebugUtilsObjectNameInfoEXT info{VK_STRUCTURE_TYPE_DEBUG_UTILS_OBJECT_NAME_INFO_EXT};
  info.objectType = type;
  info.objectHandle = handle;
  info.pObjectName = name;
  vkSetDebugUtilsObjectNameEXT(device.device(), &info);
}

// --- pipeline cache ---------------------------------------------------------

bool PipelineCache::init(Device& device, const char* path) {
  device_ = &device;
  loaded_ = false;
  path_[0] = '\0';
  if (path != nullptr) {
    const size_t n = std::strlen(path);
    if (n >= sizeof(path_)) return false;
    std::memcpy(path_, path, n + 1);
  }
  core::Blob blob;
  bool use_blob = false;
  if (path != nullptr && core::read_file(path, core::default_allocator(), blob) == core::FileError::None &&
      blob.size() >= sizeof(VkPipelineCacheHeaderVersionOne)) {
    // Only hand the driver a cache written by the same GPU + driver.
    VkPipelineCacheHeaderVersionOne header;
    std::memcpy(&header, blob.data(), sizeof(header));
    VkPhysicalDeviceProperties props;
    vkGetPhysicalDeviceProperties(device.physical(), &props);
    use_blob = header.headerSize >= sizeof(header) && header.headerVersion == VK_PIPELINE_CACHE_HEADER_VERSION_ONE &&
               header.vendorID == props.vendorID && header.deviceID == props.deviceID &&
               std::memcmp(header.pipelineCacheUUID, props.pipelineCacheUUID, VK_UUID_SIZE) == 0;
    if (!use_blob) KILN_LOG_INFO("rhi", "pipeline cache %s is from another GPU/driver; starting empty", path);
  }
  VkPipelineCacheCreateInfo info{VK_STRUCTURE_TYPE_PIPELINE_CACHE_CREATE_INFO};
  if (use_blob) {
    info.initialDataSize = blob.size();
    info.pInitialData = blob.data();
  }
  if (vkCreatePipelineCache(device.device(), &info, nullptr, &cache_) != VK_SUCCESS) {
    info.initialDataSize = 0;  // the driver rejected the data: start empty
    info.pInitialData = nullptr;
    use_blob = false;
    KILN_VK_TRY(vkCreatePipelineCache(device.device(), &info, nullptr, &cache_), false);
  }
  loaded_ = use_blob;
  return true;
}

bool PipelineCache::save() const {
  if (cache_ == VK_NULL_HANDLE || path_[0] == '\0') return true;
  size_t size = 0;
  KILN_VK_TRY(vkGetPipelineCacheData(device_->device(), cache_, &size, nullptr), false);
  core::Array<unsigned char> data;
  data.resize(size);
  KILN_VK_TRY(vkGetPipelineCacheData(device_->device(), cache_, &size, data.data()), false);
  return core::write_file(path_, data.data(), size) == core::FileError::None;
}

void PipelineCache::shutdown() {
  if (cache_ != VK_NULL_HANDLE) vkDestroyPipelineCache(device_->device(), cache_, nullptr);
  cache_ = VK_NULL_HANDLE;
}

// --- pipelines --------------------------------------------------------------

VkPipeline create_graphics_pipeline(Device& device, VkPipelineLayout layout, const GraphicsPipelineDesc& d,
                                    VkPipelineCache cache) {
  ZoneScoped;
  VkShaderModule vs = make_module(device, d.vs, d.name);
  VkShaderModule ps = d.ps.words != nullptr ? make_module(device, d.ps, d.name) : VK_NULL_HANDLE;
  if (vs == VK_NULL_HANDLE || (d.ps.words != nullptr && ps == VK_NULL_HANDLE)) {
    if (vs != VK_NULL_HANDLE) vkDestroyShaderModule(device.device(), vs, nullptr);
    if (ps != VK_NULL_HANDLE) vkDestroyShaderModule(device.device(), ps, nullptr);
    return VK_NULL_HANDLE;
  }
  VkPipelineShaderStageCreateInfo stages[2]{{VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO},
                                            {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO}};
  stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
  stages[0].module = vs;
  stages[0].pName = "main";
  stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
  stages[1].module = ps;
  stages[1].pName = "main";

  // Vertex pulling: no vertex input state (shaders read buffers through device addresses).
  VkPipelineVertexInputStateCreateInfo vertex_input{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
  VkPipelineInputAssemblyStateCreateInfo assembly{VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};
  assembly.topology = d.topology;
  VkPipelineViewportStateCreateInfo viewport{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
  viewport.viewportCount = 1;
  viewport.scissorCount = 1;
  VkPipelineRasterizationStateCreateInfo raster{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
  raster.polygonMode = VK_POLYGON_MODE_FILL;
  raster.cullMode = d.cull;
  raster.frontFace = d.front_face;
  raster.lineWidth = 1.0f;
  VkPipelineMultisampleStateCreateInfo msaa{VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
  msaa.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
  VkPipelineDepthStencilStateCreateInfo depth{VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO};
  depth.depthTestEnable = d.depth_test ? VK_TRUE : VK_FALSE;
  depth.depthWriteEnable = d.depth_write ? VK_TRUE : VK_FALSE;
  depth.depthCompareOp = d.depth_compare;
  VkPipelineColorBlendAttachmentState blend{};
  blend.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
  if (d.blend != BlendMode::Opaque) {
    blend.blendEnable = VK_TRUE;
    blend.srcColorBlendFactor = d.blend == BlendMode::Alpha ? VK_BLEND_FACTOR_SRC_ALPHA : VK_BLEND_FACTOR_ONE;
    blend.dstColorBlendFactor = d.blend == BlendMode::Alpha ? VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA : VK_BLEND_FACTOR_ONE;
    blend.colorBlendOp = VK_BLEND_OP_ADD;
    blend.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
    blend.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
    blend.alphaBlendOp = VK_BLEND_OP_ADD;
  }
  VkPipelineColorBlendStateCreateInfo blend_state{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
  blend_state.attachmentCount = d.color_format != VK_FORMAT_UNDEFINED ? 1u : 0u;
  blend_state.pAttachments = &blend;
  const VkDynamicState dynamic_states[] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
  VkPipelineDynamicStateCreateInfo dynamic{VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};
  dynamic.dynamicStateCount = 2;
  dynamic.pDynamicStates = dynamic_states;
  VkPipelineRenderingCreateInfo rendering{VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO};
  rendering.colorAttachmentCount = blend_state.attachmentCount;
  rendering.pColorAttachmentFormats = &d.color_format;
  rendering.depthAttachmentFormat = d.depth_format;

  VkGraphicsPipelineCreateInfo info{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};
  info.pNext = &rendering;
  info.stageCount = ps != VK_NULL_HANDLE ? 2u : 1u;
  info.pStages = stages;
  info.pVertexInputState = &vertex_input;
  info.pInputAssemblyState = &assembly;
  info.pViewportState = &viewport;
  info.pRasterizationState = &raster;
  info.pMultisampleState = &msaa;
  info.pDepthStencilState = &depth;
  info.pColorBlendState = &blend_state;
  info.pDynamicState = &dynamic;
  info.layout = layout;
  VkPipeline pipeline = VK_NULL_HANDLE;
  const VkResult r = vkCreateGraphicsPipelines(device.device(), cache, 1, &info, nullptr, &pipeline);
  vkDestroyShaderModule(device.device(), vs, nullptr);
  if (ps != VK_NULL_HANDLE) vkDestroyShaderModule(device.device(), ps, nullptr);
  if (r != VK_SUCCESS) {
    KILN_LOG_ERROR("rhi", "pipeline %s: vkCreateGraphicsPipelines failed: %s", d.name != nullptr ? d.name : "?", vk_result_name(r));
    return VK_NULL_HANDLE;
  }
  set_debug_name(device, VK_OBJECT_TYPE_PIPELINE, reinterpret_cast<uint64_t>(pipeline), d.name);
  return pipeline;
}

VkPipeline create_compute_pipeline(Device& device, VkPipelineLayout layout, ShaderBytes cs, VkPipelineCache cache,
                                   const char* name) {
  ZoneScoped;
  VkShaderModule m = make_module(device, cs, name);
  if (m == VK_NULL_HANDLE) return VK_NULL_HANDLE;
  VkComputePipelineCreateInfo info{VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO};
  info.stage = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO};
  info.stage.stage = VK_SHADER_STAGE_COMPUTE_BIT;
  info.stage.module = m;
  info.stage.pName = "main";
  info.layout = layout;
  VkPipeline pipeline = VK_NULL_HANDLE;
  const VkResult r = vkCreateComputePipelines(device.device(), cache, 1, &info, nullptr, &pipeline);
  vkDestroyShaderModule(device.device(), m, nullptr);
  if (r != VK_SUCCESS) {
    KILN_LOG_ERROR("rhi", "pipeline %s: vkCreateComputePipelines failed: %s", name != nullptr ? name : "?", vk_result_name(r));
    return VK_NULL_HANDLE;
  }
  set_debug_name(device, VK_OBJECT_TYPE_PIPELINE, reinterpret_cast<uint64_t>(pipeline), name);
  return pipeline;
}

void destroy_pipeline(Device& device, VkPipeline& pipeline) {
  if (pipeline != VK_NULL_HANDLE) vkDestroyPipeline(device.device(), pipeline, nullptr);
  pipeline = VK_NULL_HANDLE;
}

}  // namespace kiln::rhi
