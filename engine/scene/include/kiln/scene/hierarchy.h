#pragma once

#include <kiln/core/array.h>
#include <kiln/core/jobs.h>
#include <kiln/math/math.h>

#include <atomic>
#include <cstdint>

namespace kiln::scene {

struct NodeId {
  uint32_t index = 0;
  uint32_t generation = 0;
  constexpr bool valid() const { return generation != 0; }
  friend constexpr bool operator==(NodeId a, NodeId b) { return a.index == b.index && a.generation == b.generation; }
  friend constexpr bool operator!=(NodeId a, NodeId b) { return !(a == b); }
};

// Parent/child transforms stored as flat arrays sorted by depth (parents always before children).
// update() recomputes world transforms only for dirty nodes and their descendants; each depth level
// is processed with parallel jobs. World transforms are TRS (exact for uniform scale; see
// math::Transform). Entities link to nodes with a component holding a NodeId.
//
// Threading: set_local() on different nodes may run in parallel (e.g. from each_parallel); structural
// calls (create/destroy/set_parent) and update() must not overlap with anything else.
class TransformHierarchy {
 public:
  explicit TransformHierarchy(core::Allocator& allocator = core::default_allocator());

  NodeId create(const math::Transform& local, NodeId parent = {});
  void destroy(NodeId node);  // destroys the whole subtree
  bool alive(NodeId node) const;
  void set_parent(NodeId node, NodeId parent);  // keeps the local transform
  NodeId parent(NodeId node) const;

  void set_local(NodeId node, const math::Transform& local);
  const math::Transform& local(NodeId node) const;
  const math::Transform& world(NodeId node) const;  // as of the last update()
  // Between the world at the last begin_step() and now: render interpolation for a fixed step.
  math::Transform interpolated(NodeId node, float alpha) const;

  void begin_step();  // remember current world transforms as "previous"
  void update(core::JobSystem* jobs = nullptr);

  uint32_t size() const { return live_; }
  uint32_t levels() const { return level_count_; }
  uint32_t last_recomputed() const { return last_recomputed_.load(std::memory_order_relaxed); }

 private:
  struct Node {
    uint32_t slot = 0;
    uint32_t generation = 1;
    int32_t parent = -1;  // node index
    bool alive = false;
    math::Transform pending_local;  // used until the node gets a slot
  };
  uint32_t slot_of(NodeId n) const { return nodes_[n.index].slot; }
  void mark_structure_dirty();  // saves every slot's local into its node, once
  void rebuild_order();
  void process_range(uint32_t begin, uint32_t end);

  core::Array<Node> nodes_;
  core::Array<uint32_t> free_nodes_;
  // Dense, depth-ordered:
  core::Array<math::Transform> local_;
  core::Array<math::Transform> world_;
  core::Array<math::Transform> prev_;
  core::Array<int32_t> parent_slot_;
  core::Array<uint32_t> node_of_slot_;
  core::Array<uint8_t> dirty_;
  core::Array<uint8_t> fresh_;  // first update: also initialise prev_
  core::Array<uint32_t> changed_;  // frame stamp of the last recompute
  core::Array<uint32_t> level_start_;
  uint32_t level_count_ = 0;
  uint32_t live_ = 0;
  uint32_t frame_ = 0;
  std::atomic<uint32_t> last_recomputed_{0};
  bool order_dirty_ = false;
  core::Allocator* alloc_;
};

}  // namespace kiln::scene
