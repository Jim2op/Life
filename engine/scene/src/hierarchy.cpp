#include <kiln/core/assert.h>
#include <kiln/scene/hierarchy.h>

#include <tracy/Tracy.hpp>

#include <algorithm>
#include <atomic>

namespace kiln::scene {

using math::Transform;

TransformHierarchy::TransformHierarchy(core::Allocator& a)
    : nodes_(a), free_nodes_(a), local_(a), world_(a), prev_(a), parent_slot_(a), node_of_slot_(a), dirty_(a),
      fresh_(a), changed_(a), level_start_(a), alloc_(&a) {}

bool TransformHierarchy::alive(NodeId n) const {
  return n.index < nodes_.size() && nodes_[n.index].alive && nodes_[n.index].generation == n.generation;
}

NodeId TransformHierarchy::create(const Transform& local, NodeId parent) {
  KILN_ASSERT(!parent.valid() || alive(parent));
  uint32_t index;
  if (!free_nodes_.empty()) {
    index = free_nodes_.back();
    free_nodes_.pop_back();
  } else {
    index = static_cast<uint32_t>(nodes_.size());
    nodes_.push_back({});
  }
  Node& n = nodes_[index];
  n.alive = true;
  n.parent = parent.valid() ? static_cast<int32_t>(parent.index) : -1;
  mark_structure_dirty();
  n.pending_local = local;
  n.slot = ~0u;
  ++live_;
  return {index, n.generation};
}

void TransformHierarchy::destroy(NodeId node) {
  if (!alive(node)) return;
  // Collect the subtree (children reference parents, so scan until no new members appear).
  core::Array<uint32_t> doomed(*alloc_);
  doomed.push_back(node.index);
  bool grew = true;
  while (grew) {
    grew = false;
    for (uint32_t i = 0; i < nodes_.size(); ++i) {
      const Node& n = nodes_[i];
      if (!n.alive || n.parent < 0 || doomed.contains(i)) continue;
      if (doomed.contains(static_cast<uint32_t>(n.parent))) {
        doomed.push_back(i);
        grew = true;
      }
    }
  }
  mark_structure_dirty();
  for (uint32_t i : doomed) {
    Node& n = nodes_[i];
    n.alive = false;
    n.slot = ~0u;
    if (++n.generation == 0) n.generation = 1;
    free_nodes_.push_back(i);
    --live_;
  }
}

void TransformHierarchy::set_parent(NodeId node, NodeId parent) {
  KILN_ASSERT(alive(node) && (!parent.valid() || alive(parent)));
  for (int32_t p = parent.valid() ? static_cast<int32_t>(parent.index) : -1; p >= 0; p = nodes_[p].parent) {
    KILN_ASSERT_MSG(p != static_cast<int32_t>(node.index), "set_parent would create a cycle");
    if (p == static_cast<int32_t>(node.index)) return;
  }
  mark_structure_dirty();
  nodes_[node.index].parent = parent.valid() ? static_cast<int32_t>(parent.index) : -1;
}

void TransformHierarchy::mark_structure_dirty() {
  if (order_dirty_) return;
  for (uint32_t s = 0; s < node_of_slot_.size(); ++s) {
    Node& n = nodes_[node_of_slot_[s]];
    if (n.slot == s) n.pending_local = local_[s];
  }
  order_dirty_ = true;
}

NodeId TransformHierarchy::parent(NodeId node) const {
  if (!alive(node) || nodes_[node.index].parent < 0) return {};
  const uint32_t p = static_cast<uint32_t>(nodes_[node.index].parent);
  return {p, nodes_[p].generation};
}

void TransformHierarchy::set_local(NodeId node, const Transform& local) {
  KILN_ASSERT(alive(node));
  Node& n = nodes_[node.index];
  if (order_dirty_ || n.slot == ~0u) {
    n.pending_local = local;
    return;
  }
  local_[n.slot] = local;
  dirty_[n.slot] = 1;
}

const Transform& TransformHierarchy::local(NodeId node) const {
  const Node& n = nodes_[node.index];
  return (order_dirty_ || n.slot == ~0u) ? n.pending_local : local_[n.slot];
}

const Transform& TransformHierarchy::world(NodeId node) const {
  KILN_ASSERT_MSG(!order_dirty_, "world() before update() after a structural change");
  return world_[slot_of(node)];
}

Transform TransformHierarchy::interpolated(NodeId node, float alpha) const {
  const uint32_t s = slot_of(node);
  return math::lerp(prev_[s], world_[s], alpha);
}

void TransformHierarchy::begin_step() {
  if (order_dirty_) return;  // new layout: prev is initialised by update()
  std::copy(world_.begin(), world_.end(), prev_.begin());
}

void TransformHierarchy::rebuild_order() {
  ZoneScoped;
  // Save current locals/worlds by node, then lay nodes out by (depth, node index): deterministic.
  core::Array<Transform> old_world(*alloc_);
  core::Array<Transform> old_prev(*alloc_);
  old_world.resize(nodes_.size());
  old_prev.resize(nodes_.size());
  core::Array<uint8_t> had_slot(*alloc_);
  had_slot.resize(nodes_.size());
  for (uint32_t s = 0; s < node_of_slot_.size(); ++s) {
    const uint32_t ni = node_of_slot_[s];
    if (ni >= nodes_.size()) continue;
    Node& n = nodes_[ni];
    if (n.slot == s) {
      old_world[ni] = world_[s];
      old_prev[ni] = prev_[s];
      had_slot[ni] = n.alive ? 1 : 0;
    }
  }

  core::Array<uint32_t> depth(*alloc_);
  depth.resize(nodes_.size());
  core::Array<uint32_t> order(*alloc_);
  for (uint32_t i = 0; i < nodes_.size(); ++i) {
    if (!nodes_[i].alive) continue;
    uint32_t d = 0;
    for (int32_t p = nodes_[i].parent; p >= 0; p = nodes_[p].parent) ++d;
    depth[i] = d;
    order.push_back(i);
  }
  std::stable_sort(order.begin(), order.end(), [&](uint32_t a, uint32_t b) { return depth[a] < depth[b]; });

  const uint32_t n = static_cast<uint32_t>(order.size());
  local_.resize(n);
  world_.resize(n);
  prev_.resize(n);
  parent_slot_.resize(n);
  node_of_slot_.resize(n);
  dirty_.resize(n);
  fresh_.resize(n);
  changed_.resize(n);
  level_start_.clear();
  uint32_t current_depth = ~0u;
  for (uint32_t s = 0; s < n; ++s) {
    const uint32_t ni = order[s];
    nodes_[ni].slot = s;
  }
  for (uint32_t s = 0; s < n; ++s) {
    const uint32_t ni = order[s];
    Node& node = nodes_[ni];
    if (depth[ni] != current_depth) {
      current_depth = depth[ni];
      level_start_.push_back(s);
    }
    local_[s] = node.pending_local;
    world_[s] = had_slot[ni] ? old_world[ni] : node.pending_local;
    prev_[s] = had_slot[ni] ? old_prev[ni] : node.pending_local;
    parent_slot_[s] = node.parent >= 0 ? static_cast<int32_t>(nodes_[node.parent].slot) : -1;
    node_of_slot_[s] = ni;
    dirty_[s] = 1;  // structure changed: recompute everything once (cheap; structural edits are rare)
    fresh_[s] = had_slot[ni] ? 0 : 1;
    changed_[s] = 0;
  }
  level_start_.push_back(n);
  level_count_ = static_cast<uint32_t>(level_start_.size()) - 1;
  order_dirty_ = false;
}

void TransformHierarchy::process_range(uint32_t begin, uint32_t end) {
  uint32_t count = 0;
  for (uint32_t s = begin; s < end; ++s) {
    const int32_t p = parent_slot_[s];
    if (!dirty_[s] && !(p >= 0 && changed_[p] == frame_)) continue;
    world_[s] = p >= 0 ? math::combine(world_[p], local_[s]) : local_[s];
    if (fresh_[s]) {
      prev_[s] = world_[s];
      fresh_[s] = 0;
    }
    changed_[s] = frame_;
    dirty_[s] = 0;
    ++count;
  }
  if (count) last_recomputed_.fetch_add(count, std::memory_order_relaxed);
}

void TransformHierarchy::update(core::JobSystem* jobs) {
  ZoneScoped;
  if (order_dirty_) rebuild_order();
  ++frame_;
  if (frame_ == 0) frame_ = 1;
  last_recomputed_.store(0, std::memory_order_relaxed);
  for (uint32_t l = 0; l < level_count_; ++l) {
    const uint32_t begin = level_start_[l], end = level_start_[l + 1];
    if (jobs != nullptr && end - begin >= 4096) {
      auto range = [&](uint32_t b, uint32_t e) { process_range(begin + b, begin + e); };
      jobs->parallel_for(end - begin, 1024, range);
    } else {
      process_range(begin, end);
    }
  }
}

}  // namespace kiln::scene
