#include <kiln/physics/collide.h>

#include <algorithm>
#include <cmath>
#include <cstring>

namespace kiln::physics {

using namespace math;

namespace {

// ---- GJK ---------------------------------------------------------------------------------------

struct SV {
  Vec3 w, a, b;  // w = a - b
};

struct Simplex {
  SV v[4];
  float bary[4];
  int n = 0;
};

SV support(const ConvexRef& a, const ConvexRef& b, Vec3 d, bool full) {
  const Vec3 pa = full ? a.support(d) : a.support_core(d);
  const Vec3 pb = full ? b.support(-d) : b.support_core(-d);
  return {pa - pb, pa, pb};
}

// Closest point of a triangle to the origin (Ericson 5.1.5), reducing the simplex to the feature.
Vec3 closest_triangle(Simplex& s) {
  const Vec3 A = s.v[0].w, B = s.v[1].w, C = s.v[2].w;
  const Vec3 ab = B - A, ac = C - A, ap = -A;
  const float d1 = dot(ab, ap), d2 = dot(ac, ap);
  if (d1 <= 0 && d2 <= 0) {
    s.n = 1;
    s.bary[0] = 1;
    return A;
  }
  const Vec3 bp = -B;
  const float d3 = dot(ab, bp), d4 = dot(ac, bp);
  if (d3 >= 0 && d4 <= d3) {
    s.v[0] = s.v[1];
    s.n = 1;
    s.bary[0] = 1;
    return B;
  }
  const float vc = d1 * d4 - d3 * d2;
  if (vc <= 0 && d1 >= 0 && d3 <= 0) {
    const float t = d1 / (d1 - d3);
    s.n = 2;
    s.bary[0] = 1 - t;
    s.bary[1] = t;
    return A + ab * t;
  }
  const Vec3 cp = -C;
  const float d5 = dot(ab, cp), d6 = dot(ac, cp);
  if (d6 >= 0 && d5 <= d6) {
    s.v[0] = s.v[2];
    s.n = 1;
    s.bary[0] = 1;
    return C;
  }
  const float vb = d5 * d2 - d1 * d6;
  if (vb <= 0 && d2 >= 0 && d6 <= 0) {
    const float t = d2 / (d2 - d6);
    s.v[1] = s.v[2];
    s.n = 2;
    s.bary[0] = 1 - t;
    s.bary[1] = t;
    return A + ac * t;
  }
  const float va = d3 * d6 - d5 * d4;
  if (va <= 0 && (d4 - d3) >= 0 && (d5 - d6) >= 0) {
    const float t = (d4 - d3) / ((d4 - d3) + (d5 - d6));
    s.v[0] = s.v[1];
    s.v[1] = s.v[2];
    s.n = 2;
    s.bary[0] = 1 - t;
    s.bary[1] = t;
    return B + (C - B) * t;
  }
  const float denom = 1.0f / (va + vb + vc);
  const float v = vb * denom, w = vc * denom;
  s.n = 3;
  s.bary[0] = 1 - v - w;
  s.bary[1] = v;
  s.bary[2] = w;
  return A + ab * v + ac * w;
}

// Returns false if the origin is inside the simplex (overlap).
bool closest(Simplex& s, Vec3& v) {
  switch (s.n) {
    case 1:
      s.bary[0] = 1;
      v = s.v[0].w;
      return true;
    case 2: {
      const Vec3 A = s.v[0].w, B = s.v[1].w, ab = B - A;
      const float denom = dot(ab, ab);
      const float t = denom > 1e-20f ? clamp(-dot(A, ab) / denom, 0.0f, 1.0f) : 0.0f;
      if (t <= 0) {
        s.n = 1;
        s.bary[0] = 1;
        v = A;
      } else if (t >= 1) {
        s.v[0] = s.v[1];
        s.n = 1;
        s.bary[0] = 1;
        v = B;
      } else {
        s.bary[0] = 1 - t;
        s.bary[1] = t;
        v = A + ab * t;
      }
      return true;
    }
    case 3:
      v = closest_triangle(s);
      return true;
    case 4: {
      // Check each face; keep the closest face that separates the origin from the opposite vertex.
      static const int faces[4][4] = {{0, 1, 2, 3}, {0, 2, 3, 1}, {0, 3, 1, 2}, {1, 3, 2, 0}};
      float best = 1e30f;
      Simplex best_s;
      Vec3 best_v{0, 0, 0};
      bool outside = false;
      for (const auto& f : faces) {
        const Vec3 A = s.v[f[0]].w, B = s.v[f[1]].w, C = s.v[f[2]].w, D = s.v[f[3]].w;
        const Vec3 n = cross(B - A, C - A);
        const float so = dot(n, -A), sd = dot(n, D - A);
        if (so * sd >= 0 && std::fabs(sd) > 1e-12f) continue;  // origin on D's side of this face
        outside = true;
        Simplex t;
        t.v[0] = s.v[f[0]];
        t.v[1] = s.v[f[1]];
        t.v[2] = s.v[f[2]];
        t.n = 3;
        const Vec3 p = closest_triangle(t);
        const float d = length_sq(p);
        if (d < best) {
          best = d;
          best_s = t;
          best_v = p;
        }
      }
      if (!outside) return false;
      s = best_s;
      v = best_v;
      return true;
    }
  }
  return true;
}

void barycentric_points(const Simplex& s, Vec3& ca, Vec3& cb) {
  ca = cb = Vec3{0, 0, 0};
  for (int i = 0; i < s.n; ++i) {
    ca += s.v[i].a * s.bary[i];
    cb += s.v[i].b * s.bary[i];
  }
}

// Runs GJK; returns false on overlap and leaves the final simplex in `s` for EPA.
bool run_gjk(const ConvexRef& a, const ConvexRef& b, bool full, Simplex& s, Vec3& v) {
  Vec3 d = a.pose.position - b.pose.position;
  if (length_sq(d) < 1e-12f) d = Vec3::unit_x();
  s.n = 1;
  s.v[0] = support(a, b, -d, full);
  s.bary[0] = 1;
  v = s.v[0].w;
  for (int iter = 0; iter < 64; ++iter) {
    const float vv = dot(v, v);
    if (vv < 1e-14f) return false;
    const SV w = support(a, b, -v, full);
    if (vv - dot(v, w.w) <= 1e-6f * vv + 1e-12f) return true;  // no further progress: converged
    for (int i = 0; i < s.n; ++i) {
      if (length_sq(s.v[i].w - w.w) < 1e-14f) return true;  // repeated vertex
    }
    s.v[s.n++] = w;
    if (!closest(s, v)) return false;
  }
  return true;
}

// ---- EPA ---------------------------------------------------------------------------------------

struct Face {
  int i[3];
  Vec3 n;
  float d;
};

bool make_face(const SV* verts, int a, int b, int c, Face& f) {
  const Vec3 n = cross(verts[b].w - verts[a].w, verts[c].w - verts[a].w);
  const float len = length(n);
  if (len < 1e-12f) return false;
  f.i[0] = a;
  f.i[1] = b;
  f.i[2] = c;
  f.n = n / len;
  f.d = dot(f.n, verts[a].w);
  return true;
}

// Grows a degenerate GJK simplex into a tetrahedron around the origin.
bool complete_tetrahedron(const ConvexRef& a, const ConvexRef& b, Simplex& s) {
  static const Vec3 axes[6] = {{1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1}};
  if (s.n == 1) {
    for (const Vec3& d : axes) {
      const SV w = support(a, b, d, true);
      if (length_sq(w.w - s.v[0].w) > 1e-10f) {
        s.v[s.n++] = w;
        break;
      }
    }
  }
  if (s.n == 2) {
    const Vec3 line = s.v[1].w - s.v[0].w;
    Vec3 perp = any_orthogonal(normalize_or(line, Vec3::unit_x()));
    const Quat step = Quat::from_axis_angle(normalize_or(line, Vec3::unit_x()), kPi / 3.0f);
    for (int k = 0; k < 6 && s.n == 2; ++k) {
      const SV w = support(a, b, perp, true);
      if (length_sq(cross(w.w - s.v[0].w, line)) > 1e-12f) s.v[s.n++] = w;
      perp = rotate(step, perp);
    }
  }
  if (s.n == 3) {
    const Vec3 n = cross(s.v[1].w - s.v[0].w, s.v[2].w - s.v[0].w);
    SV w = support(a, b, n, true);
    if (std::fabs(dot(w.w - s.v[0].w, n)) < 1e-10f) w = support(a, b, -n, true);
    if (std::fabs(dot(w.w - s.v[0].w, n)) < 1e-10f) return false;
    s.v[s.n++] = w;
  }
  return s.n == 4;
}

bool run_epa(const ConvexRef& a, const ConvexRef& b, Simplex s, Vec3& normal, float& depth, Vec3& pa, Vec3& pb) {
  if (s.n < 4 && !complete_tetrahedron(a, b, s)) return false;
  constexpr int kMaxVerts = 96, kMaxFaces = 192;
  SV verts[kMaxVerts];
  Face faces[kMaxFaces];
  int nv = 4, nf = 0;
  for (int i = 0; i < 4; ++i) verts[i] = s.v[i];
  static const int tet[4][4] = {{0, 1, 2, 3}, {0, 3, 1, 2}, {0, 2, 3, 1}, {1, 3, 2, 0}};
  for (const auto& t : tet) {
    Face f;
    if (!make_face(verts, t[0], t[1], t[2], f)) return false;
    if (dot(f.n, verts[t[3]].w - verts[t[0]].w) > 0) {  // make it face away from the 4th vertex
      std::swap(f.i[1], f.i[2]);
      f.n = -f.n;
      f.d = -f.d;
    }
    faces[nf++] = f;
  }
  for (int iter = 0; iter < 64; ++iter) {
    int best = 0;
    for (int f = 1; f < nf; ++f) {
      if (faces[f].d < faces[best].d) best = f;
    }
    const Face cf = faces[best];
    const SV w = support(a, b, cf.n, true);
    const float dist = dot(w.w, cf.n);
    if (dist - cf.d < 1e-4f || nv == kMaxVerts) {
      // Origin projected onto the closest face -> barycentric -> contact points.
      const Vec3 p = cf.n * cf.d;
      const Vec3 A = verts[cf.i[0]].w, B = verts[cf.i[1]].w, C = verts[cf.i[2]].w;
      const Vec3 v0 = B - A, v1 = C - A, v2 = p - A;
      const float d00 = dot(v0, v0), d01 = dot(v0, v1), d11 = dot(v1, v1), d20 = dot(v2, v0), d21 = dot(v2, v1);
      const float den = d00 * d11 - d01 * d01;
      float bv = 0, bw = 0;
      if (std::fabs(den) > 1e-20f) {
        bv = (d11 * d20 - d01 * d21) / den;
        bw = (d00 * d21 - d01 * d20) / den;
      }
      const float bu = 1 - bv - bw;
      pa = verts[cf.i[0]].a * bu + verts[cf.i[1]].a * bv + verts[cf.i[2]].a * bw;
      pb = verts[cf.i[0]].b * bu + verts[cf.i[1]].b * bv + verts[cf.i[2]].b * bw;
      normal = cf.n;
      depth = cf.d > 0 ? cf.d : 0.0f;
      return true;
    }
    // Remove faces visible from w and stitch the horizon to it.
    int edges[kMaxFaces * 3][2];
    int ne = 0;
    for (int f = 0; f < nf;) {
      if (dot(faces[f].n, w.w - verts[faces[f].i[0]].w) > 0) {
        for (int k = 0; k < 3; ++k) {
          const int e0 = faces[f].i[k], e1 = faces[f].i[(k + 1) % 3];
          int found = -1;
          for (int e = 0; e < ne; ++e) {
            if (edges[e][0] == e1 && edges[e][1] == e0) found = e;
          }
          if (found >= 0) {
            edges[found][0] = edges[ne - 1][0];
            edges[found][1] = edges[ne - 1][1];
            --ne;
          } else {
            edges[ne][0] = e0;
            edges[ne][1] = e1;
            ++ne;
          }
        }
        faces[f] = faces[--nf];
      } else {
        ++f;
      }
    }
    verts[nv] = w;
    for (int e = 0; e < ne && nf < kMaxFaces; ++e) {
      Face f;
      if (make_face(verts, edges[e][0], edges[e][1], nv, f)) faces[nf++] = f;
    }
    ++nv;
    if (nf == 0) return false;
  }
  return false;
}

// ---- segment helpers ---------------------------------------------------------------------------

// Closest points between segments p1q1 and p2q2 (Ericson 5.1.9).
void closest_segments(Vec3 p1, Vec3 q1, Vec3 p2, Vec3 q2, Vec3& c1, Vec3& c2) {
  const Vec3 d1 = q1 - p1, d2 = q2 - p2, r = p1 - p2;
  const float a = dot(d1, d1), e = dot(d2, d2), f = dot(d2, r);
  float s, t;
  if (a <= 1e-12f && e <= 1e-12f) {
    c1 = p1;
    c2 = p2;
    return;
  }
  if (a <= 1e-12f) {
    s = 0;
    t = clamp(f / e, 0.0f, 1.0f);
  } else {
    const float c = dot(d1, r);
    if (e <= 1e-12f) {
      t = 0;
      s = clamp(-c / a, 0.0f, 1.0f);
    } else {
      const float b = dot(d1, d2), denom = a * e - b * b;
      s = denom != 0 ? clamp((b * f - c * e) / denom, 0.0f, 1.0f) : 0.0f;
      t = (b * s + f) / e;
      if (t < 0) {
        t = 0;
        s = clamp(-c / a, 0.0f, 1.0f);
      } else if (t > 1) {
        t = 1;
        s = clamp((b - c) / a, 0.0f, 1.0f);
      }
    }
  }
  c1 = p1 + d1 * s;
  c2 = p2 + d2 * t;
}

void core_segment(const ConvexRef& s, Vec3& p, Vec3& q) {
  if (s.type == ShapeType::Capsule) {
    const Vec3 axis = s.pose.dir_to_world(Vec3::unit_y()) * s.half_height;
    p = s.pose.position - axis;
    q = s.pose.position + axis;
  } else {
    p = q = s.pose.position;
  }
}

bool rounded(const ConvexRef& s) { return s.type == ShapeType::Sphere || s.type == ShapeType::Capsule; }

void add_point(Manifold& m, Vec3 pa, Vec3 pb, float sep, uint32_t feature) {
  if (m.count >= 4) return;
  for (uint32_t i = 0; i < m.count; ++i) {
    if (length_sq(m.points[i].position_b - pb) < 1e-6f) return;  // duplicate
  }
  m.points[m.count++] = {pa, pb, sep, feature};
}

// ---- rounded vs rounded (sphere/capsule) -------------------------------------------------------

bool collide_rounded(const ConvexRef& a, const ConvexRef& b, float margin, Manifold& out) {
  Vec3 p1, q1, p2, q2, c1, c2;
  core_segment(a, p1, q1);
  core_segment(b, p2, q2);
  closest_segments(p1, q1, p2, q2, c1, c2);
  const Vec3 d = c2 - c1;
  const float len = length(d);
  const float sep = len - a.radius - b.radius;
  if (sep >= margin) return false;
  const Vec3 n = len > 1e-6f ? d / len : a.pose.dir_to_world(Vec3::unit_y());
  out.normal = n;
  out.count = 0;
  // Parallel capsules lying side by side: two points at the ends of the overlap.
  const Vec3 ua = q1 - p1, ub = q2 - p2;
  if (a.type == ShapeType::Capsule && b.type == ShapeType::Capsule && length_sq(ua) > 1e-8f && length_sq(ub) > 1e-8f &&
      std::fabs(dot(normalize(ua), normalize(ub))) > 0.98f) {
    const Vec3 u = normalize(ua);
    const float la = length(ua);
    float t0 = dot(p2 - p1, u), t1 = dot(q2 - p1, u);
    if (t0 > t1) std::swap(t0, t1);
    t0 = max(t0, 0.0f);
    t1 = min(t1, la);
    if (t1 - t0 > 1e-3f) {
      for (int k = 0; k < 2; ++k) {
        const Vec3 on_a = p1 + u * (k == 0 ? t0 : t1);
        Vec3 dummy, on_b;
        closest_segments(on_a, on_a, p2, q2, dummy, on_b);
        const float s = dot(on_b - on_a, n) - a.radius - b.radius;
        add_point(out, on_a + n * a.radius, on_b - n * b.radius, s, static_cast<uint32_t>(k));
      }
      return out.count > 0;
    }
  }
  add_point(out, c1 + n * a.radius, c2 - n * b.radius, sep, 0);
  return true;
}

// ---- box vs box (SAT + clipping) ---------------------------------------------------------------

struct BoxFrame {
  Vec3 c;
  Vec3 u[3];
  Vec3 h;
};

BoxFrame box_frame(const ConvexRef& s) {
  BoxFrame f;
  f.c = s.pose.position;
  f.u[0] = s.pose.dir_to_world(Vec3::unit_x());
  f.u[1] = s.pose.dir_to_world(Vec3::unit_y());
  f.u[2] = s.pose.dir_to_world(Vec3::unit_z());
  f.h = s.half_extents;
  return f;
}

float project(const BoxFrame& b, Vec3 n) {
  return b.h.x * std::fabs(dot(b.u[0], n)) + b.h.y * std::fabs(dot(b.u[1], n)) + b.h.z * std::fabs(dot(b.u[2], n));
}

int clip_polygon(const Vec3* in, int n, Vec3 plane_n, float plane_d, Vec3* out) {  // keep dot(p, n) <= d
  int m = 0;
  for (int i = 0; i < n; ++i) {
    const Vec3 a = in[i], b = in[(i + 1) % n];
    const float da = dot(a, plane_n) - plane_d, db = dot(b, plane_n) - plane_d;
    if (da <= 0) out[m++] = a;
    if ((da < 0) != (db < 0) && da != db) out[m++] = a + (b - a) * (da / (da - db));
  }
  return m;
}

bool collide_boxes(const ConvexRef& sa, const ConvexRef& sb, float margin, Manifold& out) {
  const BoxFrame A = box_frame(sa), B = box_frame(sb);
  const Vec3 d = B.c - A.c;
  float face_sep = -1e30f, edge_sep = -1e30f;
  int face_axis = -1, edge_i = -1, edge_j = -1;
  Vec3 face_n{0, 1, 0}, edge_n{0, 1, 0};
  for (int k = 0; k < 6; ++k) {
    const Vec3 n = k < 3 ? A.u[k] : B.u[k - 3];
    const float s = std::fabs(dot(d, n)) - (project(A, n) + project(B, n));
    if (s > margin) return false;
    if (s > face_sep) {
      face_sep = s;
      face_axis = k;
      face_n = dot(d, n) >= 0 ? n : -n;
    }
  }
  for (int i = 0; i < 3; ++i)
    for (int j = 0; j < 3; ++j) {
      Vec3 n = cross(A.u[i], B.u[j]);
      const float len = length(n);
      if (len < 1e-5f) continue;
      n = n / len;
      const float s = std::fabs(dot(d, n)) - (project(A, n) + project(B, n));
      if (s > margin) return false;
      if (s > edge_sep) {
        edge_sep = s;
        edge_i = i;
        edge_j = j;
        edge_n = dot(d, n) >= 0 ? n : -n;
      }
    }
  out.count = 0;
  if (edge_i >= 0 && edge_sep > face_sep + 0.02f) {
    // Edge-edge: closest points of the two supporting edges.
    Vec3 pa = A.c, pb = B.c;
    for (int k = 0; k < 3; ++k) {
      if (k != edge_i) pa += A.u[k] * (dot(A.u[k], edge_n) > 0 ? A.h[k] : -A.h[k]);
      if (k != edge_j) pb += B.u[k] * (dot(B.u[k], edge_n) < 0 ? B.h[k] : -B.h[k]);
    }
    Vec3 c1, c2;
    closest_segments(pa - A.u[edge_i] * A.h[edge_i], pa + A.u[edge_i] * A.h[edge_i], pb - B.u[edge_j] * B.h[edge_j],
                     pb + B.u[edge_j] * B.h[edge_j], c1, c2);
    out.normal = edge_n;
    add_point(out, c1, c2, dot(c2 - c1, edge_n), 100u + static_cast<uint32_t>(edge_i * 3 + edge_j));
    return true;
  }
  // Face contact: reference face on the box that owns the axis.
  const bool ref_is_a = face_axis < 3;
  const BoxFrame& R = ref_is_a ? A : B;
  const BoxFrame& I = ref_is_a ? B : A;
  const Vec3 n = ref_is_a ? face_n : -face_n;  // points from the reference box to the incident box
  const int ra = face_axis % 3;
  // Incident face: the face of I most anti-parallel to n.
  int ia = 0;
  float best = 1e30f;
  float sign = 1;
  for (int k = 0; k < 3; ++k) {
    const float v = dot(I.u[k], n);
    if (v < best) best = v, ia = k, sign = 1;
    if (-v < best) best = -v, ia = k, sign = -1;
  }
  const int i1 = (ia + 1) % 3, i2 = (ia + 2) % 3;
  const Vec3 ic = I.c + I.u[ia] * (I.h[ia] * sign);
  Vec3 poly[16], tmp[16];
  poly[0] = ic + I.u[i1] * I.h[i1] + I.u[i2] * I.h[i2];
  poly[1] = ic - I.u[i1] * I.h[i1] + I.u[i2] * I.h[i2];
  poly[2] = ic - I.u[i1] * I.h[i1] - I.u[i2] * I.h[i2];
  poly[3] = ic + I.u[i1] * I.h[i1] - I.u[i2] * I.h[i2];
  int count = 4;
  const int r1 = (ra + 1) % 3, r2 = (ra + 2) % 3;
  const Vec3 side[4] = {R.u[r1], -R.u[r1], R.u[r2], -R.u[r2]};
  const float ext[4] = {R.h[r1], R.h[r1], R.h[r2], R.h[r2]};
  for (int k = 0; k < 4 && count > 0; ++k) {
    count = clip_polygon(poly, count, side[k], dot(side[k], R.c) + ext[k], tmp);
    std::memcpy(poly, tmp, sizeof(Vec3) * static_cast<size_t>(count));
  }
  const Vec3 face_center = R.c + n * R.h[ra] * (dot(R.u[ra], n) >= 0 ? 1.0f : 1.0f);
  const float face_d = dot(n, R.c) + R.h[ra];
  (void)face_center;
  struct Cand {
    Vec3 on_inc;
    float sep;
    uint32_t id;
  } cands[16];
  int nc = 0;
  for (int k = 0; k < count; ++k) {
    const float sep = dot(poly[k], n) - face_d;
    if (sep < margin) cands[nc++] = {poly[k], sep, static_cast<uint32_t>(face_axis * 16 + ia * 4 + k)};
  }
  if (nc == 0) return false;
  // Keep at most 4: deepest, then farthest from it, then the two that maximise the area.
  int keep[4] = {0, -1, -1, -1};
  for (int k = 1; k < nc; ++k) {
    if (cands[k].sep < cands[keep[0]].sep) keep[0] = k;
  }
  int kept = 1;
  if (nc > 1) {
    float far = -1;
    for (int k = 0; k < nc; ++k) {
      const float dd = length_sq(cands[k].on_inc - cands[keep[0]].on_inc);
      if (dd > far) far = dd, keep[1] = k;
    }
    kept = 2;
  }
  if (nc > 2) {
    const Vec3 p0 = cands[keep[0]].on_inc, p1 = cands[keep[1]].on_inc;
    float best_pos = 0, best_neg = 0;
    for (int k = 0; k < nc; ++k) {
      const float area = dot(cross(p0 - cands[k].on_inc, p1 - cands[k].on_inc), n);
      if (area > best_pos) best_pos = area, keep[2] = k;
      if (area < best_neg) best_neg = area, keep[3] = k;
    }
    kept = 4;
  }
  out.normal = face_n;
  for (int k = 0; k < kept; ++k) {
    if (keep[k] < 0) continue;
    const Cand& c = cands[keep[k]];
    const Vec3 on_ref = c.on_inc - n * c.sep;
    if (ref_is_a) add_point(out, on_ref, c.on_inc, c.sep, c.id);
    else add_point(out, c.on_inc, on_ref, c.sep, c.id);
  }
  return out.count > 0;
}

// ---- generic convex (GJK on cores, EPA when they overlap) --------------------------------------

bool collide_generic(const ConvexRef& a, const ConvexRef& b, float margin, Manifold& out) {
  out.count = 0;
  Vec3 ca, cb;
  float dist;
  if (gjk_distance(a, b, ca, cb, dist)) {
    const float sep = dist - a.radius - b.radius;
    if (sep >= margin) return false;
    const Vec3 n = dist > 1e-7f ? (cb - ca) / dist : Vec3::unit_y();
    out.normal = n;
    add_point(out, ca + n * a.radius, cb - n * b.radius, sep, 0);
    // A capsule lying on a face: test both end spheres for a second/third point.
    for (int pass = 0; pass < 2; ++pass) {
      const ConvexRef& cap = pass == 0 ? a : b;
      const ConvexRef& other = pass == 0 ? b : a;
      if (cap.type != ShapeType::Capsule) continue;
      for (int end = 0; end < 2; ++end) {
        ConvexRef sphere = cap;
        sphere.type = ShapeType::Sphere;
        sphere.pose.position = cap.pose.to_world({0, end == 0 ? -cap.half_height : cap.half_height, 0});
        Vec3 sa, sb;
        float sd;
        const bool ok = pass == 0 ? gjk_distance(sphere, other, sa, sb, sd) : gjk_distance(other, sphere, sa, sb, sd);
        if (!ok || sd <= 1e-7f) continue;
        const Vec3 sn = (sb - sa) / sd;
        if (dot(sn, n) < 0.9f) continue;  // keep one normal per manifold
        const float s = sd - a.radius - b.radius;
        if (s < margin) add_point(out, sa + n * a.radius, sb - n * b.radius, s, 1u + static_cast<uint32_t>(end));
      }
    }
    return true;
  }
  Vec3 n, pa, pb;
  float depth;
  if (!epa_penetration(a, b, n, depth, pa, pb)) {
    // Degenerate: fall back to the centre direction with zero depth.
    n = normalize_or(b.pose.position - a.pose.position, Vec3::unit_y());
    pa = a.support(n);
    pb = b.support(-n);
    depth = 0;
  }
  out.normal = n;
  add_point(out, pa, pb, -depth, 0);
  return true;
}

}  // namespace

bool gjk_distance(const ConvexRef& a, const ConvexRef& b, Vec3& ca, Vec3& cb, float& distance) {
  Simplex s;
  Vec3 v;
  if (!run_gjk(a, b, false, s, v)) return false;
  barycentric_points(s, ca, cb);
  distance = length(v);
  return distance > 1e-7f;
}

bool epa_penetration(const ConvexRef& a, const ConvexRef& b, Vec3& normal, float& depth, Vec3& pa, Vec3& pb) {
  Simplex s;
  Vec3 v;
  if (run_gjk(a, b, true, s, v)) {
    // Full shapes don't overlap after all (only cores were tested by the caller).
    barycentric_points(s, pa, pb);
    depth = 0;
    normal = normalize_or(pb - pa, Vec3::unit_y());
    return false;
  }
  return run_epa(a, b, s, normal, depth, pa, pb);
}

bool collide(const ConvexRef& a, const ConvexRef& b, float margin, Manifold& out) {
  out.count = 0;
  if (rounded(a) && rounded(b)) return collide_rounded(a, b, margin, out);
  if (a.type == ShapeType::Box && b.type == ShapeType::Box) return collide_boxes(a, b, margin, out);
  return collide_generic(a, b, margin, out);
}

bool time_of_impact(const ConvexRef& a, Vec3 delta, const ConvexRef& b, float tolerance, float& t_out) {
  ConvexRef moving = a;
  float t = 0;
  const Vec3 start = a.pose.position;
  for (int iter = 0; iter < 48; ++iter) {
    moving.pose.position = start + delta * t;
    Vec3 ca, cb;
    float dist;
    if (!gjk_distance(moving, b, ca, cb, dist)) {
      t_out = t;
      return true;  // cores already overlap
    }
    const float gap = dist - a.radius - b.radius;
    if (gap <= tolerance) {
      t_out = t;
      return true;
    }
    const Vec3 n = (cb - ca) / dist;
    const float closing = dot(delta, n);
    if (closing <= 1e-9f) return false;  // moving away
    t += (gap - tolerance * 0.5f) / closing;
    if (t > 1.0f) return false;
  }
  t_out = t;
  return true;
}

bool raycast(const ConvexRef& s, Vec3 o, Vec3 dir, float max_distance, float& t, Vec3& normal) {
  switch (s.type) {
    case ShapeType::Sphere: {
      const Vec3 m = o - s.pose.position;
      const float b = dot(m, dir), c = dot(m, m) - s.radius * s.radius;
      if (c > 0 && b > 0) return false;
      const float disc = b * b - c;
      if (disc < 0) return false;
      t = max(0.0f, -b - std::sqrt(disc));
      if (t > max_distance) return false;
      normal = normalize_or(o + dir * t - s.pose.position, -dir);
      return true;
    }
    case ShapeType::Box: {
      const Vec3 lo = s.pose.to_local(o), ld = s.pose.dir_to_local(dir);
      float tmin = 0, tmax = max_distance;
      int axis = -1;
      float sgn = 0;
      for (int i = 0; i < 3; ++i) {
        if (std::fabs(ld[i]) < 1e-12f) {
          if (lo[i] < -s.half_extents[i] || lo[i] > s.half_extents[i]) return false;
          continue;
        }
        float t0 = (-s.half_extents[i] - lo[i]) / ld[i], t1 = (s.half_extents[i] - lo[i]) / ld[i];
        float face = -1;
        if (t0 > t1) std::swap(t0, t1), face = 1;
        if (t0 > tmin) tmin = t0, axis = i, sgn = face;
        tmax = min(tmax, t1);
        if (tmin > tmax) return false;
      }
      t = tmin;
      Vec3 ln{0, 0, 0};
      if (axis >= 0) ln[axis] = sgn;
      normal = axis >= 0 ? s.pose.dir_to_world(ln) : -dir;
      return true;
    }
    case ShapeType::Capsule: {
      float best = 1e30f;
      Vec3 best_n = -dir;
      const Vec3 lo = s.pose.to_local(o), ld = s.pose.dir_to_local(dir);
      // Infinite cylinder around Y, limited to the core height.
      const float a = ld.x * ld.x + ld.z * ld.z;
      if (a > 1e-12f) {
        const float b = lo.x * ld.x + lo.z * ld.z, c = lo.x * lo.x + lo.z * lo.z - s.radius * s.radius;
        const float disc = b * b - a * c;
        if (disc >= 0) {
          const float tc = (-b - std::sqrt(disc)) / a;
          const float y = lo.y + ld.y * tc;
          if (tc >= 0 && std::fabs(y) <= s.half_height) {
            best = tc;
            best_n = s.pose.dir_to_world(normalize(Vec3{lo.x + ld.x * tc, 0, lo.z + ld.z * tc}));
          }
        }
      }
      for (int end = 0; end < 2; ++end) {
        ConvexRef sphere = s;
        sphere.type = ShapeType::Sphere;
        sphere.pose.position = s.pose.to_world({0, end ? s.half_height : -s.half_height, 0});
        float ts;
        Vec3 ns;
        if (raycast(sphere, o, dir, max_distance, ts, ns) && ts < best) best = ts, best_n = ns;
      }
      if (best > max_distance) return false;
      t = best;
      normal = best_n;
      return true;
    }
    case ShapeType::TriangleMesh: {  // one triangle (two-sided Moller-Trumbore)
      const Vec3 p0 = s.pose.to_world(s.points[0]), p1 = s.pose.to_world(s.points[1]), p2 = s.pose.to_world(s.points[2]);
      const Vec3 e1 = p1 - p0, e2 = p2 - p0, pv = cross(dir, e2);
      const float det = dot(e1, pv);
      if (std::fabs(det) < 1e-12f) return false;
      const float inv = 1.0f / det;
      const Vec3 tv = o - p0;
      const float u = dot(tv, pv) * inv;
      if (u < 0 || u > 1) return false;
      const Vec3 qv = cross(tv, e1);
      const float v = dot(dir, qv) * inv;
      if (v < 0 || u + v > 1) return false;
      t = dot(e2, qv) * inv;
      if (t < 0 || t > max_distance) return false;
      normal = normalize(cross(e1, e2));
      if (dot(normal, dir) > 0) normal = -normal;
      return true;
    }
    case ShapeType::ConvexHull: {  // conservative advancement of a point
      ConvexRef point;
      point.type = ShapeType::Sphere;
      t = 0;
      for (int iter = 0; iter < 64; ++iter) {
        point.pose.position = o + dir * t;
        Vec3 ca, cb;
        float dist;
        if (!gjk_distance(point, s, ca, cb, dist) || dist < 1e-4f) {
          normal = dist > 1e-7f ? (ca - cb) / dist : -dir;
          return t <= max_distance;
        }
        if (dot(cb - ca, dir) <= 0) return false;
        t += dist;
        if (t > max_distance) return false;
        normal = (ca - cb) / dist;
      }
      return false;
    }
  }
  return false;
}

}  // namespace kiln::physics
