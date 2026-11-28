// Sandbox: the engine test bed.
//   --frames N         run N frames then exit (0 or absent = run until the window closes)
//   --hidden           do not show the window (automated runs)
//   --screenshot PATH  write the last frame to a PNG
//   --resize-at N      resize the window to 960x540 at frame N (swapchain recreate test)
//   --no-validation    skip the Vulkan validation layer even in debug
//   --camera NAME      start from a camera preset (default, face, body, profile, top)
//   --scene NAME       clear, triangle, pbr, character (default pbr; see scenes.h)
//   --demo-script [kick]  character scene: play the fixed shove sequence (or the kick only)
//   --mesh PATH        cooked .kmesh shown in the pbr scene
//   --shaders DIR      SPIR-V folder (default: the build's shaders folder)
//   --compare GOLDEN   with --screenshot: compare with a golden PNG (exit 4 if the mean channel
//                      difference is over 1.5, or over 0.5% of pixels are off by more than 24)
// Controls: hold the right mouse button to look, WASD/QE to move, Shift to go faster, Esc quits.
// Character scene: 1 light / 2 medium / 3 heavy shove, 4 shin kick, 5 random hit, R reset.
// Exit code: 0 ok, 1 init failure, 2 validation errors reported, 3 screenshot failed, 4 golden mismatch.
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
#include <kiln/rhi/pipeline.h>
#include <kiln/rhi/swapchain.h>

#include "scenes.h"

#include <tracy/Tracy.hpp>

#include <cstdio>
#include <string>

using namespace kiln;

namespace {

void scene_pass(VkCommandBuffer cmd, VkImageView view, VkImageView depth, VkExtent2D extent, const sandbox::Scene& scene,
                const render::Camera& camera) {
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
  VkRenderingAttachmentInfo depth_att{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
  if (depth != VK_NULL_HANDLE) {
    depth_att.imageView = depth;
    depth_att.imageLayout = VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL;
    depth_att.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
    depth_att.storeOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
    depth_att.clearValue.depthStencil = {0.0f, 0};  // reverse Z: far = 0
    info.pDepthAttachment = &depth_att;
  }
  vkCmdBeginRendering(cmd, &info);
  scene.draw(cmd, extent, camera);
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
  rhi::PipelineCache pipeline_cache;
  const std::string cache_path = std::string(KILN_SANDBOX_CACHE_DIR) + "/sandbox.pipecache";
  if (!pipeline_cache.init(device, cache_path.c_str())) return 1;
  std::printf("Pipeline cache %s\n", pipeline_cache.loaded_from_disk() ? "loaded from disk" : "empty (first run)");

  sandbox::SceneKind kind = sandbox::SceneKind::Pbr;
  const std::string_view scene_name = cl.value("--scene", "pbr");
  if (!sandbox::parse_scene(scene_name, kind)) {
    KILN_LOG_ERROR("sandbox", "unknown scene '%.*s'", static_cast<int>(scene_name.size()), scene_name.data());
    return 1;
  }
  const std::string shader_dir(cl.value("--shaders", KILN_SANDBOX_SHADER_DIR));
  const std::string mesh_path(cl.value("--mesh", ""));
  sandbox::SceneInit sinit;
  sinit.device = &device;
  sinit.bindless = &bindless;
  sinit.cache = pipeline_cache.handle();
  sinit.color_format = swapchain.format();
  sinit.shader_dir = shader_dir.c_str();
  sinit.mesh_path = mesh_path.c_str();
  sandbox::CharacterDemo demo;
  const bool demo_script = cl.has("--demo-script");
  const int demo_script_id = cl.value("--demo-script", "") == std::string_view("kick") ? 1 : 0;
  if (kind == sandbox::SceneKind::Character) {
    if (!demo.init(1)) return 1;
    sinit.character = &demo;
  }
  sandbox::Scene scene;
  if (!scene.init(sinit, kind)) return 1;
  pipeline_cache.save();

  render::Camera camera;
  const std::string_view preset = cl.value("--camera", "default");
  if (!render::camera_preset(preset, camera)) {
    KILN_LOG_WARN("sandbox", "unknown camera preset '%.*s', using default", static_cast<int>(preset.size()), preset.data());
    render::camera_preset("default", camera);
  }
  if (preset == "default") scene.frame_camera(camera);

  rhi::Buffer readback;
  bool want_shot = !screenshot.empty();
  bool shot_taken = false;
  VkExtent2D shot_extent{0, 0};
  VkFormat shot_format = VK_FORMAT_UNDEFINED;

  int64_t frame = 0;
  uint32_t recreations = 0;
  bool free_camera = false;
  while (max_frames <= 0 || frame < max_frames) {
    ZoneScopedN("Frame");
    if (!window.pump_events() || window.input().pressed(platform::Key::Escape)) break;
    const bool looking = window.input().down(platform::MouseButton::Right);
    window.set_relative_mouse(looking);
    if (looking) render::update_fly_camera(camera, fly_input(window.input()), 1.0f / 60.0f);
    if (frame == resize_at) window.set_size(960, 540);
    if (kind == sandbox::SceneKind::Character) {
      using platform::Key;
      const platform::InputState& in = window.input();
      const math::Vec3 push = camera.forward();
      if (demo_script) demo.run_script(static_cast<uint64_t>(frame), push, demo_script_id);
      if (in.pressed(Key::Num1)) demo.hit(sandbox::DemoHit::Light, push);
      if (in.pressed(Key::Num2)) demo.hit(sandbox::DemoHit::Medium, push);
      if (in.pressed(Key::Num3)) demo.hit(sandbox::DemoHit::Heavy, push);
      if (in.pressed(Key::Num4)) demo.hit(sandbox::DemoHit::Kick, push);
      if (in.pressed(Key::Num5)) demo.hit(sandbox::DemoHit::Random, push);
      if (in.pressed(Key::R)) demo.reset();
      demo.step(push);
      // Follow the character until the user takes the camera (right mouse button).
      if (looking) free_camera = true;
      if (!free_camera) {
        const math::Vec3 focus = demo.focus();
        camera.position = focus + math::Vec3{1.9f, 0.55f, 2.3f};
        camera.look_at(focus);
      }
    }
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
    scene.update(static_cast<uint32_t>(frames.frame_number() % sandbox::Scene::kSlots));
    graph.reset();
    const VkExtent2D e = swapchain.extent();
    const render::ResourceId backbuffer = graph.import_image("swapchain", swapchain.image(image), swapchain.view(image),
                                                             swapchain.format(), e, render::Access::Acquired,
                                                             render::Access::Present);
    render::ResourceId depth = 0;
    const bool use_depth = scene.needs_depth();
    if (use_depth) depth = graph.create_image("depth", {VK_FORMAT_D32_SFLOAT, e});
    auto draw = [&](render::PassContext& ctx) {
      scene_pass(ctx.cmd, ctx.view(backbuffer), use_depth ? ctx.view(depth) : VK_NULL_HANDLE, ctx.extent(backbuffer), scene, camera);
    };
    render::FrameGraph::PassBuilder pass = graph.add_pass("scene", draw);
    pass.write(backbuffer, render::Access::ColorWrite);
    if (use_depth) pass.write(depth, render::Access::DepthWrite);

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
      const std::string golden(cl.value("--compare", ""));
      if (exit_code == 0 && !golden.empty()) {
        core::Array<uint8_t> ref;
        uint32_t gw = 0, gh = 0;
        rhi::ImageDiff diff;
        if (!rhi::read_png(golden.c_str(), ref, gw, gh) || gw != shot_extent.width || gh != shot_extent.height ||
            !rhi::compare_rgba(px, ref.data(), gw, gh, 24, diff)) {
          std::printf("Golden %s: missing or a different size (%ux%u)\n", golden.c_str(), gw, gh);
          exit_code = 4;
        } else {
          const bool match = diff.mean_abs <= 1.5 && diff.over_fraction <= 0.005;
          std::printf("Golden %s: mean difference %.3f, %.3f%% of pixels off by more than 24 -> %s\n", golden.c_str(),
                      diff.mean_abs, diff.over_fraction * 100.0, match ? "MATCH" : "DIFFERENT");
          if (!match) exit_code = 4;
        }
      }
    }
    rhi::destroy_buffer(device, readback);
  }

  std::printf("Ran %lld frames, %u swapchain recreations, validation %s, %u validation errors\n",
              static_cast<long long>(frame), recreations, device.validation_active() ? "on" : "OFF",
              device.validation_errors());
  if (exit_code == 0 && device.validation_errors() > 0) exit_code = 2;
  graph.shutdown(device);
  scene.shutdown();
  demo.shutdown();
  pipeline_cache.shutdown();
  bindless.shutdown();
  frames.shutdown();
  swapchain.shutdown();
  device.shutdown();
  window.close();
  return exit_code;
}
