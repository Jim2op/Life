#include "dev_ui.h"

#include <kiln/core/log.h>
#include <kiln/rhi/pipeline.h>

#include <imgui.h>
#include <imgui_impl_sdl3.h>
#include <tracy/Tracy.hpp>

#include <algorithm>
#include <cstdio>
#include <cstring>

namespace kiln::sandbox {

namespace {

struct UiPush {
  float scale[2];
  float translate[2];
  VkDeviceAddress vertices;
  uint32_t texture;
  uint32_t sampler_index;
};
static_assert(sizeof(ImDrawVert) == 20, "shaders/ui.hlsli expects 20-byte ImGui vertices");

struct UiTexture {
  rhi::Image image;
  rhi::BindlessIndex index = rhi::kInvalidBindless;
};

void event_hook(const void* event, void*) { ImGui_ImplSDL3_ProcessEvent(static_cast<const SDL_Event*>(event)); }

}  // namespace

bool DevUi::init(platform::Window& window, rhi::Device& device, rhi::BindlessHeap& bindless, VkFormat color_format,
                 VkFormat depth_format, const char* shader_dir, VkPipelineCache cache) {
  device_ = &device;
  bindless_ = &bindless;
  window_ = &window;
  IMGUI_CHECKVERSION();
  ImGui::CreateContext();
  ImGuiIO& io = ImGui::GetIO();
  io.IniFilename = nullptr;  // no imgui.ini next to the executable
  io.BackendRendererName = "kiln_bindless";
  io.BackendFlags |= ImGuiBackendFlags_RendererHasVtxOffset | ImGuiBackendFlags_RendererHasTextures;
  ImGui::StyleColorsDark();
  ImGui::GetStyle().WindowRounding = 4.0f;
  if (!ImGui_ImplSDL3_InitForVulkan(window.native())) return false;
  window.set_event_hook(&event_hook, nullptr);
  if (!uploader_.init(device, 8u << 20)) return false;

  char vs[600], ps[600];
  std::snprintf(vs, sizeof(vs), "%s/ui.vs.spv", shader_dir);
  std::snprintf(ps, sizeof(ps), "%s/ui.ps.spv", shader_dir);
  if (!rhi::load_spirv(vs, vs_code_) || !rhi::load_spirv(ps, ps_code_)) return false;
  rhi::GraphicsPipelineDesc pd;
  pd.vs = rhi::shader_bytes(vs_code_);
  pd.ps = rhi::shader_bytes(ps_code_);
  pd.color_format = color_format;
  pd.depth_format = depth_format;  // drawn inside the scene pass; no depth test
  pd.cull = VK_CULL_MODE_NONE;
  pd.blend = rhi::BlendMode::Alpha;
  pd.name = "dev ui";
  pipeline_ = rhi::create_graphics_pipeline(device, bindless.layout(), pd, cache);
  ready_ = pipeline_ != VK_NULL_HANDLE;
  return ready_;
}

void DevUi::shutdown() {
  if (!device_) return;
  vkDeviceWaitIdle(device_->device());
  for (ImTextureData* t : ImGui::GetPlatformIO().Textures) {
    if (auto* ut = static_cast<UiTexture*>(t->BackendUserData)) {
      bindless_->remove_sampled_image(ut->index);
      rhi::destroy_image(*device_, ut->image);
      delete ut;
      t->BackendUserData = nullptr;
      t->SetTexID(ImTextureID_Invalid);
      t->SetStatus(ImTextureStatus_Destroyed);
    }
  }
  for (uint32_t s = 0; s < kSlots; ++s) {
    rhi::destroy_buffer(*device_, vertices_[s]);
    rhi::destroy_buffer(*device_, indices_[s]);
  }
  rhi::destroy_pipeline(*device_, pipeline_);
  uploader_.shutdown();
  window_->set_event_hook(nullptr, nullptr);
  ImGui_ImplSDL3_Shutdown();
  ImGui::DestroyContext();
  device_ = nullptr;
}

void DevUi::begin_frame() {
  ImGui_ImplSDL3_NewFrame();
  ImGui::NewFrame();
}

bool DevUi::wants_mouse() const { return ImGui::GetCurrentContext() && ImGui::GetIO().WantCaptureMouse; }
bool DevUi::wants_keyboard() const { return ImGui::GetCurrentContext() && ImGui::GetIO().WantCaptureKeyboard; }

void DevUi::update_textures() {
  for (ImTextureData* t : ImGui::GetPlatformIO().Textures) {
    if (t->Status == ImTextureStatus_OK) continue;
    if (t->Status == ImTextureStatus_WantDestroy && t->UnusedFrames >= static_cast<int>(kSlots)) {
      if (auto* ut = static_cast<UiTexture*>(t->BackendUserData)) {
        vkDeviceWaitIdle(device_->device());
        bindless_->remove_sampled_image(ut->index);
        rhi::destroy_image(*device_, ut->image);
        delete ut;
      }
      t->BackendUserData = nullptr;
      t->SetTexID(ImTextureID_Invalid);
      t->SetStatus(ImTextureStatus_Destroyed);
      continue;
    }
    if (t->Status != ImTextureStatus_WantCreate && t->Status != ImTextureStatus_WantUpdates) continue;
    // Create (or update: re-upload the whole texture; the font atlas changes rarely).
    auto* ut = static_cast<UiTexture*>(t->BackendUserData);
    const VkFormat fmt = t->Format == ImTextureFormat_RGBA32 ? VK_FORMAT_R8G8B8A8_UNORM : VK_FORMAT_R8_UNORM;
    if (!ut) {
      ut = new UiTexture;
      if (!rhi::create_image_2d(*device_, static_cast<uint32_t>(t->Width), static_cast<uint32_t>(t->Height), fmt,
                                VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT, ut->image)) {
        delete ut;
        KILN_LOG_ERROR("devui", "texture %dx%d: image creation failed", t->Width, t->Height);
        continue;
      }
      ut->index = bindless_->add_sampled_image(ut->image.view);
      t->BackendUserData = ut;
      t->SetTexID(static_cast<ImTextureID>(ut->index));
    } else {
      vkDeviceWaitIdle(device_->device());  // the image may be in use by frames in flight
    }
    uploader_.upload_image(ut->image, t->GetPixels(), static_cast<size_t>(t->Width) * t->Height * t->BytesPerPixel);
    uploader_.flush();
    t->SetStatus(ImTextureStatus_OK);
  }
}

void DevUi::end_frame(uint64_t frame) {
  ZoneScopedN("DevUi::end_frame");
  ImGui::Render();
  if (!ready_) return;
  update_textures();
  const ImDrawData* dd = ImGui::GetDrawData();
  const uint32_t s = static_cast<uint32_t>(frame % kSlots);
  draws_[s].clear();
  if (!dd || dd->TotalVtxCount == 0) return;
  display_[0] = dd->DisplaySize.x;
  display_[1] = dd->DisplaySize.y;
  const size_t vbytes = size_t(dd->TotalVtxCount) * sizeof(ImDrawVert), ibytes = size_t(dd->TotalIdxCount) * sizeof(ImDrawIdx);
  // Grow (rarely) by powers of two; the buffers persist, so no per-frame allocation after warm-up.
  auto ensure = [&](rhi::Buffer& b, size_t bytes, VkBufferUsageFlags usage) {
    if (b.buffer != VK_NULL_HANDLE && b.size >= bytes) return true;
    size_t cap = 64 * 1024;
    while (cap < bytes) cap *= 2;
    vkDeviceWaitIdle(device_->device());
    rhi::destroy_buffer(*device_, b);
    return rhi::create_buffer(*device_, cap, usage, rhi::MemoryUsage::Upload, b);
  };
  if (!ensure(vertices_[s], vbytes, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT) ||
      !ensure(indices_[s], ibytes, VK_BUFFER_USAGE_INDEX_BUFFER_BIT))
    return;
  auto* vd = static_cast<ImDrawVert*>(vertices_[s].mapped);
  auto* id = static_cast<ImDrawIdx*>(indices_[s].mapped);
  uint32_t voff = 0, ioff = 0;
  const ImVec2 clip_off = dd->DisplayPos, clip_scale = dd->FramebufferScale;
  for (const ImDrawList* list : dd->CmdLists) {
    std::memcpy(vd + voff, list->VtxBuffer.Data, size_t(list->VtxBuffer.Size) * sizeof(ImDrawVert));
    std::memcpy(id + ioff, list->IdxBuffer.Data, size_t(list->IdxBuffer.Size) * sizeof(ImDrawIdx));
    for (const ImDrawCmd& c : list->CmdBuffer) {
      if (c.UserCallback) continue;
      const float x0 = std::max(0.0f, (c.ClipRect.x - clip_off.x) * clip_scale.x);
      const float y0 = std::max(0.0f, (c.ClipRect.y - clip_off.y) * clip_scale.y);
      const float x1 = (c.ClipRect.z - clip_off.x) * clip_scale.x, y1 = (c.ClipRect.w - clip_off.y) * clip_scale.y;
      if (x1 <= x0 || y1 <= y0) continue;
      Draw d;
      d.index_offset = ioff + c.IdxOffset;
      d.index_count = c.ElemCount;
      d.vertex_offset = voff + c.VtxOffset;
      d.texture = static_cast<uint32_t>(c.GetTexID());
      d.clip = {{static_cast<int32_t>(x0), static_cast<int32_t>(y0)}, {static_cast<uint32_t>(x1 - x0), static_cast<uint32_t>(y1 - y0)}};
      draws_[s].push_back(d);
    }
    voff += static_cast<uint32_t>(list->VtxBuffer.Size);
    ioff += static_cast<uint32_t>(list->IdxBuffer.Size);
  }
  rhi::flush_buffer(*device_, vertices_[s]);
  rhi::flush_buffer(*device_, indices_[s]);
}

void DevUi::draw(VkCommandBuffer cmd, VkExtent2D extent, uint64_t frame) const {
  const uint32_t s = static_cast<uint32_t>(frame % kSlots);
  if (!ready_ || draws_[s].size() == 0) return;
  vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline_);
  const VkViewport vp{0.0f, 0.0f, static_cast<float>(extent.width), static_cast<float>(extent.height), 0.0f, 1.0f};
  vkCmdSetViewport(cmd, 0, 1, &vp);
  vkCmdBindIndexBuffer(cmd, indices_[s].buffer, 0, sizeof(ImDrawIdx) == 2 ? VK_INDEX_TYPE_UINT16 : VK_INDEX_TYPE_UINT32);
  UiPush push{};
  push.scale[0] = 2.0f / display_[0];
  push.scale[1] = 2.0f / display_[1];
  push.translate[0] = push.translate[1] = -1.0f;
  push.vertices = vertices_[s].address;
  push.sampler_index = rhi::BindlessHeap::kLinearClamp;
  for (const Draw& d : draws_[s]) {
    VkRect2D clip = d.clip;
    clip.extent.width = std::min(clip.extent.width, extent.width - std::min<uint32_t>(extent.width, static_cast<uint32_t>(clip.offset.x)));
    clip.extent.height = std::min(clip.extent.height, extent.height - std::min<uint32_t>(extent.height, static_cast<uint32_t>(clip.offset.y)));
    if (clip.extent.width == 0 || clip.extent.height == 0) continue;
    vkCmdSetScissor(cmd, 0, 1, &clip);
    push.texture = d.texture;
    vkCmdPushConstants(cmd, bindless_->layout(), VK_SHADER_STAGE_ALL, 0, sizeof(push), &push);
    vkCmdDrawIndexed(cmd, d.index_count, 1, d.index_offset, static_cast<int32_t>(d.vertex_offset), 0);
  }
}

}  // namespace kiln::sandbox
