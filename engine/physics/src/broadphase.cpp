#include <kiln/core/assert.h>
#include <kiln/physics/broadphase.h>

namespace kiln::physics {

using namespace math;

DynamicTree::DynamicTree(core::Allocator& a) : nodes_(a) {}

uint32_t DynamicTree::allocate() {
  if (free_ != kNull) {
    const uint32_t n = free_;
    free_ = nodes_[n].parent;
    nodes_[n] = Node{};
    return n;
  }
  nodes_.push_back(Node{});
  return static_cast<uint32_t>(nodes_.size() - 1);
}

void DynamicTree::release(uint32_t n) {
  nodes_[n].parent = free_;
  nodes_[n].height = -1;
  free_ = n;
}

uint32_t DynamicTree::create(const AABB& box, uint32_t user) {
  const uint32_t leaf = allocate();
  nodes_[leaf].box = box;
  nodes_[leaf].user = user;
  nodes_[leaf].height = 0;
  insert_leaf(leaf);
  ++proxies_;
  return leaf;
}

void DynamicTree::destroy(uint32_t proxy) {
  remove_leaf(proxy);
  release(proxy);
  --proxies_;
}

bool DynamicTree::move(uint32_t proxy, const AABB& box, float margin, Vec3 displacement) {
  if (nodes_[proxy].box.contains(box.min) && nodes_[proxy].box.contains(box.max)) return false;
  remove_leaf(proxy);
  AABB fat{box.min - Vec3::splat(margin), box.max + Vec3::splat(margin)};
  const Vec3 d = displacement * 2.0f;  // predict a little ahead
  for (int i = 0; i < 3; ++i) {
    if (d[i] < 0) fat.min[i] += d[i];
    else fat.max[i] += d[i];
  }
  nodes_[proxy].box = fat;
  insert_leaf(proxy);
  return true;
}

void DynamicTree::insert_leaf(uint32_t leaf) {
  if (root_ == kNull) {
    root_ = leaf;
    nodes_[leaf].parent = kNull;
    return;
  }
  // Find the best sibling by surface-area cost.
  const AABB box = nodes_[leaf].box;
  uint32_t index = root_;
  while (!nodes_[index].leaf()) {
    const uint32_t l = nodes_[index].left, r = nodes_[index].right;
    const float area = nodes_[index].box.surface_area();
    const float combined = merge(nodes_[index].box, box).surface_area();
    const float cost = 2.0f * combined;
    const float inherit = 2.0f * (combined - area);
    auto child_cost = [&](uint32_t c) {
      const AABB m = merge(box, nodes_[c].box);
      return nodes_[c].leaf() ? m.surface_area() + inherit : (m.surface_area() - nodes_[c].box.surface_area()) + inherit;
    };
    const float cl = child_cost(l), cr = child_cost(r);
    if (cost < cl && cost < cr) break;
    index = cl <= cr ? l : r;  // deterministic tie-break
  }
  const uint32_t sibling = index;
  const uint32_t old_parent = nodes_[sibling].parent;
  const uint32_t parent = allocate();
  nodes_[parent].parent = old_parent;
  nodes_[parent].box = merge(box, nodes_[sibling].box);
  nodes_[parent].height = nodes_[sibling].height + 1;
  nodes_[parent].left = sibling;
  nodes_[parent].right = leaf;
  nodes_[sibling].parent = parent;
  nodes_[leaf].parent = parent;
  if (old_parent == kNull) {
    root_ = parent;
  } else if (nodes_[old_parent].left == sibling) {
    nodes_[old_parent].left = parent;
  } else {
    nodes_[old_parent].right = parent;
  }
  // Walk back up, fixing heights and boxes.
  for (uint32_t i = nodes_[leaf].parent; i != kNull; i = nodes_[i].parent) {
    i = balance(i);
    const uint32_t l = nodes_[i].left, r = nodes_[i].right;
    nodes_[i].height = 1 + (nodes_[l].height > nodes_[r].height ? nodes_[l].height : nodes_[r].height);
    nodes_[i].box = merge(nodes_[l].box, nodes_[r].box);
  }
}

void DynamicTree::remove_leaf(uint32_t leaf) {
  if (leaf == root_) {
    root_ = kNull;
    return;
  }
  const uint32_t parent = nodes_[leaf].parent;
  const uint32_t grand = nodes_[parent].parent;
  const uint32_t sibling = nodes_[parent].left == leaf ? nodes_[parent].right : nodes_[parent].left;
  if (grand != kNull) {
    if (nodes_[grand].left == parent) nodes_[grand].left = sibling;
    else nodes_[grand].right = sibling;
    nodes_[sibling].parent = grand;
    release(parent);
    for (uint32_t i = grand; i != kNull; i = nodes_[i].parent) {
      i = balance(i);
      const uint32_t l = nodes_[i].left, r = nodes_[i].right;
      nodes_[i].box = merge(nodes_[l].box, nodes_[r].box);
      nodes_[i].height = 1 + (nodes_[l].height > nodes_[r].height ? nodes_[l].height : nodes_[r].height);
    }
  } else {
    root_ = sibling;
    nodes_[sibling].parent = kNull;
    release(parent);
  }
}

// AVL rotation (Box2D b2DynamicTree::Balance). Returns the new subtree root.
uint32_t DynamicTree::balance(uint32_t iA) {
  Node& A = nodes_[iA];
  if (A.leaf() || A.height < 2) return iA;
  const uint32_t iB = A.left, iC = A.right;
  const int32_t bal = nodes_[iC].height - nodes_[iB].height;
  auto rotate_up = [&](uint32_t iX, uint32_t iY, bool x_is_right) {  // promote X (child of A); Y = other child
    Node& X = nodes_[iX];
    const uint32_t iF = X.left, iG = X.right;
    X.left = iA;
    X.parent = nodes_[iA].parent;
    nodes_[iA].parent = iX;
    if (X.parent != kNull) {
      if (nodes_[X.parent].left == iA) nodes_[X.parent].left = iX;
      else nodes_[X.parent].right = iX;
    } else {
      root_ = iX;
    }
    const bool f_taller = nodes_[iF].height > nodes_[iG].height;
    const uint32_t keep = f_taller ? iF : iG, give = f_taller ? iG : iF;
    X.right = keep;
    if (x_is_right) nodes_[iA].right = give;
    else nodes_[iA].left = give;
    nodes_[give].parent = iA;
    nodes_[iA].box = merge(nodes_[iY].box, nodes_[give].box);
    X.box = merge(nodes_[iA].box, nodes_[keep].box);
    nodes_[iA].height = 1 + (nodes_[iY].height > nodes_[give].height ? nodes_[iY].height : nodes_[give].height);
    X.height = 1 + (nodes_[iA].height > nodes_[keep].height ? nodes_[iA].height : nodes_[keep].height);
    return iX;
  };
  if (bal > 1) return rotate_up(iC, iB, true);
  if (bal < -1) return rotate_up(iB, iC, false);
  return iA;
}

}  // namespace kiln::physics
