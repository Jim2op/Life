#include <kiln/core/assert.h>
#include <kiln/render/frame_graph.h>
#include <kiln/rhi/barrier.h>

#include <tracy/Tracy.hpp>

#include <cstring>

namespace kiln::render {

AccessState state_for(Access a) {
  constexpr VkPipelineStageFlags2 kShaders = VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT;
  constexpr VkPipelineStageFlags2 kDepthTests =
      VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT;
  switch (a) {
    case Access::None: return {VK_IMAGE_LAYOUT_UNDEFINED, VK_PIPELINE_STAGE_2_NONE, VK_ACCESS_2_NONE, VK_ACCESS_2_NONE};
    case Access::ColorWrite:
      return {VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
              VK_ACCESS_2_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
              VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT};
    case Access::DepthWrite:
      return {VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL, kDepthTests,
              VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT,
              VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT};
    case Access::DepthRead:
      return {VK_IMAGE_LAYOUT_DEPTH_READ_ONLY_OPTIMAL, kDepthTests | kShaders,
              VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_2_SHADER_SAMPLED_READ_BIT, VK_ACCESS_2_NONE};
    case Access::ShaderRead:
      return {VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, kShaders, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT, VK_ACCESS_2_NONE};
    case Access::StorageRead:
      return {VK_IMAGE_LAYOUT_GENERAL, kShaders, VK_ACCESS_2_SHADER_STORAGE_READ_BIT, VK_ACCESS_2_NONE};
    case Access::StorageWrite:
      return {VK_IMAGE_LAYOUT_GENERAL, kShaders, VK_ACCESS_2_SHADER_STORAGE_READ_BIT | VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT,
              VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT};
    case Access::TransferSrc:
      return {VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_READ_BIT,
              VK_ACCESS_2_NONE};
    case Access::TransferDst:
      return {VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT,
              VK_ACCESS_2_TRANSFER_WRITE_BIT};
    case Access::Present:
      return {VK_IMAGE_LAYOUT_PRESENT_SRC_KHR, VK_PIPELINE_STAGE_2_NONE, VK_ACCESS_2_NONE, VK_ACCESS_2_NONE};
    case Access::Acquired:
      return {VK_IMAGE_LAYOUT_UNDEFINED, VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_2_NONE, VK_ACCESS_2_NONE};
  }
  return {VK_IMAGE_LAYOUT_UNDEFINED, VK_PIPELINE_STAGE_2_NONE, VK_ACCESS_2_NONE, VK_ACCESS_2_NONE};
}

namespace {

bool is_write(Access a) {
  return a == Access::ColorWrite || a == Access::DepthWrite || a == Access::StorageWrite || a == Access::TransferDst;
}

VkImageAspectFlags aspect_for(VkFormat f) {
  switch (f) {
    case VK_FORMAT_D16_UNORM:
    case VK_FORMAT_D32_SFLOAT:
    case VK_FORMAT_X8_D24_UNORM_PACK32: return VK_IMAGE_ASPECT_DEPTH_BIT;
    case VK_FORMAT_D16_UNORM_S8_UINT:
    case VK_FORMAT_D24_UNORM_S8_UINT:
    case VK_FORMAT_D32_SFLOAT_S8_UINT: return VK_IMAGE_ASPECT_DEPTH_BIT | VK_IMAGE_ASPECT_STENCIL_BIT;
    default: return VK_IMAGE_ASPECT_COLOR_BIT;
  }
}

VkImageUsageFlags usage_for(Access a) {
  switch (a) {
    case Access::ColorWrite: return VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
    case Access::DepthWrite: return VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT;
    case Access::DepthRead: return VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
    case Access::ShaderRead: return VK_IMAGE_USAGE_SAMPLED_BIT;
    case Access::StorageRead:
    case Access::StorageWrite: return VK_IMAGE_USAGE_STORAGE_BIT;
    case Access::TransferSrc: return VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
    case Access::TransferDst: return VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    default: return 0;
  }
}

// Synchronisation state of one image while walking the passes.
struct Tracker {
  VkImageLayout layout = VK_IMAGE_LAYOUT_UNDEFINED;
  VkPipelineStageFlags2 write_stage = VK_PIPELINE_STAGE_2_NONE;  // last write
  VkAccessFlags2 write_access = VK_ACCESS_2_NONE;
  VkPipelineStageFlags2 read_stages = VK_PIPELINE_STAGE_2_NONE;  // reads since the last write
  VkPipelineStageFlags2 visible_stages = VK_PIPELINE_STAGE_2_NONE;  // stages that already see the last write
};

}  // namespace

// ---- PassContext / PassBuilder ----------------------------------------------------------------

VkImage PassContext::image(ResourceId id) const { return graph->image(id); }
VkImageView PassContext::view(ResourceId id) const { return graph->view(id); }
VkExtent2D PassContext::extent(ResourceId id) const { return graph->extent(id); }

FrameGraph::PassBuilder& FrameGraph::PassBuilder::read(ResourceId id, Access a) {
  graph_->add_use(pass_, id, a, false);
  return *this;
}
FrameGraph::PassBuilder& FrameGraph::PassBuilder::write(ResourceId id, Access a) {
  graph_->add_use(pass_, id, a, true);
  return *this;
}
FrameGraph::PassBuilder& FrameGraph::PassBuilder::side_effect() {
  graph_->passes_[pass_].side_effect = true;
  return *this;
}

// ---- FrameGraph -------------------------------------------------------------------------------

FrameGraph::FrameGraph(core::Allocator& allocator)
    : resources_(allocator), passes_(allocator), uses_(allocator), barriers_(allocator), cache_(allocator) {}

FrameGraph::~FrameGraph() {
  KILN_ASSERT_MSG(cache_.empty(), "FrameGraph destroyed without shutdown(device): transient images leaked");
}

void FrameGraph::reset() {
  resources_.clear();
  passes_.clear();
  uses_.clear();
  barriers_.clear();
  for (CachedImage& c : cache_) c.in_use = false;
}

ResourceId FrameGraph::import_image(const char* name, VkImage image, VkImageView view, VkFormat format,
                                    VkExtent2D extent, Access initial, Access final) {
  resources_.push_back({name, {format, extent}, image, view, true, initial, final, 0, false, -1});
  return static_cast<ResourceId>(resources_.size() - 1);
}

ResourceId FrameGraph::create_image(const char* name, const ImageDesc& desc) {
  resources_.push_back({name, desc, VK_NULL_HANDLE, VK_NULL_HANDLE, false, Access::None, Access::None, 0, false, -1});
  return static_cast<ResourceId>(resources_.size() - 1);
}

FrameGraph::PassBuilder FrameGraph::add_pass(const char* name, PassFn fn, void* user) {
  passes_.push_back({name, fn, user, static_cast<uint32_t>(uses_.size()), 0, false, false});
  return PassBuilder(this, static_cast<uint32_t>(passes_.size() - 1));
}

void FrameGraph::add_use(uint32_t pass, ResourceId id, Access a, bool write) {
  KILN_ASSERT_MSG(pass + 1 == passes_.size(), "declare a pass's resources before adding the next pass");
  KILN_ASSERT(id < resources_.size());
  uses_.push_back({id, a, write});
  ++passes_[pass].use_count;
}

uint32_t FrameGraph::active_pass_count() const {
  uint32_t n = 0;
  for (const Pass& p : passes_) n += p.active ? 1 : 0;
  return n;
}

void FrameGraph::cull() {
  for (Resource& r : resources_) r.needed = r.imported;  // external images are always outputs
  for (size_t i = passes_.size(); i-- > 0;) {
    Pass& p = passes_[i];
    bool keep = p.side_effect;
    for (uint32_t u = 0; u < p.use_count && !keep; ++u) {
      const Use& use = uses_[p.first_use + u];
      keep = use.write && resources_[use.resource].needed;
    }
    p.active = keep;
    if (!keep) continue;
    for (uint32_t u = 0; u < p.use_count; ++u) resources_[uses_[p.first_use + u].resource].needed = true;
  }
}

void FrameGraph::compute_barriers() {
  // Tracker state per resource lives in a stack buffer for typical graphs, else the heap once.
  constexpr size_t kInline = 128;
  Tracker inline_trackers[kInline];
  core::Array<Tracker> heap_trackers(resources_.allocator());
  Tracker* trackers = inline_trackers;
  if (resources_.size() > kInline) {
    heap_trackers.resize(resources_.size());
    trackers = heap_trackers.data();
  }

  for (size_t r = 0; r < resources_.size(); ++r) {
    Tracker t;
    const Resource& res = resources_[r];
    if (res.imported && res.initial != Access::None) {
      const AccessState s = state_for(res.initial);
      t.layout = s.layout;
      if (is_write(res.initial)) {
        t.write_stage = s.stage;
        t.write_access = s.write_access;
      } else {
        t.read_stages = s.stage;
        t.visible_stages = s.stage;
      }
    } else if (!res.imported) {
      // Transients are pooled and reused every frame (and by frames still in flight on the same
      // queue): the first use must wait for whatever wrote the memory before (WAW on the layout
      // transition). Conservative full dependency; narrowing it per pooled image is a later step.
      t.write_stage = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
      t.write_access = VK_ACCESS_2_MEMORY_WRITE_BIT;
    }
    trackers[r] = t;
  }

  auto apply = [&](uint32_t pass, ResourceId id, Access a, bool write) {
    Tracker& t = trackers[id];
    const AccessState s = state_for(a);
    const bool layout_change = t.layout != s.layout;
    BarrierRecord b{pass, id, t.layout, s.layout, VK_PIPELINE_STAGE_2_NONE, s.stage, VK_ACCESS_2_NONE, s.access,
                    aspect_for(resources_[id].desc.format)};
    bool needed = false;
    if (write || layout_change) {
      // Layout transitions are writes too. Wait for readers (execution only) or for the last writer.
      if (t.read_stages != VK_PIPELINE_STAGE_2_NONE) {
        b.src_stage = t.read_stages;
        b.src_access = VK_ACCESS_2_NONE;
        needed = true;
      } else if (t.write_stage != VK_PIPELINE_STAGE_2_NONE) {
        b.src_stage = t.write_stage;
        b.src_access = t.write_access;
        needed = true;
      }
      needed = needed || layout_change;
    } else if (t.write_stage != VK_PIPELINE_STAGE_2_NONE && (t.visible_stages & s.stage) != s.stage) {
      b.src_stage = t.write_stage;  // read-after-write in the same layout: make the write visible
      b.src_access = t.write_access;
      needed = true;
    }
    if (needed) barriers_.push_back(b);

    t.layout = s.layout;
    if (write) {
      t.write_stage = s.stage;
      t.write_access = s.write_access;
      t.read_stages = VK_PIPELINE_STAGE_2_NONE;
      t.visible_stages = VK_PIPELINE_STAGE_2_NONE;
    } else {
      t.read_stages |= s.stage;
      t.visible_stages |= s.stage;
    }
  };

  for (uint32_t p = 0; p < passes_.size(); ++p) {
    const Pass& pass = passes_[p];
    if (!pass.active) continue;
    for (uint32_t u = 0; u < pass.use_count; ++u) {
      const Use& use = uses_[pass.first_use + u];
      resources_[use.resource].usage |= usage_for(use.access);
      apply(p, use.resource, use.access, use.write);
    }
  }
  for (ResourceId r = 0; r < resources_.size(); ++r) {
    const Resource& res = resources_[r];
    if (res.imported && res.final != Access::None) apply(kFinalPass, r, res.final, false);
  }
}

bool FrameGraph::allocate_transients(rhi::Device& device) {
  for (Resource& res : resources_) {
    if (res.imported || res.usage == 0) continue;
    int32_t slot = -1;
    for (size_t c = 0; c < cache_.size(); ++c) {
      const CachedImage& ci = cache_[c];
      if (!ci.in_use && ci.image.format == res.desc.format && ci.image.extent.width == res.desc.extent.width &&
          ci.image.extent.height == res.desc.extent.height && (ci.usage & res.usage) == res.usage) {
        slot = static_cast<int32_t>(c);
        break;
      }
    }
    if (slot < 0) {
      CachedImage fresh{};
      fresh.usage = res.usage;
      if (!rhi::create_image_2d(device, res.desc.extent.width, res.desc.extent.height, res.desc.format, res.usage,
                                fresh.image)) {
        KILN_LOG_ERROR("render", "frame graph: failed to allocate transient '%s'", res.name);
        return false;
      }
      cache_.push_back(fresh);
      slot = static_cast<int32_t>(cache_.size() - 1);
    }
    cache_[slot].in_use = true;
    res.cache_slot = slot;
    res.image = cache_[slot].image.image;
    res.view = cache_[slot].image.view;
  }
  return true;
}

bool FrameGraph::compile(rhi::Device* device) {
  ZoneScoped;
  barriers_.clear();
  for (Resource& r : resources_) r.usage = 0;
  cull();
  compute_barriers();
  if (device != nullptr && !allocate_transients(*device)) return false;
  return true;
}

void FrameGraph::execute(VkCommandBuffer cmd) {
  ZoneScoped;
  constexpr uint32_t kMaxBatch = 32;
  VkImageMemoryBarrier2 batch[kMaxBatch];
  size_t next_barrier = 0;

  auto flush_barriers_for = [&](uint32_t pass) {
    uint32_t n = 0;
    while (next_barrier < barriers_.size() && barriers_[next_barrier].pass == pass) {
      const BarrierRecord& r = barriers_[next_barrier++];
      VkImageMemoryBarrier2& b = batch[n];
      b = {VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2};
      b.srcStageMask = r.src_stage;
      b.srcAccessMask = r.src_access;
      b.dstStageMask = r.dst_stage;
      b.dstAccessMask = r.dst_access;
      b.oldLayout = r.old_layout;
      b.newLayout = r.new_layout;
      b.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
      b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
      b.image = resources_[r.resource].image;
      b.subresourceRange = {r.aspect, 0, VK_REMAINING_MIP_LEVELS, 0, VK_REMAINING_ARRAY_LAYERS};
      if (++n == kMaxBatch || next_barrier == barriers_.size() || barriers_[next_barrier].pass != pass) {
        VkDependencyInfo dep{VK_STRUCTURE_TYPE_DEPENDENCY_INFO};
        dep.imageMemoryBarrierCount = n;
        dep.pImageMemoryBarriers = batch;
        vkCmdPipelineBarrier2(cmd, &dep);
        n = 0;
      }
    }
  };

  PassContext ctx{cmd, this};
  for (uint32_t p = 0; p < passes_.size(); ++p) {
    const Pass& pass = passes_[p];
    if (!pass.active) continue;
    flush_barriers_for(p);
    ZoneScopedN("Pass");
    ZoneName(pass.name, std::strlen(pass.name));
    pass.fn(ctx, pass.user);
  }
  flush_barriers_for(kFinalPass);
}

void FrameGraph::shutdown(rhi::Device& device) {
  for (CachedImage& c : cache_) rhi::destroy_image(device, c.image);
  cache_.clear();
  reset();
}

}  // namespace kiln::render
