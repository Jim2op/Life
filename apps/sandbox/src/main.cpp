// Sandbox: the engine test bed.
//   --frames N         run N frames then exit (0 or absent = run until the window closes)
//   --hidden           do not show the window (automated runs)
//   --screenshot PATH  write the last frame to a PNG
//   --resize-at N      resize the window to 960x540 at frame N (swapchain recreate test)
//   --no-validation    skip the Vulkan validation layer even in debug
// Exit code: 0 ok, 1 init failure, 2 validation errors reported, 3 screenshot failed.
#include <kiln/core/command_line.h>
#include <kiln/core/log.h>
#include <kiln/core/version.h>
#include <kiln/platform/window.h>
#include <kiln/rhi/barrier.h>
#include <kiln/rhi/buffer.h>
#include <kiln/rhi/device.h>
#include <kiln/rhi/image_io.h>
#include <kiln/rhi/swapchain.h>

#include <tracy/Tracy.hpp>

#include <cstdio>
#include <string>

using namespace kiln;

namespace {

void record_clear(VkCommandBuffer cmd, VkImage image, VkImageView view, VkExtent2D extent) {
  rhi::transition(cmd, {image, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                        VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_2_NONE,
                        VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT});
  VkRenderingAttachmentInfo color{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
  color.imageView = view;
  color.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
  color.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
  color.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
  color.clearValue.color = {{0.05f, 0.08f, 0.12f, 1.0f}};  // linear; stored as sRGB
  VkRenderingInfo info{VK_STRUCTURE_TYPE_RENDERING_INFO};
  info.renderArea = {{0, 0}, extent};
  info.layerCount = 1;
  info.colorAttachmentCount = 1;
  info.pColorAttachments = &color;
  vkCmdBeginRendering(cmd, &info);
  // Draws go here from the next M2 task (triangle, then glTF mesh).
  vkCmdEndRendering(cmd);
}

}  // namespace

int main(int argc, char** argv) {
  const core::CommandLine cl{argc, argv};
  const int64_t max_frames = cl.value_int("--frames", 0);
  const int64_t resize_at = cl.value_int("--resize-at", -1);
  const std::string_view screenshot = cl.value("--screenshot");
  std::printf("Kiln sandbox %.*s\n", static_cast<int>(core::version_string().size()), core::version_string().data());

  platform::Window window;
  platform::WindowDesc wdesc;
  wdesc.title = "Kiln Sandbox";
  wdesc.hidden = cl.has("--hidden");
  if (!window.open(wdesc)) return 1;

  const platform::Window::Native native = window.native();
  const rhi::NativeWindow rhi_window{native.window, native.instance};
  rhi::DeviceDesc ddesc;
  ddesc.app_name = "Kiln Sandbox";
#if defined(NDEBUG)
  ddesc.validation = cl.has("--validation");
#else
  ddesc.validation = !cl.has("--no-validation");
#endif
  ddesc.window = &rhi_window;
  rhi::Device device;
  if (!device.init(ddesc)) return 1;

  rhi::Swapchain swapchain;
  rhi::FrameRing frames;
  if (!swapchain.init(device, window.width(), window.height(), /*vsync=*/true) || !frames.init(device)) return 1;

  rhi::Buffer readback;
  bool want_shot = !screenshot.empty();
  bool shot_taken = false;
  VkExtent2D shot_extent{0, 0};
  VkFormat shot_format = VK_FORMAT_UNDEFINED;

  int64_t frame = 0;
  uint32_t recreations = 0;
  while (max_frames <= 0 || frame < max_frames) {
    ZoneScopedN("Frame");
    if (!window.pump_events()) break;
    if (frame == resize_at) window.set_size(960, 540);
    if (window.minimized()) {
      ++frame;
      continue;
    }
    const VkExtent2D ext = swapchain.extent();
    if (ext.width != window.width() || ext.height != window.height()) {
      swapchain.recreate(window.width(), window.height());
      ++recreations;
    }

    rhi::FrameRing::Frame* f = frames.begin();
    if (f == nullptr) return 1;
    uint32_t image = 0;
    const rhi::SwapResult acquired = swapchain.acquire(f->image_available, image);
    if (acquired == rhi::SwapResult::OutOfDate) {
      vkEndCommandBuffer(f->cmd);  // fence was not reset, so the slot stays usable
      swapchain.recreate(window.width(), window.height());
      ++recreations;
      continue;
    }
    if (acquired == rhi::SwapResult::Error) return 1;

    const bool last = max_frames > 0 && frame == max_frames - 1;
    const bool capture = want_shot && last && swapchain.can_copy_from();
    record_clear(f->cmd, swapchain.image(image), swapchain.view(image), swapchain.extent());
    if (capture) {
      const VkExtent2D e = swapchain.extent();
      if (!rhi::create_buffer(device, size_t{e.width} * e.height * 4, VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                              rhi::MemoryUsage::Readback, readback))
        return 3;
      rhi::transition(f->cmd, {swapchain.image(image), VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                               VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
                               VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT, VK_PIPELINE_STAGE_2_COPY_BIT,
                               VK_ACCESS_2_TRANSFER_READ_BIT});
      VkBufferImageCopy region{};
      region.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
      region.imageExtent = {e.width, e.height, 1};
      vkCmdCopyImageToBuffer(f->cmd, swapchain.image(image), VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, readback.buffer, 1,
                             &region);
      rhi::transition(f->cmd, {swapchain.image(image), VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                               VK_IMAGE_LAYOUT_PRESENT_SRC_KHR, VK_PIPELINE_STAGE_2_COPY_BIT,
                               VK_ACCESS_2_TRANSFER_READ_BIT, VK_PIPELINE_STAGE_2_NONE, VK_ACCESS_2_NONE});
      shot_extent = e;
      shot_format = swapchain.format();
      shot_taken = true;
    } else {
      rhi::transition(f->cmd, {swapchain.image(image), VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                               VK_IMAGE_LAYOUT_PRESENT_SRC_KHR, VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
                               VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT, VK_PIPELINE_STAGE_2_NONE, VK_ACCESS_2_NONE});
    }
    if (!frames.submit(*f, swapchain.render_finished(image))) return 1;
    if (swapchain.present(image) == rhi::SwapResult::OutOfDate) {
      swapchain.recreate(window.width(), window.height());
      ++recreations;
    }
    ++frame;
    FrameMark;
  }
  vkDeviceWaitIdle(device.device());

  int exit_code = 0;
  if (want_shot) {
    if (!shot_taken) {
      KILN_LOG_ERROR("sandbox", "screenshot requested but not captured (swapchain can't be copied, or --frames 0)");
      exit_code = 3;
    } else {
      rhi::invalidate_buffer(device, readback);
      auto* px = static_cast<uint8_t*>(readback.mapped);
      const bool bgra = shot_format == VK_FORMAT_B8G8R8A8_SRGB || shot_format == VK_FORMAT_B8G8R8A8_UNORM;
      for (size_t i = 0; bgra && i < size_t{shot_extent.width} * shot_extent.height; ++i) {
        const uint8_t b = px[i * 4];
        px[i * 4] = px[i * 4 + 2];
        px[i * 4 + 2] = b;
      }
      const std::string path(screenshot);
      if (!rhi::write_png(path.c_str(), px, shot_extent.width, shot_extent.height)) exit_code = 3;
      else std::printf("Screenshot %ux%u -> %s\n", shot_extent.width, shot_extent.height, path.c_str());
    }
    rhi::destroy_buffer(device, readback);
  }

  std::printf("Ran %lld frames, %u swapchain recreations, validation %s, %u validation errors\n",
              static_cast<long long>(frame), recreations, device.validation_active() ? "on" : "OFF",
              device.validation_errors());
  if (exit_code == 0 && device.validation_errors() > 0) exit_code = 2;
  frames.shutdown();
  swapchain.shutdown();
  device.shutdown();
  window.close();
  return exit_code;
}
