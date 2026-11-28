#pragma once

// Collision shapes (kiln::physics, our own engine: sub-plan 01 §1). Headless-safe and deterministic.
// Shapes live in body space; a body's transform places them in the world.

#include <kiln/core/array.h>
#include <kiln/math/math.h>

#include <cstdint>

namespace kiln::physics {

using math::Quat;
using math::Vec3;

enum class ShapeType : uint8_t { Sphere, Capsule, Box, ConvexHull, TriangleMesh };

struct Sphere {
  float radius;
};
struct Capsule {  // segment along local Y from -half_height to +half_height, plus radius
  float half_height;
  float radius;
};
struct Box {
  Vec3 half_extents;
};

// A rigid placement (rotation + translation, no scale).
struct Pose {
  Vec3 position{0, 0, 0};
  Quat rotation = Quat::identity();
  Vec3 to_world(Vec3 local) const { return position + math::rotate(rotation, local); }
  Vec3 to_local(Vec3 world) const { return math::rotate(math::conjugate(rotation), world - position); }
  Vec3 dir_to_world(Vec3 d) const { return math::rotate(rotation, d); }
  Vec3 dir_to_local(Vec3 d) const { return math::rotate(math::conjugate(rotation), d); }
};

// A convex shape as GJK sees it: a "core" (point, segment, box or hull) plus a rounding radius.
// Spheres are a point + radius, capsules a segment + radius; distance tests work on the cores and
// subtract the radii, which is fast and robust for rounded shapes.
struct ConvexRef {
  ShapeType type;
  Pose pose;
  float radius = 0.0f;             // rounding (sphere/capsule)
  float half_height = 0.0f;        // capsule core
  Vec3 half_extents{0, 0, 0};      // box
  const Vec3* points = nullptr;    // hull vertices / triangle (body space)
  uint32_t point_count = 0;

  Vec3 support_core(Vec3 world_dir) const;  // farthest core point along a world direction
  Vec3 support(Vec3 world_dir) const;       // including the rounding radius
};

// Triangle mesh for static geometry, with a simple triangle BVH for queries.
class TriangleMesh {
 public:
  explicit TriangleMesh(core::Allocator& allocator = core::default_allocator());
  void build(const Vec3* vertices, uint32_t vertex_count, const uint32_t* indices, uint32_t index_count);
  uint32_t triangle_count() const { return static_cast<uint32_t>(indices_.size() / 3); }
  void triangle(uint32_t t, Vec3 out[3]) const;
  const math::AABB& bounds() const { return bounds_; }
  // Calls fn(triangle_index) for every triangle whose AABB overlaps `box` (body space).
  template <typename F>
  void query(const math::AABB& box, F&& fn) const;

 private:
  struct Node {
    math::AABB box;
    uint32_t first;  // leaf: first triangle in order_; inner: right child (left = this + 1)
    uint16_t count;  // triangles in a leaf, 0 for inner nodes
  };
  uint32_t build_node(uint32_t first, uint32_t count, uint32_t depth);
  core::Array<Vec3> vertices_;
  core::Array<uint32_t> indices_;
  core::Array<uint32_t> order_;
  core::Array<math::AABB> tri_boxes_;
  core::Array<Node> nodes_;
  math::AABB bounds_ = math::AABB::empty();
};

template <typename F>
void TriangleMesh::query(const math::AABB& box, F&& fn) const {
  if (nodes_.empty()) return;
  uint32_t stack[64];
  uint32_t sp = 0;
  stack[sp++] = 0;
  while (sp > 0) {
    const Node& n = nodes_[stack[--sp]];
    if (!math::intersects(n.box, box)) continue;
    if (n.count > 0) {
      for (uint32_t i = 0; i < n.count; ++i) {
        const uint32_t t = order_[n.first + i];
        if (math::intersects(tri_boxes_[t], box)) fn(t);
      }
    } else if (sp + 2 <= 64) {
      const uint32_t self = static_cast<uint32_t>(&n - nodes_.data());
      stack[sp++] = n.first;
      stack[sp++] = self + 1;
    }
  }
}

// Mass properties for a unit-density shape scaled to `mass`: diagonal inertia in body space.
Vec3 inertia_sphere(float mass, float radius);
Vec3 inertia_box(float mass, Vec3 half_extents);
Vec3 inertia_capsule(float mass, float half_height, float radius);

}  // namespace kiln::physics
