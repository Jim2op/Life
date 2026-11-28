#include <kiln/physics/shapes.h>

#include <algorithm>

namespace kiln::physics {

using namespace math;

Vec3 ConvexRef::support_core(Vec3 d) const {
  switch (type) {
    case ShapeType::Sphere: return pose.position;
    case ShapeType::Capsule: {
      const Vec3 axis = pose.dir_to_world(Vec3::unit_y());
      return pose.position + axis * (dot(axis, d) >= 0 ? half_height : -half_height);
    }
    case ShapeType::Box: {
      const Vec3 l = pose.dir_to_local(d);
      return pose.to_world({l.x >= 0 ? half_extents.x : -half_extents.x, l.y >= 0 ? half_extents.y : -half_extents.y,
                            l.z >= 0 ? half_extents.z : -half_extents.z});
    }
    case ShapeType::ConvexHull:
    case ShapeType::TriangleMesh: {  // TriangleMesh: `points` is one triangle
      const Vec3 l = pose.dir_to_local(d);
      uint32_t best = 0;
      float best_d = dot(points[0], l);
      for (uint32_t i = 1; i < point_count; ++i) {
        const float v = dot(points[i], l);
        if (v > best_d) best_d = v, best = i;
      }
      return pose.to_world(points[best]);
    }
  }
  return pose.position;
}

Vec3 ConvexRef::support(Vec3 d) const {
  const Vec3 c = support_core(d);
  return radius > 0 ? c + normalize_or(d, Vec3::unit_y()) * radius : c;
}

// ---- TriangleMesh -----------------------------------------------------------------------------

TriangleMesh::TriangleMesh(core::Allocator& a) : vertices_(a), indices_(a), order_(a), tri_boxes_(a), nodes_(a) {}

void TriangleMesh::triangle(uint32_t t, Vec3 out[3]) const {
  for (int k = 0; k < 3; ++k) out[k] = vertices_[indices_[t * 3 + k]];
}

void TriangleMesh::build(const Vec3* v, uint32_t vc, const uint32_t* idx, uint32_t ic) {
  vertices_.clear();
  indices_.clear();
  for (uint32_t i = 0; i < vc; ++i) vertices_.push_back(v[i]);
  for (uint32_t i = 0; i < ic; ++i) indices_.push_back(idx[i]);
  const uint32_t n = triangle_count();
  tri_boxes_.resize(n);
  order_.resize(n);
  bounds_ = AABB::empty();
  for (uint32_t t = 0; t < n; ++t) {
    AABB b = AABB::empty();
    Vec3 tri[3];
    triangle(t, tri);
    for (const Vec3& p : tri) b.expand(p);
    tri_boxes_[t] = b;
    bounds_ = merge(bounds_, b);
    order_[t] = t;
  }
  nodes_.clear();
  if (n > 0) build_node(0, n, 0);
}

uint32_t TriangleMesh::build_node(uint32_t first, uint32_t count, uint32_t depth) {
  const uint32_t index = static_cast<uint32_t>(nodes_.size());
  nodes_.push_back({});
  AABB box = AABB::empty();
  for (uint32_t i = 0; i < count; ++i) box = merge(box, tri_boxes_[order_[first + i]]);
  if (count <= 4 || depth > 30) {
    nodes_[index] = {box, first, static_cast<uint16_t>(count)};
    return index;
  }
  const Vec3 ext = box.max - box.min;
  const int axis = ext.x > ext.y ? (ext.x > ext.z ? 0 : 2) : (ext.y > ext.z ? 1 : 2);
  uint32_t* begin = order_.data() + first;
  std::nth_element(begin, begin + count / 2, begin + count, [&](uint32_t a, uint32_t b) {
    const float ca = tri_boxes_[a].min[axis] + tri_boxes_[a].max[axis];
    const float cb = tri_boxes_[b].min[axis] + tri_boxes_[b].max[axis];
    return ca != cb ? ca < cb : a < b;  // tie-break: deterministic
  });
  build_node(first, count / 2, depth + 1);  // left child is index + 1
  const uint32_t right = build_node(first + count / 2, count - count / 2, depth + 1);
  nodes_[index] = {box, right, 0};
  return index;
}

// ---- inertia ----------------------------------------------------------------------------------

Vec3 inertia_sphere(float m, float r) {
  const float i = 0.4f * m * r * r;
  return {i, i, i};
}

Vec3 inertia_box(float m, Vec3 h) {
  const Vec3 s = h * 2.0f;
  return Vec3{s.y * s.y + s.z * s.z, s.x * s.x + s.z * s.z, s.x * s.x + s.y * s.y} * (m / 12.0f);
}

Vec3 inertia_capsule(float m, float hh, float r) {
  // Cylinder of height 2*hh plus two hemispheres, mass split by volume.
  const float cyl_v = kPi * r * r * 2.0f * hh, sph_v = 4.0f / 3.0f * kPi * r * r * r;
  const float mc = m * cyl_v / (cyl_v + sph_v), ms = m - mc;
  const float h = 2.0f * hh;
  const float iy = mc * r * r * 0.5f + ms * 0.4f * r * r;
  const float ix = mc * (r * r / 4.0f + h * h / 12.0f) + ms * (0.4f * r * r + hh * hh + 0.375f * r * hh);
  return {ix, iy, ix};
}

}  // namespace kiln::physics
