# kiln::rhi: Vulkan render hardware interface. CLIENT_ONLY (the headless server has no GPU).
find_package(volk CONFIG REQUIRED)
find_package(VulkanMemoryAllocator CONFIG REQUIRED)
find_package(Stb REQUIRED)
kiln_add_module(rhi CLIENT_ONLY
  SOURCES
    src/device.cpp
    src/buffer.cpp
    src/image.cpp
    src/swapchain.cpp
    src/image_io.cpp
    src/uploader.cpp
    src/bindless.cpp
    src/pipeline.cpp
    src/gpu_timer.cpp
    src/third_party_impl.cpp
  PUBLIC_DEPS kiln::core volk::volk volk::volk_headers
  DEPS GPUOpen::VulkanMemoryAllocator
)
if(TARGET kiln_rhi)
  target_include_directories(kiln_rhi PRIVATE ${Stb_INCLUDE_DIR})
endif()
