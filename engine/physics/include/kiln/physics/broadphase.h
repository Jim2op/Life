#pragma once

#include <kiln/core/array.h>
#include <kiln/math/math.h>

#include <cstdint>

namespace kiln::physics {

// Dynamic AABB tree (Box2D-style): surface-area-cost insertion, AVL rotations, fat boxes so slowly
// moving proxies don't re-insert every step. Proxy ids are stable until destroyed.
class DynamicTree {
 public:
  static constexpr uint32_t kNull = ~0u;
  explicit DynamicTree(core::Allocator& allocator = core::default_allocator());

  uint32_t create(const math::AABB& box, uint32_t user);
  void destroy(uint32_t proxy);
  // Re-inserts if `box` left the proxy's fat box; the new fat box is `box` grown by `margin` plus
  // `displacement` (predicted motion). Returns true if the tree changed.
  bool move(uint32_t proxy, const math::AABB& box, float margin, math::Vec3 displacement);

  const math::AABB& fat_box(uint32_t proxy) const { return nodes_[proxy].box; }
  uint32_t user(uint32_t proxy) const { return nodes_[proxy].user; }
  uint32_t height() const { return root_ == kNull ? 0 : nodes_[root_].height; }
  uint32_t proxy_count() const { return proxies_; }

  // fn(proxy) for every proxy whose fat box overlaps `box`. fn returns false to stop.
  template <typename F>
  void query(const math::AABB& box, F&& fn) const;
  // fn(proxy, max_t) -> new max_t (shrink to the hit distance, or keep).
  template <typename F>
  void raycast(math::Vec3 origin, math::Vec3 dir, float max_t, F&& fn) const;

 private:
  struct Node {
    math::AABB box;
    uint32_t parent = kNull;
    uint32_t left = kNull, right = kNull;  // leaf: left == kNull
    uint32_t user = 0;
    int32_t height = 0;  // -1 = free
    bool leaf() const { return left == kNull; }
  };
  uint32_t allocate();
  void release(uint32_t n);
  void insert_leaf(uint32_t leaf);
  void remove_leaf(uint32_t leaf);
  uint32_t balance(uint32_t a);

  core::Array<Node> nodes_;
  uint32_t root_ = kNull;
  uint32_t free_ = kNull;
  uint32_t proxies_ = 0;
};

template <typename F>
void DynamicTree::query(const math::AABB& box, F&& fn) const {
  if (root_ == kNull) return;
  uint32_t stack[128];
  uint32_t sp = 0;
  stack[sp++] = root_;
  while (sp > 0) {
    const uint32_t id = stack[--sp];
    const Node& n = nodes_[id];
    if (!math::intersects(n.box, box)) continue;
    if (n.leaf()) {
      if (!fn(id)) return;
    } else if (sp + 2 <= 128) {
      stack[sp++] = n.right;
      stack[sp++] = n.left;
    }
  }
}

template <typename F>
void DynamicTree::raycast(math::Vec3 origin, math::Vec3 dir, float max_t, F&& fn) const {
  if (root_ == kNull) return;
  uint32_t stack[128];
  uint32_t sp = 0;
  stack[sp++] = root_;
  while (sp > 0) {
    const uint32_t id = stack[--sp];
    const Node& n = nodes_[id];
    float t;
    if (!math::intersect(math::Ray{origin, dir}, n.box, t) || t > max_t) continue;
    if (n.leaf()) {
      max_t = fn(id, max_t);
    } else if (sp + 2 <= 128) {
      stack[sp++] = n.right;
      stack[sp++] = n.left;
    }
  }
}

}  // namespace kiln::physics
