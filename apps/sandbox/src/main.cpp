// Sandbox: the engine test bed.
//   --frames N         run N frames then exit (0 or absent = run until the window closes)
//   --hidden           do not show the window (automated runs)
//   --screenshot PATH  write the last frame to a PNG
//   --resize-at N      resize the window to 960x540 at frame N (swapchain recreate test)
//   --no-validation    skip the Vulkan validation layer even in debug
//   --sex N            creator: body sex 0..100 (0 male, 100 female)
//   --camera NAME      start from a camera preset (default, face, body, profile, top; creator: torso, back, hips)
//   --size WxH         window size (default 1280x720)
//   --gpu-time         print the GPU frame time (timestamp queries; average and worst after warm-up)
//   --no-ui            creator scene: no dev GUI (also off with --screenshot unless --ui is given)
//   --still            creator scene: no idle motion (review shots)
//   --scene NAME       clear, triangle, pbr, character (default pbr; see scenes.h)
//   --demo-script [kick]  character scene: play the fixed shove sequence (or the kick only)
//   --mesh PATH        cooked .kmesh shown in the pbr scene
//   --shaders DIR      SPIR-V folder (default: the build's shaders folder)
//   --cooked DIR       body scene: cooked root to stream from (default <repo>/data/cooked/makehuman)
//   --body-mesh / --body-texture PATH   body scene: assets inside the cooked root
//   --hot-reload       body scene: watch cooked files and reload changed ones
//   --swap-texture-at N --swap-from PATH   body scene test: at frame N overwrite the body texture
//                      file with PATH (simulates a re-cook); implies --hot-reload
//   --expect-reload    exit 5 unless the body texture was hot-reloaded
//   --max-work-ms X    exit 6 if any frame's CPU work (streaming + recording + submit) exceeded X
//   --max-stream-ms X  exit 6 if any frame's streaming work (asset manager + GPU assets) exceeded X
//   --compare GOLDEN   with --screenshot: compare with a golden PNG (exit 4 if the mean channel
//                      difference is over 1.5, or over 0.5% of pixels are off by more than 24)
// Creator scene: R random character, O next outfit, L next light, H next hairstyle.
// Controls: hold the right mouse button to look, WASD/QE to move, Shift to go faster, Esc quits.
// Character scene: 1 light / 2 medium / 3 heavy shove, 4 shin kick, 5 random hit, R reset.
// Exit code: 0 ok, 1 init failure, 2 validation errors reported, 3 screenshot failed, 4 golden mismatch.
#include <kiln/asset/manager.h>
#include <kiln/core/command_line.h>
#include <kiln/core/file.h>
#include <kiln/core/jobs.h>
#include <kiln/core/log.h>
#include <kiln/core/version.h>
#include <kiln/rhi/gpu_timer.h>
#include <kiln/platform/window.h>
#include <kiln/render/camera.h>
#include <algorithm>
#include <kiln/character/dna.h>
#include <kiln/core/file.h>
#include <kiln/render/frame_graph.h>
#include <kiln/render/skinning.h>
#include <kiln/render/gpu_assets.h>
#include <kiln/rhi/bindless.h>
#include <kiln/rhi/buffer.h>
#include <kiln/rhi/device.h>
#include <kiln/rhi/image_io.h>
#include <kiln/rhi/pipeline.h>
#include <kiln/rhi/swapchain.h>

#include "creator_panel.h"
#include "dev_ui.h"
#include "scenes.h"

#include <tracy/Tracy.hpp>

#include <chrono>
#include <cstdlib>
#include <cstdio>
#include <string>
#include <vector>

using namespace kiln;

namespace {

void scene_pass(VkCommandBuffer cmd, VkImageView view, VkImageView depth, VkExtent2D extent, const sandbox::Scene& scene,
                const render::Camera& camera, const sandbox::DevUi* ui, uint64_t ui_frame) {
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
  if (ui) ui->draw(cmd, extent, ui_frame);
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
  {  // --size WxH (e.g. 2560x1440 for the budget checks)
    const std::string_view size = cl.value("--size", "");
    const size_t x = size.find('x');
    if (x != std::string_view::npos) {
      const int w = std::atoi(std::string(size.substr(0, x)).c_str()), h = std::atoi(std::string(size.substr(x + 1)).c_str());
      if (w > 0 && h > 0) wdesc.width = static_cast<uint32_t>(w), wdesc.height = static_cast<uint32_t>(h);
    }
  }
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
  // Body scene: asset streaming (M3).
  core::JobSystem jobs;
  asset::AssetManager assets;
  render::GpuAssets gpu;
  const std::string cooked_dir(cl.value("--cooked", KILN_SANDBOX_COOKED_DIR));
  const std::string body_mesh_path(cl.value("--body-mesh", "characters/mh_base.kmesh"));
  const std::string body_tex_path(cl.value("--body-texture", "textures/skin_young_light_male.ktex"));
  const int64_t swap_at = cl.value_int("--swap-texture-at", -1);
  const std::string swap_from(cl.value("--swap-from", ""));
  asset::AssetHandle body_mesh_handle, body_tex_handle;
  const bool streams = kind == sandbox::SceneKind::Body || kind == sandbox::SceneKind::Creator;
  if (streams) {
    if (!jobs.init(core::JobSystem::default_extra_workers(), core::default_allocator()) || !assets.init(cooked_dir.c_str()) ||
        !gpu.init(device, bindless, assets, jobs)) {
      KILN_LOG_ERROR("sandbox", "body scene: cannot stream from %s (cook it: cooker --manifest data/cook_makehuman.json "
                     "--source data/source --out data/cooked/makehuman)", cooked_dir.c_str());
      return 1;
    }
    assets.set_hot_reload(cl.has("--hot-reload") || swap_at >= 0, 0.25);
    sinit.gpu = &gpu;
    sinit.body_mesh = asset::AssetId::from_path(body_mesh_path);
    sinit.body_texture = asset::AssetId::from_path(body_tex_path);
    if (kind == sandbox::SceneKind::Body) body_mesh_handle = assets.request(sinit.body_mesh, asset::Priority::High);
    body_tex_handle = assets.request(sinit.body_texture, asset::Priority::Normal);
  }
  // Creator scene: DNA -> body + skeleton -> GPU skinning (M8a/M5).
  sandbox::CreatorPreview creator;
  const bool creator_idle = !cl.has("--still");
  std::vector<asset::AssetHandle> fabric_handles;
  if (kind == sandbox::SceneKind::Creator) {
    if (!creator.init(device, bindless.layout(), shader_dir.c_str(), pipeline_cache.handle(), cooked_dir.c_str(),
                      std::string(cl.value("--specs", KILN_SANDBOX_SPECS_DIR)).c_str()))
      return 1;
    const std::string dna_path(cl.value("--dna", ""));
    if (!dna_path.empty()) {
      core::Blob b;
      character::CharacterDNA d;
      if (core::read_file(dna_path.c_str(), core::default_allocator(), b) != core::FileError::None ||
          character::dna_from_json(reinterpret_cast<const char*>(b.data()), b.size(), d) != character::DnaError::None) {
        KILN_LOG_ERROR("sandbox", "cannot load DNA %s", dna_path.c_str());
        return 1;
      }
      creator.set_dna(d);
    } else if (cl.has("--dna-seed")) {
      creator.randomize(static_cast<uint64_t>(cl.value_int("--dna-seed", 1)));
    }
    if (cl.has("--hop")) creator.set_hop(true);  // jiggle test hop
    if (cl.has("--no-jiggle")) creator.set_jiggle(false);
    if (cl.has("--sex")) {  // --sex 0..1 overrides the body's sex (review shots of female-only garments)
      character::CharacterDNA d = creator.dna();
      d.sex = std::clamp(static_cast<float>(cl.value_int("--sex", 0)) / 100.0f, 0.0f, 1.0f);
      creator.set_dna(d);
    }
    // --outfit tshirt,jeans,sneakers (ids from data/defs/garments.json)
    const std::string outfit(cl.value("--outfit", ""));
    if (!outfit.empty()) {
      std::vector<std::string> ids;
      size_t start = 0;
      while (start <= outfit.size()) {
        const size_t comma = outfit.find(',', start);
        ids.push_back(outfit.substr(start, comma == std::string::npos ? std::string::npos : comma - start));
        if (comma == std::string::npos) break;
        start = comma + 1;
      }
      std::vector<const char*> ptrs;
      for (const std::string& id : ids) ptrs.push_back(id.c_str());
      if (!creator.set_outfit(ptrs.data(), static_cast<uint32_t>(ptrs.size()))) return 1;
    }
    // Stream every fabric texture the garment library uses (each is a 1K map: a few MB).
    for (uint32_t t = 0; t < creator.texture_count(); ++t) {
      const char* path = creator.texture_path(t);
      if (path[0] == 0) continue;
      fabric_handles.push_back(assets.request(asset::AssetId::from_path(path), asset::Priority::Normal));
    }
    sinit.creator = &creator;
    sinit.hdri_dir = KILN_SANDBOX_HDRI_DIR;
      }
  sandbox::Scene scene;
  if (!scene.init(sinit, kind)) {
    KILN_LOG_ERROR("sandbox", "scene init failed");
    return 1;
  }
  if (kind == sandbox::SceneKind::Creator) {
    const std::string_view light = cl.value("--light", "studio");
    scene.set_light(light == "daylight" ? sandbox::LightPreset::Daylight
                    : light == "night"  ? sandbox::LightPreset::Night
                                        : sandbox::LightPreset::Studio);
  }
  // Dev GUI (creator scene): clothes, hair, lighting and character toggles. Off for screenshot runs
  // (review shots stay clean) and with --no-ui.
  sandbox::DevUi dev_ui;
  const bool dev_ui_on = kind == sandbox::SceneKind::Creator && (screenshot.empty() || cl.has("--ui")) && !cl.has("--no-ui") &&
                         dev_ui.init(window, device, bindless, swapchain.format(), VK_FORMAT_D32_SFLOAT, shader_dir.c_str(),
                                     pipeline_cache.handle());
  pipeline_cache.save();

  render::Camera camera;
  const std::string_view preset = cl.value("--camera", "default");
  const bool creator_close = preset == "torso" || preset == "back" || preset == "hips";  // creator-only close-ups
  if (!creator_close && !render::camera_preset(preset, camera)) {
    KILN_LOG_WARN("sandbox", "unknown camera preset '%.*s', using default", static_cast<int>(preset.size()), preset.data());
    render::camera_preset("default", camera);
  }
  if (preset == "default") scene.frame_camera(camera);
  if (kind == sandbox::SceneKind::Creator && (preset == "face" || preset == "profile")) {
    // Frame this character's face (heights differ by up to half a metre): aim between the eyes.
    const math::Vec3 eyes = creator.eye_centre() + math::Vec3{0.0f, creator.floor_offset(), 0.0f};
    const math::Vec3 target = eyes - math::Vec3{0.0f, 0.035f, 0.0f};
    camera.position = target + (preset == "face" ? math::Vec3{0.0f, 0.02f, 0.62f} : math::Vec3{0.62f, 0.02f, 0.06f});
    camera.look_at(target);
  }
  if (kind == sandbox::SceneKind::Creator && creator_close) {
    // Garment close-ups: chest (torso / back) or hips, front or back, ~1 m away.
    const math::Vec3 eyes = creator.eye_centre() + math::Vec3{0.0f, creator.floor_offset(), 0.0f};
    const math::Vec3 target = eyes - math::Vec3{0.0f, preset == "hips" ? 0.72f : 0.36f, 0.0f};
    camera.position = target + math::Vec3{0.0f, 0.05f, preset == "back" ? -0.95f : 0.95f};
    camera.look_at(target);
  }

  rhi::Buffer readback;
  bool want_shot = !screenshot.empty();
  bool shot_taken = false;
  VkExtent2D shot_extent{0, 0};
  VkFormat shot_format = VK_FORMAT_UNDEFINED;

  int64_t frame = 0;
  uint32_t recreations = 0;
  rhi::GpuTimer gpu_timer;
  if (cl.has("--gpu-time") && !gpu_timer.init(device)) KILN_LOG_WARN("sandbox", "no GPU timestamp support: --gpu-time ignored");
  double gpu_ms_sum = 0.0, gpu_ms_max = 0.0;
  uint32_t gpu_ms_count = 0;
  bool free_camera = false;
  double max_work_ms = 0, max_stream_ms = 0;
  int64_t worst_frame = -1, body_visible_frame = -1, mesh_frame = -1;
  while (max_frames <= 0 || frame < max_frames) {
    ZoneScopedN("Frame");
    if (!window.pump_events() || window.input().pressed(platform::Key::Escape)) break;
    if (dev_ui_on) {
      dev_ui.begin_frame();
      sandbox::creator_panel(creator, scene);
      dev_ui.end_frame(static_cast<uint64_t>(frame));
    }
    const bool ui_mouse = dev_ui_on && dev_ui.wants_mouse(), ui_keys = dev_ui_on && dev_ui.wants_keyboard();
    const bool looking = !ui_mouse && window.input().down(platform::MouseButton::Right);
    window.set_relative_mouse(looking);
    if (looking) render::update_fly_camera(camera, fly_input(window.input()), 1.0f / 60.0f);
    if (frame == resize_at) window.set_size(960, 540);
    // Hot reload test: simulate a re-cook (done by the cooker in its own process, so outside the
    // measured frame work below).
    if (kind == sandbox::SceneKind::Body && frame == swap_at && !swap_from.empty()) {
      // Simulate a re-cook: overwrite the body texture's cooked file (atomic write).
      core::Blob bytes;
      if (core::read_file(swap_from.c_str(), core::default_allocator(), bytes) == core::FileError::None) {
        const std::string target = cooked_dir + "/" + body_tex_path;
        core::write_file(target.c_str(), bytes.data(), bytes.size());
        std::printf("Frame %lld: replaced %s (hot reload test)\n", static_cast<long long>(frame), target.c_str());
      }
    }
    if (kind == sandbox::SceneKind::Creator && !ui_keys && window.input().pressed(platform::Key::R)) {
      static uint64_t next_seed = 1;
      creator.randomize(next_seed++);  // a new random character
    }
    if (kind == sandbox::SceneKind::Creator && !ui_keys && window.input().pressed(platform::Key::O)) creator.next_outfit();
    if (kind == sandbox::SceneKind::Creator && !ui_keys && window.input().pressed(platform::Key::L)) scene.next_light();
    if (kind == sandbox::SceneKind::Creator && !ui_keys && window.input().pressed(platform::Key::H)) creator.next_hair();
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
    if (f == nullptr) {
          return 1;
    }
    uint32_t image = 0;
    const rhi::SwapResult acquired = swapchain.acquire(f->image_available, image);
    if (acquired == rhi::SwapResult::OutOfDate) {
      vkEndCommandBuffer(f->cmd);  // fence was not reset, so the slot stays usable
      swapchain.recreate(window.width(), window.height());
      ++recreations;
      continue;
    }
    if (acquired == rhi::SwapResult::Error) {
          return 1;
    }
    const auto work_start = std::chrono::steady_clock::now();

    const bool last = max_frames > 0 && frame == max_frames - 1;
    const bool capture = want_shot && last && swapchain.can_copy_from();
    bindless.begin_frame(frames.frame_number());
    if (streams) {
      ZoneScopedN("Streaming");
      const auto s0 = std::chrono::steady_clock::now();
      assets.update(1.5);  // streaming budget per frame (ms)
      gpu.update(frames.frame_number());
      const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - s0).count();
      max_stream_ms = ms > max_stream_ms ? ms : max_stream_ms;
      if (mesh_frame < 0 && gpu.mesh(sinit.body_mesh) != nullptr) mesh_frame = frame;
      if (body_visible_frame < 0 && gpu.mesh(sinit.body_mesh) != nullptr && gpu.texture(sinit.body_texture) != rhi::kInvalidBindless)
        body_visible_frame = frame;
    }
    scene.update(static_cast<uint32_t>(frames.frame_number() % sandbox::Scene::kSlots));
    graph.reset();
    const VkExtent2D e = swapchain.extent();
    const render::ResourceId backbuffer = graph.import_image("swapchain", swapchain.image(image), swapchain.view(image),
                                                             swapchain.format(), e, render::Access::Acquired,
                                                             render::Access::Present);
    render::ResourceId depth = 0;
    const bool use_depth = scene.needs_depth();
    if (use_depth) depth = graph.create_image("depth", {VK_FORMAT_D32_SFLOAT, e});
    // Key-light shadow map (creator scene): filled every frame, sampled by the lit pass.
    render::ResourceId shadow = 0;
    if (scene.has_shadow()) {
      shadow = graph.import_image("shadow", scene.shadow_image(), scene.shadow_view(), VK_FORMAT_D32_SFLOAT,
                                  {sandbox::Scene::kShadowSize, sandbox::Scene::kShadowSize}, render::Access::None,
                                  render::Access::None);
      auto shadow_pass = [&](render::PassContext& ctx) {
        VkRenderingAttachmentInfo d{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
        d.imageView = ctx.view(shadow);
        d.imageLayout = VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL;
        d.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
        d.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        d.clearValue.depthStencil = {1.0f, 0};
        VkRenderingInfo info{VK_STRUCTURE_TYPE_RENDERING_INFO};
        info.renderArea = {{0, 0}, {sandbox::Scene::kShadowSize, sandbox::Scene::kShadowSize}};
        info.layerCount = 1;
        info.pDepthAttachment = &d;
        vkCmdBeginRendering(ctx.cmd, &info);
        scene.draw_shadow(ctx.cmd);
        vkCmdEndRendering(ctx.cmd);
      };
      graph.add_pass("shadow", shadow_pass).write(shadow, render::Access::DepthWrite);
    }
    auto draw = [&](render::PassContext& ctx) {
      scene_pass(ctx.cmd, ctx.view(backbuffer), use_depth ? ctx.view(depth) : VK_NULL_HANDLE, ctx.extent(backbuffer), scene, camera,
                 dev_ui_on ? &dev_ui : nullptr, static_cast<uint64_t>(frame));
    };
    render::FrameGraph::PassBuilder pass = graph.add_pass("scene", draw);
    pass.write(backbuffer, render::Access::ColorWrite);
    if (use_depth) pass.write(depth, render::Access::DepthWrite);
    if (scene.has_shadow()) pass.read(shadow, render::Access::DepthRead);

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
    if (!graph.compile(&device)) {
          return 1;
    }
    bindless.bind(f->cmd);
    if (gpu_timer.valid()) {
      double ms = 0.0;
      if (frame >= 10 && gpu_timer.read(frames.frame_number(), ms)) {
        gpu_ms_sum += ms;
        gpu_ms_max = ms > gpu_ms_max ? ms : gpu_ms_max;
        ++gpu_ms_count;
      }
      gpu_timer.begin(f->cmd, frames.frame_number());
    }
    if (kind == sandbox::SceneKind::Creator) {
      const uint32_t slot = static_cast<uint32_t>(frames.frame_number() % render::SkinnedMesh::kFrames);
      creator.update(creator_idle ? static_cast<float>(frame) / 60.0f : 0.0f, slot);
      creator.record(f->cmd, slot);  // skinning compute, before the frame graph's rendering
    }
    graph.execute(f->cmd);
    gpu_timer.end(f->cmd, frames.frame_number());
    if (!frames.submit(*f, swapchain.render_finished(image))) {
          return 1;
    }
    {
      const double work = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - work_start).count();
      if (frame >= 3 && work > max_work_ms) {  // the first frames compile/allocate transients
        max_work_ms = work;
        worst_frame = frame;
      }
    }
    if (swapchain.present(image) == rhi::SwapResult::OutOfDate) {
      swapchain.recreate(window.width(), window.height());
      ++recreations;
    }
    ++frame;
    FrameMark;
  }
  vkDeviceWaitIdle(device.device());
  if (dev_ui_on) dev_ui.shutdown();
  if (gpu_timer.valid()) {
    if (gpu_ms_count > 0)
      std::printf("GPU frame time at %ux%u: avg %.3f ms, max %.3f ms over %u frames\n", window.width(), window.height(),
                  gpu_ms_sum / gpu_ms_count, gpu_ms_max, gpu_ms_count);
    gpu_timer.shutdown();
  }

  int exit_code = 0;
  std::printf("Frame CPU work (streaming + record + submit): max %.3f ms at frame %lld\n", max_work_ms,
              static_cast<long long>(worst_frame));
  if (kind == sandbox::SceneKind::Body) {
    const render::GpuAssetStats gs = gpu.stats();
    std::printf("Streaming: max %.3f ms per frame; mesh ready at frame %lld (load %.2f ms), body textured at frame %lld "
                "(upload %.2f ms); texture reloads %u\n",
                max_stream_ms, static_cast<long long>(mesh_frame), gs.last_mesh_load_ms, static_cast<long long>(body_visible_frame),
                gs.last_texture_upload_ms, gs.texture_reloads);
    if (cl.has("--expect-reload") && gs.texture_reloads == 0) {
      KILN_LOG_ERROR("sandbox", "expected the body texture to hot-reload, it did not");
      exit_code = 5;
    }
  }
  if (cl.has("--max-stream-ms") && max_stream_ms > static_cast<double>(cl.value_int("--max-stream-ms", 0)) && exit_code == 0) {
    KILN_LOG_ERROR("sandbox", "streaming work %.3f ms in one frame exceeded the limit", max_stream_ms);
    exit_code = 6;
  }
  if (cl.has("--max-work-ms") && max_work_ms > static_cast<double>(cl.value_int("--max-work-ms", 0)) && exit_code == 0) {
    KILN_LOG_ERROR("sandbox", "frame CPU work %.3f ms exceeded the limit", max_work_ms);
    exit_code = 6;
  }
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
  creator.shutdown();
  demo.shutdown();
  if (streams) {
    if (kind == sandbox::SceneKind::Body) assets.release(body_mesh_handle);  // the creator scene streams the texture only
    assets.release(body_tex_handle);
    for (const asset::AssetHandle& h : fabric_handles) assets.release(h);
    assets.shutdown();  // runs the unload hooks, so before the GPU side goes away
    gpu.shutdown();
    jobs.shutdown();
  }
  pipeline_cache.shutdown();
  bindless.shutdown();
  frames.shutdown();
  swapchain.shutdown();
  device.shutdown();
  window.close();
  return exit_code;
}
