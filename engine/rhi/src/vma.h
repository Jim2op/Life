#pragma once

// VMA configured to take its Vulkan entry points from volk (no static linking to the loader).
#define VMA_STATIC_VULKAN_FUNCTIONS 0
#define VMA_DYNAMIC_VULKAN_FUNCTIONS 0
#include <kiln/rhi/vulkan.h>

#if defined(_MSC_VER)
#pragma warning(push, 0)
#pragma warning(disable : 4189 4127 4324 4505 4100)
#endif
#include <vma/vk_mem_alloc.h>
#if defined(_MSC_VER)
#pragma warning(pop)
#endif
