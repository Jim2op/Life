// GPU tests: these create a real Vulkan device (headless, no window). They need a Vulkan 1.3 GPU.
#include <doctest/doctest.h>
#include <kiln/rhi/barrier.h>
#include <kiln/rhi/buffer.h>
#include <kiln/rhi/device.h>
#include <kiln/rhi/image.h>

#include <cstring>
#include <string>

using namespace kiln::rhi;

namespace {
struct GpuFixture {
  Device device;
  GpuFixture() {
    DeviceDesc desc;
    desc.app_name = "kiln_rhi_tests";
    REQUIRE(device.init(desc));
  }
};
}  // namespace

TEST_CASE("rhi: headless device initialises on a Vulkan 1.3 GPU") {
  GpuFixture gpu;
  CHECK(gpu.device.device() != VK_NULL_HANDLE);
  CHECK(gpu.device.queue() != VK_NULL_HANDLE);
  CHECK(gpu.device.allocator() != nullptr);
  CHECK(gpu.device.caps().api_version >= VK_API_VERSION_1_3);
  CHECK(std::strlen(gpu.device.caps().device_name) > 0);
  const std::string summary = std::string("GPU: ") + gpu.device.caps().device_name + ", validation " +
                              (gpu.device.validation_active() ? "on" : "OFF (SDK missing)") + ", ray query " +
                              (gpu.device.caps().ray_query ? "yes" : "no") + ", mesh shader " +
                              (gpu.device.caps().mesh_shader ? "yes" : "no");
  MESSAGE(summary);
}

TEST_CASE("rhi: mapped buffers round-trip data through a GPU copy") {
  GpuFixture gpu;
  Device& d = gpu.device;
  constexpr size_t kSize = 1 << 20;
  Buffer upload, gpu_buf, readback;
  REQUIRE(create_buffer(d, kSize, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, MemoryUsage::Upload, upload));
  REQUIRE(create_buffer(d, kSize, VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT |
                                     VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT,
                        MemoryUsage::GpuOnly, gpu_buf));
  REQUIRE(create_buffer(d, kSize, VK_BUFFER_USAGE_TRANSFER_DST_BIT, MemoryUsage::Readback, readback));
  REQUIRE(upload.mapped != nullptr);
  REQUIRE(readback.mapped != nullptr);
  CHECK(gpu_buf.address != 0);

  auto* src = static_cast<uint32_t*>(upload.mapped);
  for (uint32_t i = 0; i < kSize / 4; ++i) src[i] = i * 2654435761u;
  flush_buffer(d, upload);
  REQUIRE(d.immediate([&](VkCommandBuffer cmd) {
    VkBufferCopy region{0, 0, kSize};
    vkCmdCopyBuffer(cmd, upload.buffer, gpu_buf.buffer, 1, &region);
    VkMemoryBarrier2 mb{VK_STRUCTURE_TYPE_MEMORY_BARRIER_2};
    mb.srcStageMask = VK_PIPELINE_STAGE_2_COPY_BIT;
    mb.srcAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT;
    mb.dstStageMask = VK_PIPELINE_STAGE_2_COPY_BIT;
    mb.dstAccessMask = VK_ACCESS_2_TRANSFER_READ_BIT;
    VkDependencyInfo dep{VK_STRUCTURE_TYPE_DEPENDENCY_INFO};
    dep.memoryBarrierCount = 1;
    dep.pMemoryBarriers = &mb;
    vkCmdPipelineBarrier2(cmd, &dep);
    vkCmdCopyBuffer(cmd, gpu_buf.buffer, readback.buffer, 1, &region);
  }));
  invalidate_buffer(d, readback);
  CHECK(std::memcmp(upload.mapped, readback.mapped, kSize) == 0);
  destroy_buffer(d, upload);
  destroy_buffer(d, gpu_buf);
  destroy_buffer(d, readback);
  CHECK(d.validation_errors() == 0);
}

TEST_CASE("rhi: dynamic rendering clears an offscreen image to the expected colour") {
  GpuFixture gpu;
  Device& d = gpu.device;
  constexpr uint32_t kW = 64, kH = 32;
  Image target;
  REQUIRE(create_image_2d(d, kW, kH, VK_FORMAT_R8G8B8A8_UNORM,
                          VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT, target));
  Buffer readback;
  REQUIRE(create_buffer(d, kW * kH * 4, VK_BUFFER_USAGE_TRANSFER_DST_BIT, MemoryUsage::Readback, readback));

  REQUIRE(d.immediate([&](VkCommandBuffer cmd) {
    transition(cmd, {target.image, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                     VK_PIPELINE_STAGE_2_NONE, VK_ACCESS_2_NONE, VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
                     VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT});
    VkRenderingAttachmentInfo color{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
    color.imageView = target.view;
    color.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    color.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
    color.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    color.clearValue.color = {{0.25f, 0.5f, 0.75f, 1.0f}};
    VkRenderingInfo info{VK_STRUCTURE_TYPE_RENDERING_INFO};
    info.renderArea = {{0, 0}, {kW, kH}};
    info.layerCount = 1;
    info.colorAttachmentCount = 1;
    info.pColorAttachments = &color;
    vkCmdBeginRendering(cmd, &info);
    vkCmdEndRendering(cmd);
    transition(cmd, {target.image, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                     VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
                     VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_TRANSFER_READ_BIT});
    VkBufferImageCopy region{};
    region.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    region.imageExtent = {kW, kH, 1};
    vkCmdCopyImageToBuffer(cmd, target.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, readback.buffer, 1, &region);
  }));
  invalidate_buffer(d, readback);
  const auto* px = static_cast<const uint8_t*>(readback.mapped);
  int wrong = 0;
  for (uint32_t i = 0; i < kW * kH; ++i) {
    const uint8_t* p = px + i * 4;
    const bool ok = (p[0] >= 63 && p[0] <= 65) && (p[1] >= 127 && p[1] <= 129) && (p[2] >= 190 && p[2] <= 192) && p[3] == 255;
    wrong += ok ? 0 : 1;
  }
  CHECK(wrong == 0);
  destroy_buffer(d, readback);
  destroy_image(d, target);
  CHECK(d.validation_errors() == 0);
}

TEST_CASE("rhi: device can be created and destroyed repeatedly") {
  for (int i = 0; i < 3; ++i) {
    Device d;
    DeviceDesc desc;
    REQUIRE(d.init(desc));
    d.shutdown();
  }
}

// ---- Uploader ---------------------------------------------------------------------------------
#include <kiln/rhi/uploader.h>

#include <vector>

namespace {
bool read_back_buffer(Device& d, VkBuffer src, size_t size, std::vector<uint8_t>& out) {
  Buffer rb;
  if (!create_buffer(d, size, VK_BUFFER_USAGE_TRANSFER_DST_BIT, MemoryUsage::Readback, rb)) return false;
  const bool ok = d.immediate([&](VkCommandBuffer cmd) {
    VkBufferCopy region{0, 0, size};
    vkCmdCopyBuffer(cmd, src, rb.buffer, 1, &region);
  });
  invalidate_buffer(d, rb);
  out.assign(static_cast<uint8_t*>(rb.mapped), static_cast<uint8_t*>(rb.mapped) + size);
  destroy_buffer(d, rb);
  return ok;
}
}  // namespace

TEST_CASE("rhi: uploader splits a buffer larger than the staging area into chunks") {
  GpuFixture gpu;
  Device& d = gpu.device;
  Uploader up;
  REQUIRE(up.init(d, 1u << 20));  // 1 MB staging
  constexpr size_t kSize = 3'500'000;
  std::vector<uint8_t> data(kSize);
  for (size_t i = 0; i < kSize; ++i) data[i] = static_cast<uint8_t>((i * 7) ^ (i >> 9));
  Buffer dst;
  REQUIRE(create_buffer(d, kSize, VK_BUFFER_USAGE_TRANSFER_DST_BIT | VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
                        MemoryUsage::GpuOnly, dst));
  REQUIRE(up.upload_buffer(dst.buffer, 0, data.data(), kSize));
  REQUIRE(up.flush());
  CHECK(up.flush_count() >= 4);  // 3.5 MB through 1 MB of staging
  std::vector<uint8_t> back;
  REQUIRE(read_back_buffer(d, dst.buffer, kSize, back));
  CHECK(back == data);
  destroy_buffer(d, dst);
  up.shutdown();
  CHECK(d.validation_errors() == 0);
}

TEST_CASE("rhi: uploader batches many small uploads into one submit") {
  GpuFixture gpu;
  Device& d = gpu.device;
  Uploader up;
  REQUIRE(up.init(d, 1u << 20));
  Buffer dst;
  REQUIRE(create_buffer(d, 64 * 1024, VK_BUFFER_USAGE_TRANSFER_DST_BIT | VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
                        MemoryUsage::GpuOnly, dst));
  std::vector<uint8_t> expected(64 * 1024);
  for (uint32_t i = 0; i < 256; ++i) {
    uint8_t block[256];
    for (uint32_t j = 0; j < 256; ++j) block[j] = static_cast<uint8_t>(i + j);
    std::memcpy(expected.data() + i * 256, block, 256);
    REQUIRE(up.upload_buffer(dst.buffer, i * 256, block, 256));
  }
  REQUIRE(up.flush());
  CHECK(up.flush_count() == 1);
  std::vector<uint8_t> back;
  REQUIRE(read_back_buffer(d, dst.buffer, expected.size(), back));
  CHECK(back == expected);
  destroy_buffer(d, dst);
  up.shutdown();
}

TEST_CASE("rhi: uploader fills an image and leaves it shader-readable") {
  GpuFixture gpu;
  Device& d = gpu.device;
  Uploader up;
  REQUIRE(up.init(d, 1u << 20));
  constexpr uint32_t kW = 256, kH = 128;
  std::vector<uint8_t> pixels(kW * kH * 4);
  for (uint32_t i = 0; i < kW * kH; ++i) {
    pixels[i * 4 + 0] = static_cast<uint8_t>(i % kW);
    pixels[i * 4 + 1] = static_cast<uint8_t>(i / kW);
    pixels[i * 4 + 2] = 77;
    pixels[i * 4 + 3] = 255;
  }
  Image img;
  REQUIRE(create_image_2d(d, kW, kH, VK_FORMAT_R8G8B8A8_UNORM,
                          VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_SAMPLED_BIT, img));
  REQUIRE(up.upload_image(img, pixels.data(), pixels.size()));
  REQUIRE(up.flush());

  Buffer rb;
  REQUIRE(create_buffer(d, pixels.size(), VK_BUFFER_USAGE_TRANSFER_DST_BIT, MemoryUsage::Readback, rb));
  REQUIRE(d.immediate([&](VkCommandBuffer cmd) {
    transition(cmd, {img.image, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                     VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, VK_ACCESS_2_NONE, VK_PIPELINE_STAGE_2_COPY_BIT,
                     VK_ACCESS_2_TRANSFER_READ_BIT});
    VkBufferImageCopy region{};
    region.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    region.imageExtent = {kW, kH, 1};
    vkCmdCopyImageToBuffer(cmd, img.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, rb.buffer, 1, &region);
  }));
  invalidate_buffer(d, rb);
  CHECK(std::memcmp(rb.mapped, pixels.data(), pixels.size()) == 0);
  destroy_buffer(d, rb);
  destroy_image(d, img);
  up.shutdown();
  CHECK(d.validation_errors() == 0);
}

// ---- Bindless heap ----------------------------------------------------------------------------
#include <kiln/rhi/bindless.h>

#include <set>

TEST_CASE("rhi: bindless heap creates one set, a shared layout and default samplers") {
  GpuFixture gpu;
  BindlessHeap heap;
  REQUIRE(heap.init(gpu.device));
  CHECK(heap.set() != VK_NULL_HANDLE);
  CHECK(heap.layout() != VK_NULL_HANDLE);
  CHECK(heap.capacity(BindlessHeap::kSampledImages) == 16384);
  CHECK(heap.live(BindlessHeap::kSamplers) == 4);
  CHECK(heap.default_sampler(BindlessHeap::kAnisoRepeat) == 3);
  heap.shutdown();
  CHECK(gpu.device.validation_errors() == 0);
}

TEST_CASE("rhi: bindless indices are unique and freed indices wait before reuse") {
  GpuFixture gpu;
  Device& d = gpu.device;
  BindlessHeap heap;
  REQUIRE(heap.init(d, 1024, 16, 64));
  Image img;
  REQUIRE(create_image_2d(d, 4, 4, VK_FORMAT_R8G8B8A8_UNORM, VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_STORAGE_BIT, img));

  std::set<BindlessIndex> seen;
  BindlessIndex first = kInvalidBindless;
  for (int i = 0; i < 1000; ++i) {
    const BindlessIndex idx = heap.add_sampled_image(img.view);
    REQUIRE(idx != kInvalidBindless);
    REQUIRE(seen.insert(idx).second);
    if (i == 0) first = idx;
  }
  CHECK(heap.live(BindlessHeap::kSampledImages) == 1000);

  heap.begin_frame(10);
  heap.remove_sampled_image(first);
  CHECK(heap.live(BindlessHeap::kSampledImages) == 999);
  heap.begin_frame(11);
  CHECK(heap.add_sampled_image(img.view) != first);  // still retiring
  heap.begin_frame(10 + BindlessHeap::kRetireFrames);
  CHECK(heap.add_sampled_image(img.view) == first);  // recycled after kRetireFrames

  const BindlessIndex storage = heap.add_storage_image(img.view);
  CHECK(storage != kInvalidBindless);
  heap.remove_storage_image(storage);

  vkDeviceWaitIdle(d.device());
  destroy_image(d, img);
  heap.shutdown();
  CHECK(d.validation_errors() == 0);
}

TEST_CASE("rhi: bindless heap reports full instead of overflowing") {
  GpuFixture gpu;
  BindlessHeap heap;
  REQUIRE(heap.init(gpu.device, 8, 8, 8));
  Image img;
  REQUIRE(create_image_2d(gpu.device, 4, 4, VK_FORMAT_R8G8B8A8_UNORM, VK_IMAGE_USAGE_SAMPLED_BIT, img));
  for (int i = 0; i < 8; ++i) REQUIRE(heap.add_sampled_image(img.view) != kInvalidBindless);
  CHECK(heap.add_sampled_image(img.view) == kInvalidBindless);
  destroy_image(gpu.device, img);
  heap.shutdown();
}
