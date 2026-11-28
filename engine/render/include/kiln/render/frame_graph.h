#pragma once

#include <kiln/core/array.h>
#include <kiln/rhi/device.h>
#include <kiln/rhi/image.h>

#include <cstdint>

namespace kiln::render {

// How a pass uses an image. Each maps to one layout + stage + access combination.
enum class Access : uint8_t {
  None,          // undefined / don't care (initial state of transients, "no final state" for imports)
  ColorWrite,    // color attachment (load/store/blend)
  DepthWrite,    // depth attachment, read + write
  DepthRead,     // read-only depth (depth test without writes, or sampled)
  ShaderRead,    // sampled in fragment or compute shaders
  StorageRead,   // storage image read
  StorageWrite,  // storage image read/write
  TransferSrc,
  TransferDst,
  Present,
  // Initial state of a swapchain image just acquired: contents undefined, but the acquire semaphore
  // was waited on at color-attachment output, so the first transition must chain to that stage.
  Acquired,
};

struct AccessState {
  VkImageLayout layout;
  VkPipelineStageFlags2 stage;
  VkAccessFlags2 access;        // everything this use touches
  VkAccessFlags2 write_access;  // the subset that writes (what a later barrier must make visible)
};
AccessState state_for(Access a);

using ResourceId = uint32_t;

struct ImageDesc {
  VkFormat format = VK_FORMAT_UNDEFINED;
  VkExtent2D extent{0, 0};
};

// One computed barrier, kept for inspection and tests. pass == FrameGraph::kFinalPass for the
// transitions to imported images' final states.
struct BarrierRecord {
  uint32_t pass;
  ResourceId resource;
  VkImageLayout old_layout, new_layout;
  VkPipelineStageFlags2 src_stage, dst_stage;
  VkAccessFlags2 src_access, dst_access;
  VkImageAspectFlags aspect;
};

class FrameGraph;

struct PassContext {
  VkCommandBuffer cmd;
  const FrameGraph* graph;
  VkImage image(ResourceId id) const;
  VkImageView view(ResourceId id) const;
  VkExtent2D extent(ResourceId id) const;
};

using PassFn = void (*)(PassContext& ctx, void* user);

// Per-frame render graph. Build it each frame (reset, import, create, add passes), compile, then
// execute into a command buffer. The graph:
//  - computes every image barrier and layout transition from the declared accesses (sync2),
//  - culls passes whose outputs nobody uses (unless marked side_effect()),
//  - allocates transient images from a cache that survives across frames.
// Passes run in declaration order. reset() keeps capacity, so steady-state frames don't allocate.
class FrameGraph {
 public:
  static constexpr uint32_t kFinalPass = ~uint32_t{0};

  class PassBuilder {
   public:
    PassBuilder& read(ResourceId id, Access a);
    PassBuilder& write(ResourceId id, Access a);
    PassBuilder& side_effect();

   private:
    friend class FrameGraph;
    PassBuilder(FrameGraph* g, uint32_t pass) : graph_(g), pass_(pass) {}
    FrameGraph* graph_;
    uint32_t pass_;
  };

  FrameGraph() : FrameGraph(core::default_allocator()) {}
  explicit FrameGraph(core::Allocator& allocator);
  ~FrameGraph();
  FrameGraph(const FrameGraph&) = delete;
  FrameGraph& operator=(const FrameGraph&) = delete;

  void reset();

  // An image owned elsewhere (e.g. the swapchain). `initial` is its state on entry; `final` is
  // the state it is left in (Access::None = leave as the last pass used it).
  ResourceId import_image(const char* name, VkImage image, VkImageView view, VkFormat format, VkExtent2D extent,
                          Access initial, Access final);
  // A transient image the graph allocates (and reuses across frames).
  ResourceId create_image(const char* name, const ImageDesc& desc);

  PassBuilder add_pass(const char* name, PassFn fn, void* user);
  template <typename F>
  PassBuilder add_pass(const char* name, F& fn) {  // fn must outlive execute()
    return add_pass(name, &call<F>, &fn);
  }

  // `device` may be nullptr in tests: barriers and culling are computed, transients get no memory.
  bool compile(rhi::Device* device);
  void execute(VkCommandBuffer cmd);
  // Destroys cached transient images. Call before the device is destroyed.
  void shutdown(rhi::Device& device);

  // ---- inspection ----
  const core::Array<BarrierRecord>& barriers() const { return barriers_; }
  uint32_t pass_count() const { return static_cast<uint32_t>(passes_.size()); }
  uint32_t active_pass_count() const;
  bool pass_active(uint32_t pass) const { return passes_[pass].active; }
  VkImageUsageFlags image_usage(ResourceId id) const { return resources_[id].usage; }
  VkImage image(ResourceId id) const { return resources_[id].image; }
  VkImageView view(ResourceId id) const { return resources_[id].view; }
  VkExtent2D extent(ResourceId id) const { return resources_[id].desc.extent; }

 private:
  template <typename F>
  static void call(PassContext& ctx, void* user) {
    (*static_cast<F*>(user))(ctx);
  }

  struct Resource {
    const char* name;
    ImageDesc desc;
    VkImage image;
    VkImageView view;
    bool imported;
    Access initial;
    Access final;
    VkImageUsageFlags usage;
    bool needed;
    int32_t cache_slot;  // transient: index into cache_, -1 if none
  };
  struct Pass {
    const char* name;
    PassFn fn;
    void* user;
    uint32_t first_use;
    uint32_t use_count;
    bool side_effect;
    bool active;
  };
  struct Use {
    ResourceId resource;
    Access access;
    bool write;
  };
  struct CachedImage {
    rhi::Image image;
    VkImageUsageFlags usage;
    bool in_use;
  };

  void add_use(uint32_t pass, ResourceId id, Access a, bool write);
  void cull();
  void compute_barriers();
  bool allocate_transients(rhi::Device& device);

  core::Array<Resource> resources_;
  core::Array<Pass> passes_;
  core::Array<Use> uses_;
  core::Array<BarrierRecord> barriers_;
  core::Array<CachedImage> cache_;
};

}  // namespace kiln::render
