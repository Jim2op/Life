#include <kiln/math/geometry.h>

namespace kiln::math {

AABB transform(const AABB& box, const Mat4& m) {
  const Vec3 c = transform_point(m, box.center());
  const Vec3 e = box.extents();
  const Mat3 r = m.upper3x3();
  const Vec3 new_e = abs(r.cols[0]) * e.x + abs(r.cols[1]) * e.y + abs(r.cols[2]) * e.z;
  return {c - new_e, c + new_e};
}

bool intersect(const Ray& ray, const Plane& plane, float& t) {
  const float denom = dot(plane.normal, ray.direction);
  if (std::fabs(denom) < 1e-8f) return false;
  const float hit = -plane.distance(ray.origin) / denom;
  if (hit < 0.0f) return false;
  t = hit;
  return true;
}

bool intersect(const Ray& ray, const Sphere& sphere, float& t) {
  const Vec3 m = ray.origin - sphere.center;
  const float b = dot(m, ray.direction);
  const float c = dot(m, m) - sphere.radius * sphere.radius;
  if (c > 0.0f && b > 0.0f) return false;  // outside and pointing away
  const float disc = b * b - c;
  if (disc < 0.0f) return false;
  const float hit = -b - std::sqrt(disc);
  t = hit < 0.0f ? 0.0f : hit;
  return true;
}

bool intersect(const Ray& ray, const AABB& box, float& t) {
  float t_min = 0.0f;
  float t_max = FLT_MAX;
  for (int i = 0; i < 3; ++i) {
    const float o = ray.origin[i], d = ray.direction[i];
    if (std::fabs(d) < 1e-12f) {
      if (o < box.min[i] || o > box.max[i]) return false;  // parallel and outside the slab
      continue;
    }
    const float inv = 1.0f / d;
    float t0 = (box.min[i] - o) * inv;
    float t1 = (box.max[i] - o) * inv;
    if (t0 > t1) {
      const float tmp = t0;
      t0 = t1;
      t1 = tmp;
    }
    t_min = t0 > t_min ? t0 : t_min;
    t_max = t1 < t_max ? t1 : t_max;
    if (t_min > t_max) return false;
  }
  t = t_min;
  return true;
}

namespace {
Plane plane_from(const Vec4& v) { return normalize(Plane{v.xyz(), v.w}); }
}  // namespace

Frustum Frustum::from_view_proj(const Mat4& m) {
  const Vec4 r0 = m.row(0), r1 = m.row(1), r2 = m.row(2), r3 = m.row(3);
  Frustum f;
  f.planes[0] = plane_from(r3 + r0);  // left
  f.planes[1] = plane_from(r3 - r0);  // right
  f.planes[2] = plane_from(r3 + r1);  // bottom
  f.planes[3] = plane_from(r3 - r1);  // top
  f.planes[4] = plane_from(r2);       // near (depth >= 0)
  f.planes[5] = plane_from(r3 - r2);  // far (depth <= 1)
  return f;
}

bool Frustum::contains(const Sphere& s) const {
  for (const Plane& p : planes) {
    if (p.distance(s.center) < -s.radius) return false;
  }
  return true;
}

bool Frustum::contains(const AABB& b) const {
  for (const Plane& p : planes) {
    // The box corner furthest along the plane normal.
    const Vec3 v{p.normal.x >= 0 ? b.max.x : b.min.x, p.normal.y >= 0 ? b.max.y : b.min.y,
                 p.normal.z >= 0 ? b.max.z : b.min.z};
    if (p.distance(v) < 0.0f) return false;
  }
  return true;
}

}  // namespace kiln::math
