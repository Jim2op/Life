// Sandbox: the engine test bed.
//   --frames N         run N frames then exit (0 or absent = run until the window closes)
//   --hidden           do not show the window (automated runs)
//   --screenshot PATH  write the last frame to a PNG
//   --resize-at N      resize the window to 960x540 at frame N (swapchain recreate test)
//   --no-validation    skip the Vulkan validation layer even in debug
//   --camera NAME      start from a camera preset (default, face, body, profile, top)
// Controls: hold the right mouse button to look, WASD/QE to move, Shift to go faster, Esc quits.
// Exit code: 0 ok, 1 init failure, 2 validation errors reported, 3 screenshot failed.
#include <kiln/core/command_line.h>
#include <kiln/core/log.h>
#include <kiln/core/version.h>
#include <kiln/platform/window.h>
#include <kiln/render/camera.h>
#include <kiln/render/frame_graph.h>
#include <kiln/rhi/bindless.h>
#include <kiln/rhi/buffer.h>
#include <kiln/rhi/device.h>
#include <kiln/rhi/image_io.h>
#include <kiln/rhi/swapchain.h>

#include <tracy/Tracy.hpp>

#include <cstdio>
#include <string>

using namespace kiln;

namespace {

void clear_pass(VkCommandBuffer cmd, VkImageView view, VkExtent2D extent) {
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
  // Draws go here once shaders can be compiled (see "Waiting on the Vulkan SDK" in STATUS.md).
  vkCmdEndRendering(cmd);
}

render::FlyInput fly_input(const platform::InputState& in) {
  using platform::Key;
  render::FlyInput f;
  f.move.x = (in.down(Key::D) ? 1.0f : 0.0f) - (in.down(Key::A) ? 1.0f : 0.0f);
  f.move.y = (in.down(Key::E) ? 1.0f : 0.0f) - (in.down(Key::Q) ? 1.0f : 0.0f);
  f.move.z = (in.down(Key::W) ? 1.0f : 0.0f) - (in.down(Key::S) ? 1.0f : 0.0f);
  f.look_x = in.mouse_dx;
  f.look_y = in.mouse_dy;
  f.boost = in.down(Key::LeftShift);
  return f;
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

  rhi::SurfaceSource surface_source;
  surface_source.instance_extensions = platform::Window::vulkan_instance_extensions(&surface_source.extension_count);
  surface_source.create = [](VkInstance instance, VkSurfaceKHR* out, void* user) {
    return static_cast<platform::Window*>(user)->create_vulkan_surface(instance, out);
  };
  surface_source.user = &window;
  rhi::DeviceDesc ddesc;
  ddesc.app_name = "Kiln Sandbox";
#if defined(NDEBUG)
  ddesc.validation = cl.has("--validation");
#else
  ddesc.validation = !cl.has("--no-validation");
#endif
  ddesc.surface = &surface_source;
  rhi::Device device;
  if (!device.init(ddesc)) return 1;

  rhi::Swapchain swapchain;
  rhi::FrameRing frames;
  rhi::BindlessHeap bindless;
  if (!swapchain.init(device, window.width(), window.height(), /*vsync=*/true) || !frames.init(device) ||
      !bindless.init(device))
    return 1;
  render::FrameGraph graph;

  render::Camera camera;
  const std::string_view preset = cl.value("--camera", "default");
  if (!render::camera_preset(preset, camera)) {
    KILN_LOG_WARN("sandbox", "unknown camera preset '%.*s', using default", static_cast<int>(preset.size()), preset.data());
    render::camera_preset("default", camera);
  }

  rhi::Buffer readback;
  bool want_shot = !screenshot.empty();
  bool shot_taken = false;
  VkExtent2D shot_extent{0, 0};
  VkFormat shot_format = VK_FORMAT_UNDEFINED;

  int64_t frame = 0;
  uint32_t recreations = 0;
  while (max_frames <= 0 || frame < max_frames) {
    ZoneScopedN("Frame");
    if (!window.pump_events() || window.input().pressed(platform::Key::Escape)) break;
    const bool looking = window.input().down(platform::MouseButton::Right);
    window.set_relative_mouse(looking);
    if (looking) render::update_fly_camera(camera, fly_input(window.input()), 1.0f / 60.0f);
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
    bindless.begin_frame(frames.frame_number());
    graph.reset();
    const VkExtent2D e = swapchain.extent();
    const render::ResourceId backbuffer = graph.import_image("swapchain", swapchain.image(image), swapchain.view(image),
                                                             swapchain.format(), e, render::Access::None,
                                                             render::Access::Present);
    auto clear = [&](render::PassContext& ctx) { clear_pass(ctx.cmd, ctx.view(backbuffer), ctx.extent(backbuffer)); };
    graph.add_pass("clear", clear).write(backbuffer, render::Access::ColorWrite);

    auto copy = [&](render::PassContext& ctx) {
      VkBufferImageCopy region{};
      region.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
      region.imageExtent = {e.width, e.height, 1};
      vkCmdCopyImageToBuffer(ctx.cmd, ctx.image(backbuffer), VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, readback.buffer, 1,
                             &region);
    };
    if (capture) {
      if (!rhi::create_buffer(device, size_t{e.width} * e.height * 4, VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                              rhi::MemoryUsage::Readback, readback))
        return 3;
      graph.add_pass("screenshot", copy).read(backbuffer, render::Access::TransferSrc).side_effect();
      shot_extent = e;
      shot_format = swapchain.format();
      shot_taken = true;
    }
    if (!graph.compile(&device)) return 1;
    bindless.bind(f->cmd);
    graph.execute(f->cmd);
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
  graph.shutdown(device);
  bindless.shutdown();
  frames.shutdown();
  swapchain.shutdown();
  device.shutdown();
  window.close();
  return exit_code;
}
