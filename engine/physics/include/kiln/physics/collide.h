#pragma once

// Narrowphase: closest points, penetration and contact manifolds between convex shapes.

#include <kiln/physics/shapes.h>

namespace kiln::physics {

struct ContactPoint {
  Vec3 position_a;   // on A's surface (world)
  Vec3 position_b;   // on B's surface (world)
  float separation;  // negative = penetration depth
  uint32_t feature;  // stable id for matching across frames (warm starting)
};

// Up to 4 points with one shared normal pointing from A to B.
struct Manifold {
  Vec3 normal{0, 1, 0};
  ContactPoint points[4];
  uint32_t count = 0;
};

// GJK distance between the cores of two convex shapes. Returns false if the cores overlap.
// On success, `ca`/`cb` are the closest core points and the return distance is core-to-core.
bool gjk_distance(const ConvexRef& a, const ConvexRef& b, Vec3& ca, Vec3& cb, float& distance);

// Penetration (EPA) for overlapping full shapes: normal from A to B and depth > 0.
bool epa_penetration(const ConvexRef& a, const ConvexRef& b, Vec3& normal, float& depth, Vec3& pa, Vec3& pb);

// Contact generation for any pair of convex shapes (boxes get full SAT + clipping manifolds).
// Points are produced when separation < `margin` (speculative contacts). Returns true if any.
bool collide(const ConvexRef& a, const ConvexRef& b, float margin, Manifold& out);

// Time of impact for A moving by `delta` (translation only) against static B: earliest fraction
// t in [0, 1] where the shapes come within `tolerance`. Conservative advancement on GJK distance.
bool time_of_impact(const ConvexRef& a, Vec3 delta, const ConvexRef& b, float tolerance, float& t);

// Ray vs convex shape in world space. `t` is the distance along the (unit) direction.
bool raycast(const ConvexRef& shape, Vec3 origin, Vec3 direction, float max_distance, float& t, Vec3& normal);

}  // namespace kiln::physics
