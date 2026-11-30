#include "vma.h"

#include <kiln/core/assert.h>
#include <kiln/rhi/device.h>

#include <tracy/Tracy.hpp>

#include <cstring>

namespace kiln::rhi {

const char* vk_result_name(VkResult r) {
  switch (r) {
    case VK_SUCCESS: return "VK_SUCCESS";
    case VK_NOT_READY: return "VK_NOT_READY";
    case VK_TIMEOUT: return "VK_TIMEOUT";
    case VK_SUBOPTIMAL_KHR: return "VK_SUBOPTIMAL_KHR";
    case VK_ERROR_OUT_OF_HOST_MEMORY: return "VK_ERROR_OUT_OF_HOST_MEMORY";
    case VK_ERROR_OUT_OF_DEVICE_MEMORY: return "VK_ERROR_OUT_OF_DEVICE_MEMORY";
    case VK_ERROR_INITIALIZATION_FAILED: return "VK_ERROR_INITIALIZATION_FAILED";
    case VK_ERROR_DEVICE_LOST: return "VK_ERROR_DEVICE_LOST";
    case VK_ERROR_LAYER_NOT_PRESENT: return "VK_ERROR_LAYER_NOT_PRESENT";
    case VK_ERROR_EXTENSION_NOT_PRESENT: return "VK_ERROR_EXTENSION_NOT_PRESENT";
    case VK_ERROR_FEATURE_NOT_PRESENT: return "VK_ERROR_FEATURE_NOT_PRESENT";
    case VK_ERROR_INCOMPATIBLE_DRIVER: return "VK_ERROR_INCOMPATIBLE_DRIVER";
    case VK_ERROR_SURFACE_LOST_KHR: return "VK_ERROR_SURFACE_LOST_KHR";
    case VK_ERROR_OUT_OF_DATE_KHR: return "VK_ERROR_OUT_OF_DATE_KHR";
    default: return "VkResult(other)";
  }
}

namespace {

constexpr const char* kValidationLayer = "VK_LAYER_KHRONOS_validation";

bool has_layer(const char* name) {
  uint32_t count = 0;
  vkEnumerateInstanceLayerProperties(&count, nullptr);
  VkLayerProperties props[128];
  if (count > 128) count = 128;
  vkEnumerateInstanceLayerProperties(&count, props);
  for (uint32_t i = 0; i < count; ++i) {
    if (std::strcmp(props[i].layerName, name) == 0) return true;
  }
  return false;
}

bool has_instance_extension(const char* layer, const char* name) {
  uint32_t count = 0;
  vkEnumerateInstanceExtensionProperties(layer, &count, nullptr);
  VkExtensionProperties props[256];
  if (count > 256) count = 256;
  vkEnumerateInstanceExtensionProperties(layer, &count, props);
  for (uint32_t i = 0; i < count; ++i) {
    if (std::strcmp(props[i].extensionName, name) == 0) return true;
  }
  return false;
}

bool has_device_extension(VkPhysicalDevice pd, const char* name) {
  uint32_t count = 0;
  vkEnumerateDeviceExtensionProperties(pd, nullptr, &count, nullptr);
  static VkExtensionProperties props[1024];  // only touched during init, on one thread
  if (count > 1024) count = 1024;
  vkEnumerateDeviceExtensionProperties(pd, nullptr, &count, props);
  for (uint32_t i = 0; i < count; ++i) {
    if (std::strcmp(props[i].extensionName, name) == 0) return true;
  }
  return false;
}

// The core 1.2 / 1.3 features the engine requires.
struct RequiredFeatures {
  VkPhysicalDeviceVulkan13Features f13{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES};
  VkPhysicalDeviceVulkan12Features f12{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES};
  VkPhysicalDeviceFeatures2 base{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2};

  RequiredFeatures() {
    base.pNext = &f12;
    f12.pNext = &f13;
  }

  void query(VkPhysicalDevice pd) { vkGetPhysicalDeviceFeatures2(pd, &base); }

  bool supported() const {
    return f13.dynamicRendering && f13.synchronization2 && f13.shaderDemoteToHelperInvocation && f12.descriptorIndexing && f12.runtimeDescriptorArray &&
           f12.descriptorBindingPartiallyBound && f12.descriptorBindingVariableDescriptorCount &&
           f12.descriptorBindingSampledImageUpdateAfterBind && f12.descriptorBindingStorageImageUpdateAfterBind &&
           f12.descriptorBindingStorageBufferUpdateAfterBind && f12.shaderSampledImageArrayNonUniformIndexing &&
           f12.bufferDeviceAddress && f12.timelineSemaphore && f12.scalarBlockLayout && base.features.shaderInt64;
  }

  void set_enabled() {
    const VkPhysicalDeviceVulkan13Features keep13 = f13;
    const VkPhysicalDeviceVulkan12Features keep12 = f12;
    const VkBool32 keep_aniso = base.features.samplerAnisotropy;
    const VkBool32 keep_bc = base.features.textureCompressionBC;
    f13 = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES};
    f12 = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES};
    base = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2};
    base.pNext = &f12;
    f12.pNext = &f13;
    f13.dynamicRendering = VK_TRUE;
    f13.synchronization2 = VK_TRUE;
    f13.shaderDemoteToHelperInvocation = VK_TRUE;  // HLSL discard (alpha-tested hair cards); core in Vulkan 1.3
    f13.maintenance4 = keep13.maintenance4;
    base.features.samplerAnisotropy = keep_aniso;
    base.features.textureCompressionBC = keep_bc;  // desktop GPUs (Windows and Linux); RGBA fallback otherwise
    base.features.shaderInt64 = VK_TRUE;  // 64-bit buffer device addresses in shaders
    f12.descriptorIndexing = VK_TRUE;
    f12.runtimeDescriptorArray = VK_TRUE;
    f12.descriptorBindingPartiallyBound = VK_TRUE;
    f12.descriptorBindingVariableDescriptorCount = VK_TRUE;
    f12.descriptorBindingSampledImageUpdateAfterBind = VK_TRUE;
    f12.descriptorBindingStorageImageUpdateAfterBind = VK_TRUE;
    f12.descriptorBindingStorageBufferUpdateAfterBind = VK_TRUE;
    f12.shaderSampledImageArrayNonUniformIndexing = VK_TRUE;
    f12.bufferDeviceAddress = VK_TRUE;
    f12.timelineSemaphore = VK_TRUE;
    f12.scalarBlockLayout = VK_TRUE;
    (void)keep12;
  }
};

}  // namespace

Device::~Device() { shutdown(); }

VKAPI_ATTR VkBool32 VKAPI_CALL Device::debug_callback(VkDebugUtilsMessageSeverityFlagBitsEXT severity,
                                                     VkDebugUtilsMessageTypeFlagsEXT /*types*/,
                                                     const VkDebugUtilsMessengerCallbackDataEXT* data, void* user) {
  auto* self = static_cast<Device*>(user);
  if (severity & VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT) {
    if (self != nullptr) self->validation_errors_.fetch_add(1);
    KILN_LOG_ERROR("vulkan", "%s", data->pMessage);
  } else if (severity & VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT) {
    KILN_LOG_WARN("vulkan", "%s", data->pMessage);
  } else {
    KILN_LOG_DEBUG("vulkan", "%s", data->pMessage);
  }
  return VK_FALSE;
}

bool Device::init(const DeviceDesc& desc) {
  ZoneScoped;
  KILN_ASSERT_MSG(device_ == VK_NULL_HANDLE, "Device::init called twice");
  if (!create_instance(desc)) return false;
  if (desc.surface != nullptr && !create_surface(*desc.surface)) return false;
  if (!pick_physical_device()) return false;
  if (!create_device()) return false;
  KILN_LOG_INFO("rhi", "device: %s (Vulkan %u.%u.%u)%s%s%s, validation %s", caps_.device_name,
                VK_API_VERSION_MAJOR(caps_.api_version), VK_API_VERSION_MINOR(caps_.api_version),
                VK_API_VERSION_PATCH(caps_.api_version), caps_.ray_query ? ", ray query" : "",
                caps_.acceleration_structure ? ", accel struct" : "", caps_.mesh_shader ? ", mesh shader" : "",
                validation_active_ ? "ON (+sync)" : "OFF");
  return true;
}

bool Device::create_instance(const DeviceDesc& desc) {
  if (volkInitialize() != VK_SUCCESS) {
    KILN_LOG_ERROR("rhi", "Vulkan loader (vulkan-1.dll) not found; update the GPU driver");
    return false;
  }
  if (volkGetInstanceVersion() < VK_API_VERSION_1_3) {
    KILN_LOG_ERROR("rhi", "Vulkan 1.3 instance required");
    return false;
  }

  const char* layers[1];
  uint32_t layer_count = 0;
  if (desc.validation) {
    if (has_layer(kValidationLayer)) {
      layers[layer_count++] = kValidationLayer;
      validation_active_ = true;
    } else {
      KILN_LOG_WARN("rhi", "validation requested but %s is not installed (install the Vulkan SDK)", kValidationLayer);
    }
  }

  const char* extensions[16];
  uint32_t ext_count = 0;
  auto add_extension = [&](const char* name) {
    for (uint32_t i = 0; i < ext_count; ++i) {
      if (std::strcmp(extensions[i], name) == 0) return;
    }
    if (ext_count < 16) extensions[ext_count++] = name;
  };
  debug_utils_ = has_instance_extension(nullptr, VK_EXT_DEBUG_UTILS_EXTENSION_NAME);
  if (debug_utils_) add_extension(VK_EXT_DEBUG_UTILS_EXTENSION_NAME);
  if (desc.surface != nullptr) {
    for (uint32_t i = 0; i < desc.surface->extension_count; ++i) {
      const char* name = desc.surface->instance_extensions[i];
      if (!has_instance_extension(nullptr, name)) {
        KILN_LOG_ERROR("rhi", "required instance extension %s is not available", name);
        return false;
      }
      add_extension(name);
    }
  }
  const bool validation_features =
      validation_active_ && has_instance_extension(kValidationLayer, VK_EXT_VALIDATION_FEATURES_EXTENSION_NAME);
  if (validation_features) add_extension(VK_EXT_VALIDATION_FEATURES_EXTENSION_NAME);

  VkApplicationInfo app{VK_STRUCTURE_TYPE_APPLICATION_INFO};
  app.pApplicationName = desc.app_name;
  app.pEngineName = "Kiln";
  app.apiVersion = VK_API_VERSION_1_3;

  VkDebugUtilsMessengerCreateInfoEXT messenger_info{VK_STRUCTURE_TYPE_DEBUG_UTILS_MESSENGER_CREATE_INFO_EXT};
  messenger_info.messageSeverity = VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT |
                                   VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT;
  messenger_info.messageType = VK_DEBUG_UTILS_MESSAGE_TYPE_GENERAL_BIT_EXT |
                               VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT |
                               VK_DEBUG_UTILS_MESSAGE_TYPE_PERFORMANCE_BIT_EXT;
  messenger_info.pfnUserCallback = &debug_callback;
  messenger_info.pUserData = this;

  const VkValidationFeatureEnableEXT enables[] = {VK_VALIDATION_FEATURE_ENABLE_SYNCHRONIZATION_VALIDATION_EXT};
  VkValidationFeaturesEXT features{VK_STRUCTURE_TYPE_VALIDATION_FEATURES_EXT};
  features.enabledValidationFeatureCount = 1;
  features.pEnabledValidationFeatures = enables;

  VkInstanceCreateInfo info{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
  info.pApplicationInfo = &app;
  info.enabledLayerCount = layer_count;
  info.ppEnabledLayerNames = layers;
  info.enabledExtensionCount = ext_count;
  info.ppEnabledExtensionNames = extensions;
  if (debug_utils_) {
    info.pNext = &messenger_info;  // also catches messages from instance creation itself
    if (validation_features) messenger_info.pNext = &features;
  }
  KILN_VK_TRY(vkCreateInstance(&info, nullptr, &instance_), false);
  volkLoadInstanceOnly(instance_);

  if (debug_utils_) {
    messenger_info.pNext = nullptr;
    KILN_VK_TRY(vkCreateDebugUtilsMessengerEXT(instance_, &messenger_info, nullptr, &messenger_), false);
  }
  return true;
}

bool Device::create_surface(const SurfaceSource& source) {
  if (source.create == nullptr || !source.create(instance_, &surface_, source.user) || surface_ == VK_NULL_HANDLE) {
    KILN_LOG_ERROR("rhi", "could not create the window surface");
    surface_ = VK_NULL_HANDLE;
    return false;
  }
  return true;
}

bool Device::pick_physical_device() {
  uint32_t count = 0;
  vkEnumeratePhysicalDevices(instance_, &count, nullptr);
  VkPhysicalDevice devices[16];
  if (count > 16) count = 16;
  vkEnumeratePhysicalDevices(instance_, &count, devices);

  int best_score = -1;
  for (uint32_t d = 0; d < count; ++d) {
    VkPhysicalDeviceProperties props;
    vkGetPhysicalDeviceProperties(devices[d], &props);
    if (props.apiVersion < VK_API_VERSION_1_3) continue;
    RequiredFeatures features;
    features.query(devices[d]);
    if (!features.supported()) continue;
    if (surface_ != VK_NULL_HANDLE && !has_device_extension(devices[d], VK_KHR_SWAPCHAIN_EXTENSION_NAME)) continue;

    uint32_t family_count = 0;
    vkGetPhysicalDeviceQueueFamilyProperties(devices[d], &family_count, nullptr);
    VkQueueFamilyProperties families[32];
    if (family_count > 32) family_count = 32;
    vkGetPhysicalDeviceQueueFamilyProperties(devices[d], &family_count, families);
    int family = -1;
    for (uint32_t f = 0; f < family_count; ++f) {
      if (!(families[f].queueFlags & VK_QUEUE_GRAPHICS_BIT) || !(families[f].queueFlags & VK_QUEUE_COMPUTE_BIT)) continue;
      if (surface_ != VK_NULL_HANDLE) {
        VkBool32 present = VK_FALSE;
        vkGetPhysicalDeviceSurfaceSupportKHR(devices[d], f, surface_, &present);
        if (!present) continue;
      }
      family = static_cast<int>(f);
      break;
    }
    if (family < 0) continue;

    const int score = props.deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU ? 2 : 1;
    if (score > best_score) {
      best_score = score;
      physical_ = devices[d];
      queue_family_ = static_cast<uint32_t>(family);
      caps_.api_version = props.apiVersion;
      caps_.discrete_gpu = props.deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU;
      std::memcpy(caps_.device_name, props.deviceName, sizeof(caps_.device_name));
    }
  }
  if (physical_ == VK_NULL_HANDLE) {
    KILN_LOG_ERROR("rhi", "no GPU supports Vulkan 1.3 with the required features");
    return false;
  }
  caps_.ray_query = has_device_extension(physical_, VK_KHR_RAY_QUERY_EXTENSION_NAME);
  caps_.acceleration_structure = has_device_extension(physical_, VK_KHR_ACCELERATION_STRUCTURE_EXTENSION_NAME);
  caps_.mesh_shader = has_device_extension(physical_, VK_EXT_MESH_SHADER_EXTENSION_NAME);
  return true;
}

bool Device::create_device() {
  RequiredFeatures features;
  features.query(physical_);
  caps_.texture_bc = features.base.features.textureCompressionBC == VK_TRUE;
  features.set_enabled();

  const float priority = 1.0f;
  VkDeviceQueueCreateInfo queue_info{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};
  queue_info.queueFamilyIndex = queue_family_;
  queue_info.queueCount = 1;
  queue_info.pQueuePriorities = &priority;

  const char* extensions[4];
  uint32_t ext_count = 0;
  if (surface_ != VK_NULL_HANDLE) extensions[ext_count++] = VK_KHR_SWAPCHAIN_EXTENSION_NAME;

  VkDeviceCreateInfo info{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO};
  info.pNext = &features.base;
  info.queueCreateInfoCount = 1;
  info.pQueueCreateInfos = &queue_info;
  info.enabledExtensionCount = ext_count;
  info.ppEnabledExtensionNames = extensions;
  KILN_VK_TRY(vkCreateDevice(physical_, &info, nullptr, &device_), false);
  volkLoadDevice(device_);
  vkGetDeviceQueue(device_, queue_family_, 0, &queue_);

  VmaVulkanFunctions functions{};
  VmaAllocatorCreateInfo alloc_info{};
  alloc_info.flags = VMA_ALLOCATOR_CREATE_BUFFER_DEVICE_ADDRESS_BIT;
  alloc_info.instance = instance_;
  alloc_info.physicalDevice = physical_;
  alloc_info.device = device_;
  alloc_info.vulkanApiVersion = VK_API_VERSION_1_3;
  KILN_VK_TRY(vmaImportVulkanFunctionsFromVolk(&alloc_info, &functions), false);
  alloc_info.pVulkanFunctions = &functions;
  KILN_VK_TRY(vmaCreateAllocator(&alloc_info, &allocator_), false);

  VkCommandPoolCreateInfo pool_info{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
  pool_info.flags = VK_COMMAND_POOL_CREATE_TRANSIENT_BIT;
  pool_info.queueFamilyIndex = queue_family_;
  KILN_VK_TRY(vkCreateCommandPool(device_, &pool_info, nullptr, &immediate_pool_), false);
  VkFenceCreateInfo fence_info{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
  KILN_VK_TRY(vkCreateFence(device_, &fence_info, nullptr, &immediate_fence_), false);
  return true;
}

VkCommandBuffer Device::begin_immediate() {
  VkCommandBufferAllocateInfo info{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
  info.commandPool = immediate_pool_;
  info.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
  info.commandBufferCount = 1;
  VkCommandBuffer cmd = VK_NULL_HANDLE;
  KILN_VK_TRY(vkAllocateCommandBuffers(device_, &info, &cmd), VK_NULL_HANDLE);
  VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
  begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
  KILN_VK_TRY(vkBeginCommandBuffer(cmd, &begin), VK_NULL_HANDLE);
  return cmd;
}

bool Device::end_immediate(VkCommandBuffer cmd) {
  KILN_VK_TRY(vkEndCommandBuffer(cmd), false);
  VkCommandBufferSubmitInfo cmd_info{VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO};
  cmd_info.commandBuffer = cmd;
  VkSubmitInfo2 submit{VK_STRUCTURE_TYPE_SUBMIT_INFO_2};
  submit.commandBufferInfoCount = 1;
  submit.pCommandBufferInfos = &cmd_info;
  KILN_VK_TRY(vkQueueSubmit2(queue_, 1, &submit, immediate_fence_), false);
  KILN_VK_TRY(vkWaitForFences(device_, 1, &immediate_fence_, VK_TRUE, UINT64_MAX), false);
  vkResetFences(device_, 1, &immediate_fence_);
  vkFreeCommandBuffers(device_, immediate_pool_, 1, &cmd);
  return true;
}

void Device::shutdown() {
  if (instance_ == VK_NULL_HANDLE) return;
  if (device_ != VK_NULL_HANDLE) {
    vkDeviceWaitIdle(device_);
    if (immediate_fence_ != VK_NULL_HANDLE) vkDestroyFence(device_, immediate_fence_, nullptr);
    if (immediate_pool_ != VK_NULL_HANDLE) vkDestroyCommandPool(device_, immediate_pool_, nullptr);
    if (allocator_ != nullptr) vmaDestroyAllocator(allocator_);
    vkDestroyDevice(device_, nullptr);
  }
  if (surface_ != VK_NULL_HANDLE) vkDestroySurfaceKHR(instance_, surface_, nullptr);
  if (messenger_ != VK_NULL_HANDLE) vkDestroyDebugUtilsMessengerEXT(instance_, messenger_, nullptr);
  vkDestroyInstance(instance_, nullptr);
  instance_ = VK_NULL_HANDLE;
  device_ = VK_NULL_HANDLE;
  surface_ = VK_NULL_HANDLE;
  messenger_ = VK_NULL_HANDLE;
  allocator_ = nullptr;
  immediate_pool_ = VK_NULL_HANDLE;
  immediate_fence_ = VK_NULL_HANDLE;
  physical_ = VK_NULL_HANDLE;
}

}  // namespace kiln::rhi
