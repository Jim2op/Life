#pragma once

#include <kiln/math/mat.h>

#include <cfloat>

namespace kiln::math {

struct AABB {
  Vec3 min{0, 0, 0};
  Vec3 max{0, 0, 0};

  // Inverted box that any expand() fixes; valid() is false until then.
  static constexpr AABB empty() { return {{FLT_MAX, FLT_MAX, FLT_MAX}, {-FLT_MAX, -FLT_MAX, -FLT_MAX}}; }
  constexpr bool valid() const { return min.x <= max.x && min.y <= max.y && min.z <= max.z; }
  constexpr void expand(Vec3 p) {
    min = math::min(min, p);
    max = math::max(max, p);
  }
  constexpr bool contains(Vec3 p, float eps = 0.0f) const {
    return p.x >= min.x - eps && p.y >= min.y - eps && p.z >= min.z - eps && p.x <= max.x + eps &&
           p.y <= max.y + eps && p.z <= max.z + eps;
  }
  constexpr Vec3 center() const { return (min + max) * 0.5f; }
  constexpr Vec3 extents() const { return (max - min) * 0.5f; }  // half size
  constexpr float surface_area() const {
    const Vec3 d = max - min;
    return 2.0f * (d.x * d.y + d.y * d.z + d.z * d.x);
  }
  constexpr float volume() const {
    const Vec3 d = max - min;
    return d.x * d.y * d.z;
  }
  constexpr Vec3 closest_point(Vec3 p) const { return math::min(math::max(p, min), max); }
  constexpr float distance_sq(Vec3 p) const { return length_sq(closest_point(p) - p); }
};

constexpr bool intersects(const AABB& a, const AABB& b) {
  return a.min.x <= b.max.x && a.max.x >= b.min.x && a.min.y <= b.max.y && a.max.y >= b.min.y &&
         a.min.z <= b.max.z && a.max.z >= b.min.z;
}
constexpr AABB merge(const AABB& a, const AABB& b) { return {min(a.min, b.min), max(a.max, b.max)}; }
// Tight box around `box` transformed by affine `m` (Arvo's method).
AABB transform(const AABB& box, const Mat4& m);

struct Sphere {
  Vec3 center{0, 0, 0};
  float radius = 0;

  constexpr bool contains(Vec3 p) const { return length_sq(p - center) <= radius * radius; }
};

constexpr bool intersects(const Sphere& a, const Sphere& b) {
  const float r = a.radius + b.radius;
  return length_sq(a.center - b.center) <= r * r;
}
constexpr bool intersects(const Sphere& s, const AABB& b) { return b.distance_sq(s.center) <= s.radius * s.radius; }

// Points p with dot(normal, p) + d == 0. distance() is signed (positive on the normal's side) and
// is a true distance when the normal is unit length.
struct Plane {
  Vec3 normal{0, 1, 0};
  float d = 0;

  static Plane from_point_normal(Vec3 point, Vec3 unit_normal) { return {unit_normal, -dot(unit_normal, point)}; }
  // Counter-clockwise a, b, c faces the normal.
  static Plane from_points(Vec3 a, Vec3 b, Vec3 c) { return from_point_normal(a, normalize(cross(b - a, c - a))); }
  constexpr float distance(Vec3 p) const { return dot(normal, p) + d; }
};

inline Plane normalize(const Plane& p) {
  const float inv = 1.0f / length(p.normal);
  return {p.normal * inv, p.d * inv};
}

// `direction` must be unit length for hit distances to be in world units.
struct Ray {
  Vec3 origin{0, 0, 0};
  Vec3 direction{0, 0, -1};

  constexpr Vec3 at(float t) const { return origin + direction * t; }
};

// Each returns true on a hit at distance t >= 0 along the ray (t = 0 if the origin is inside).
bool intersect(const Ray& ray, const Plane& plane, float& t);
bool intersect(const Ray& ray, const Sphere& sphere, float& t);
bool intersect(const Ray& ray, const AABB& box, float& t);

// Six inward-facing, normalized planes: left, right, bottom, top, near, far.
struct Frustum {
  Plane planes[6];

  // From a view-projection matrix built with perspective_rh_zo / ortho_rh_zo (depth in [0, 1]).
  static Frustum from_view_proj(const Mat4& view_proj);
  bool contains(const Sphere& s) const;  // true if inside or intersecting
  bool contains(const AABB& b) const;    // true if inside or intersecting
};

}  // namespace kiln::math
