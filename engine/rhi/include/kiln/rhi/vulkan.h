#pragma once

// Single include point for Vulkan in the engine. volk loads all entry points at run time from the
// system loader (vulkan-1.dll), so there is no link-time dependency on the Vulkan SDK.
#include <volk.h>

#include <kiln/core/log.h>

namespace kiln::rhi {
const char* vk_result_name(VkResult r);
}  // namespace kiln::rhi

// Logs and returns `ret` from the enclosing function if `expr` fails.
#define KILN_VK_TRY(expr, ret)                                                                   \
  do {                                                                                           \
    const VkResult kiln_vk_result_ = (expr);                                                     \
    if (kiln_vk_result_ != VK_SUCCESS) {                                                         \
      KILN_LOG_ERROR("rhi", "%s failed: %s", #expr, ::kiln::rhi::vk_result_name(kiln_vk_result_)); \
      return ret;                                                                                \
    }                                                                                            \
  } while (0)
