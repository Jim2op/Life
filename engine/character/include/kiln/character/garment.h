#pragma once

// Procedural garments (sub-plan 01 M11, made in code: user decision 2026-11-29). Headless-safe.
//
// A garment is generated from the body mesh itself: its definition (data/defs/garments.json) says
// which body regions it covers, in skeleton terms, and the generator takes exactly those body
// triangles, lifts them outward by the fabric thickness plus a per-layer gap, and adds a hem strip
// that folds back to the skin at every open edge. Every garment vertex is tied to one body vertex,
// so a garment:
//   - fits every DNA (it is rebuilt from the shaped body's positions and normals: body-shape transfer
//     is exact, not a wrap),
//   - skins with the body's own weights (same joints, same weights),
//   - hides the body triangles under it (they're never drawn), so skin can't poke through, and an
//     outer layer hides the covered triangles of the layers under it.
// Tight and close-fitting clothes come out of this directly. Loose shapes (skirt flare, coat tails)
// are later extensions (an outward profile per region).
//
// Coverage rules (any rule matching a vertex includes it):
//   {"joint": "upperarm_l", "from": 0.0, "to": 0.45}   vertices whose dominant bone is that joint, or
//        a twist/jiggle bone under it, with t (position along the joint's bone, 0 at the joint, 1 at
//        its main child) inside [from, to] (defaults: unbounded)
//   {"joint": "spine_03", "y_from": -0.12, "y_to": 0.02} as above, but a height band in metres
//        relative to the joint (rest pose), instead of t; "ref": "breast_l" measures the band from
//        another joint instead. Height bands are the robust choice around the hips and chest, where
//        bones run at odd angles.
//   "min_weight": 0.5 (optional, any rule): the joint's own skin weight must be at least this
// Shape rules, in base-body metres (the base mesh's rest pose; they follow any shaped body because
// the garment is cut on the body's topology), for straps, strings, cups and bands:
//   {"band": {"y_from": 0.32, "y_to": 0.335, "x_max": 0.2}}   a ring around the body between two
//        heights (|x| <= x_max keeps the arms out); "joint": "pelvis" makes the heights relative to
//        that joint's rest height. Waistbands and hems use these: a bone rule's edge follows the
//        skin-weight boundary between bones, which is jagged.
//   {"region": {"view": "front", "poly": [[x, y], ...]}}       the body surface seen from the front
//        (or "back") inside a polygon
//   {"strip": {"width": 0.01, "points": [{"x": .., "y": .., "face": "front"}, ...]}}  a strap along a
//        polyline on the surface; each point is snapped to the body seen from its face (front, back)
//   "mirror": true (region, strip) adds the shape mirrored to the other side (x -> -x).
// Every rule is a signed distance field over the body (metres, positive inside); a garment is the
// union. Body triangles fully inside are kept; triangles the edge crosses are cut exactly along it,
// so hems, straps and strings get clean edges at any width (not the body mesh's triangle edges).

#include <kiln/asset/views.h>
#include <kiln/character/dna.h>
#include <kiln/core/array.h>
#include <kiln/math/math.h>

#include <cstdint>

namespace kiln::character {

// Base clothes every character always wears, so no character is ever shown nude (user decision
// 2026-11-29): Always (everyone) or Female (DNA sex >= 0.5). Added under any outfit; never removable.
enum class Modesty : uint8_t { None, Always, Female };
// Who a garment is made for (DNA sex < 0.5 = male body, >= 0.5 = female body).
enum class GarmentSex : uint8_t { Unisex, Female, Male };

enum class GarmentSlot : uint8_t { Underwear, Base, Mid, Outer, Legwear, Socks, Shoes, Count };

struct GarmentRule {
  enum class Kind : uint8_t { Bone, Band, Region, Strip } kind = Kind::Bone;
  uint32_t joint = 0;  // rig joint index (Bone)
  uint32_t ref = 0;    // height-band reference joint (defaults to `joint`)
  bool use_height = false;
  float lo = -1e9f, hi = 1e9f;  // t range, or height band (metres, relative to the joint); Band: absolute y
  float min_weight = 0.0f;
  float x_max = 1e9f;       // Band
  float view = 1.0f;        // Region: +1 front (+z), -1 back
  float width = 0.0f;       // Strip
  uint32_t first = 0, count = 0;  // Region: polygon points in GarmentDef::poly; Strip: samples in GarmentDef::samples
};

struct GarmentDef {
  explicit GarmentDef(core::Allocator& a = core::default_allocator()) : rules(a), poly(a), samples(a) {}
  DnaId id;
  DnaText<48> name;
  GarmentSlot slot = GarmentSlot::Base;
  uint32_t layer = 2;            // 1 = against the skin .. 4 = outermost
  float thickness = 0.002f;      // fabric thickness (m)
  float color[3] = {0.5f, 0.5f, 0.5f};  // default tint (linear)
  float roughness = 0.85f;
  DnaText<64> texture;           // cooked fabric colour map (relative cooked path), tinted by `color`; empty = flat colour
  DnaText<64> normal_map;        // cooked fabric normal map (OpenGL convention), optional
  DnaText<64> rough_map;         // cooked fabric roughness map (R), optional; scales `roughness`
  float uv_scale = 1.0f;         // fabric repeats across the body UV layout
  // Fit (3D shape): `ease` is how far the fabric stands off the body (m) on top of thickness + layer
  // gap; `drape` is how many smoothing passes let it span hollows (between the shoulder blades,
  // under the chest, the small of the back) instead of following every dip of the skin.
  float ease = 0.0f;
  uint32_t drape = 0;
  Modesty modesty = Modesty::None;
  GarmentSex sex = GarmentSex::Unisex;
  // Modesty pieces this garment takes the place of when worn (it covers the same area: a bikini top
  // replaces the sports top, a thong or swim trunks the briefs). "replaces" in the JSON.
  static constexpr uint32_t kMaxReplaces = 2;
  DnaId replaces[kMaxReplaces];
  uint32_t replace_count = 0;
  core::Array<GarmentRule> rules;
  core::Array<math::Vec2> poly;     // region polygons (x, y), base-body metres
  core::Array<math::Vec3> samples;  // strip centre lines, sampled on the base body's surface
};

// The body's topology, prepared once from the cooked mesh + rig (rest pose of the base mesh).
class GarmentBody {
 public:
  explicit GarmentBody(core::Allocator& a = core::default_allocator());
  bool init(const asset::MeshView& mesh, const asset::RigView& rig);
  uint32_t vertex_count() const { return static_cast<uint32_t>(owner_.size()); }
  uint32_t triangle_count() const { return static_cast<uint32_t>(tris_.size() / 3); }
  const uint32_t* triangles() const { return tris_.data(); }
  bool covers(const GarmentRule& rule, uint32_t vertex) const;
  // Signed distance (metres, positive inside) of a vertex to a rule's shape.
  float field(const GarmentDef& def, const GarmentRule& rule, uint32_t vertex) const;
  // The same for a point on the base surface (shape rules only; bone rules are per vertex).
  float field_at(const GarmentDef& def, const GarmentRule& rule, const math::Vec3& p, const math::Vec3& n) const;
  // A point on the base body's surface seen from `face` (+1 front, -1 back) at (x, y).
  math::Vec3 surface_point(float x, float y, float face) const;
  // Projects a point near the body onto the surface (tangent plane of the nearest vertex).
  math::Vec3 project_to_surface(const math::Vec3& p) const;
  math::Vec3 base_position(uint32_t v) const { return pos_[v]; }
  math::Vec3 base_normal(uint32_t v) const { return nrm_[v]; }
  int32_t joint(std::string_view name) const;
  float joint_rest_y(uint32_t j) const { return joint_y_[j]; }
  uint32_t weld(uint32_t vertex) const { return weld_[vertex]; }  // seam copies -> one canonical vertex

 private:
  const asset::RigView* rig_ = nullptr;
  core::Array<uint32_t> tris_;
  core::Array<uint32_t> weld_;
  core::Array<uint8_t> owner_;       // dominant skin joint per vertex
  core::Array<float> owner_weight_;  // its weight
  core::Array<uint8_t> bone_of_;     // per joint: the bone it belongs to (twist/jiggle -> parent bone)
  core::Array<float> t_;             // per vertex: position along its owner bone's segment
  core::Array<float> height_;        // per vertex: rest-pose y (metres)
  core::Array<float> joint_y_;       // per joint: rest-pose y
  core::Array<float> bone_len_;      // per bone: length to its main child (t -> metres)
  core::Array<math::Vec3> pos_, nrm_;  // base positions and welded smooth normals
};

// Loads data/defs/garments.json (joint names resolved through `body`).
bool load_garments(const char* json, size_t size, const GarmentBody& body, core::Array<GarmentDef>& out,
                   const char** error = nullptr);
const GarmentDef* find_garment(const core::Array<GarmentDef>& defs, std::string_view id);

// Whether a garment is made for a body of this DNA sex (unisex garments fit everyone).
bool garment_fits(const GarmentDef& def, float sex);

// The garments a character actually wears: the requested ones (unknown ids and garments made for the
// other sex dropped) plus every modesty garment that applies to `sex`, isn't already requested and
// isn't replaced by a worn garment that covers the same area (it comes back when that one comes off).
// Deterministic order: modesty garments first (library order), then the requested ones.
void worn_garments(const core::Array<GarmentDef>& defs, const DnaId* requested, uint32_t count, float sex,
                   core::Array<const GarmentDef*>& out);

// A garment's mesh on the body topology. Vertex i is anchored at a point of a body triangle:
// body[source] * (1 - u - v) + body[source_b] * u + body[source_c] * v (u = v = 0: exactly on body
// vertex `source`), lifted by `lift[i]` along the body normal (fabric surface for the shell, ~0 for
// the hem's inner edge). Body triangles near the garment's edge are subdivided so straps, strings
// and hems are cut at a few millimetres, finer than the body mesh.
struct GarmentMesh {
  explicit GarmentMesh(core::Allocator& a = core::default_allocator())
      : source(a), source_b(a), source_c(a), bu(a), bv(a), lift(a), indices(a), body_triangles(a), shell_body(a), canon(a),
        canon_anchor(a), adj_offset(a), adj(a) {}
  core::Array<uint32_t> source, source_b, source_c;
  core::Array<float> bu, bv;
  core::Array<float> lift;
  core::Array<uint32_t> indices;
  core::Array<uint32_t> body_triangles;  // body triangles this garment covers fully (sorted)
  core::Array<uint32_t> shell_body;      // per shell triangle: the body triangle it lies on
  uint32_t shell_triangles = 0;          // all shell triangles, before the hem strips
  float offset = 0.0f;                   // minimum lift of the outer surface (thickness + layer gap)
  float ease = 0.0f;
  uint32_t drape = 0;
  // Fit topology: shell vertices welded across UV seams into canonical vertices with neighbour
  // lists (so smoothing never tears a seam). Hem inner vertices have canon = kHem.
  static constexpr uint32_t kHem = 0xFFFFFFFFu;
  core::Array<uint32_t> canon;         // per garment vertex
  core::Array<uint32_t> canon_anchor;  // per canonical vertex: one garment vertex with its anchor
  core::Array<uint32_t> adj_offset, adj;
  // Body anchor of garment vertex i on a shaped body (positions, or normals: renormalise those).
  math::Vec3 anchor(uint32_t i, const math::Vec3* body) const {
    return body[source[i]] * (1.0f - bu[i] - bv[i]) + body[source_b[i]] * bu[i] + body[source_c[i]] * bv[i];
  }
  // The body vertex whose skin weights a garment vertex uses (the one with the largest weight).
  uint32_t skin_source(uint32_t i) const {
    const float w0 = 1.0f - bu[i] - bv[i];
    return w0 >= bu[i] && w0 >= bv[i] ? source[i] : bu[i] >= bv[i] ? source_b[i] : source_c[i];
  }
};

// Builds the garment's mesh. Returns false when its rules cover no triangle.
bool build_garment(const GarmentDef& def, const GarmentBody& body, GarmentMesh& out);

// Offset between layers: layer L sits at L * kLayerGap above the skin (plus its thickness).
inline constexpr float kLayerGap = 0.003f;

// Fitted positions/normals for one character: body positions and smooth normals of the shaped body.
void fit_garment(const GarmentMesh& garment, const math::Vec3* body_positions, const math::Vec3* body_normals,
                 math::Vec3* out_positions, math::Vec3* out_normals, float* layer_floor = nullptr);
// `layer_floor` (optional, one float per body vertex, start at 0): how far above the skin the garments
// fitted so far reach. A garment fitted with it stays at least kLayerGap above them (a belt rides on
// high-waist shorts instead of sinking into them), then raises it by its own surface. Fit garments in
// layer order (inner first).

// Which body triangles stay visible under a set of worn garments (1 = draw). And for each garment,
// which of its own triangles stay visible under the garments above it (outer layers hide the inner
// faces they fully cover). `garments` are in any order; layers decide.
void visible_triangles(const GarmentBody& body, const GarmentMesh* const* garments, const GarmentDef* const* defs,
                       uint32_t count, core::Array<uint8_t>& body_visible, core::Array<uint8_t>* garment_visible);

// Smooth vertex normals for a shaped body (area-weighted, seam copies welded by identical base
// positions so seams stay smooth). `weld` maps vertex -> canonical vertex (BodyBuilder::weld()).
void smooth_normals(const math::Vec3* positions, uint32_t vertex_count, const uint32_t* triangles,
                    uint32_t triangle_count, const uint32_t* weld, math::Vec3* out_normals);

}  // namespace kiln::character
