#include <kiln/character/garment.h>
#include <kiln/core/string_id.h>

#include <tracy/Tracy.hpp>
#include <yyjson.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <map>

namespace kiln::character {

using math::Vec3;

GarmentBody::GarmentBody(core::Allocator& a)
    : tris_(a), weld_(a), owner_(a), owner_weight_(a), bone_of_(a), t_(a), height_(a), joint_y_(a), bone_len_(a), pos_(a), nrm_(a) {}

int32_t GarmentBody::joint(std::string_view name) const { return rig_ ? rig_->find_joint(core::StringId(name).value()) : -1; }

bool GarmentBody::init(const asset::MeshView& mesh, const asset::RigView& rig) {
  ZoneScopedN("GarmentBody::init");
  if (!mesh.skinned()) return false;
  rig_ = &rig;
  const uint32_t nv = mesh.vertex_count(), nj = rig.joint_count();
  tris_.resize(mesh.index_count());
  for (uint32_t i = 0; i < mesh.index_count(); ++i) tris_[i] = mesh.index(i);
  const asset::ArrayView<asset::RigJoint> joints = rig.joints();
  // Bone of each joint: twist and jiggle bones belong to their parent's bone.
  bone_of_.resize(nj);
  joint_y_.resize(nj);
  for (uint32_t j = 0; j < nj; ++j) {
    uint32_t b = j;
    while ((joints[b].flags & (asset::kRigTwist | asset::kRigJiggle)) && joints[b].parent >= 0)
      b = static_cast<uint32_t>(joints[b].parent);
    bone_of_[j] = static_cast<uint8_t>(b);
    joint_y_[j] = joints[j].base[1];
  }
  // Main child of each bone (first child that's neither twist nor jiggle), for the t parameter.
  core::Array<int32_t> child;
  child.resize(nj);
  for (uint32_t j = 0; j < nj; ++j) child[j] = -1;
  for (uint32_t c = 0; c < nj; ++c) {
    const int32_t p = joints[c].parent;
    if (p < 0 || (joints[c].flags & (asset::kRigTwist | asset::kRigJiggle))) continue;
    if (child[static_cast<uint32_t>(p)] < 0) child[static_cast<uint32_t>(p)] = static_cast<int32_t>(c);
  }
  const asset::ArrayView<asset::PackedSkin> skin = mesh.skin();
  // Seam copies (bit-identical base positions) weld to the lowest index.
  {
    core::Array<uint32_t> order;
    order.resize(nv);
    for (uint32_t i = 0; i < nv; ++i) order[i] = i;
    auto pos = [&](uint32_t i) { return mesh.position(i); };
    std::sort(order.begin(), order.end(), [&](uint32_t x, uint32_t y) {
      const Vec3 a = pos(x), b = pos(y);
      if (a.x != b.x) return a.x < b.x;
      if (a.y != b.y) return a.y < b.y;
      if (a.z != b.z) return a.z < b.z;
      return x < y;
    });
    weld_.resize(nv);
    for (uint32_t i = 0; i < nv; ++i) {
      const uint32_t v = order[i];
      const bool same = i > 0 && pos(order[i - 1]).x == pos(v).x && pos(order[i - 1]).y == pos(v).y && pos(order[i - 1]).z == pos(v).z;
      weld_[v] = same ? weld_[order[i - 1]] : v;
    }
  }
  bone_len_.resize(nj);
  for (uint32_t j = 0; j < nj; ++j) {
    bone_len_[j] = 0.0f;
    if (child[j] >= 0) {
      const asset::RigJoint& c = joints[static_cast<uint32_t>(child[j])];
      bone_len_[j] = math::length(Vec3{c.base[0] - joints[j].base[0], c.base[1] - joints[j].base[1], c.base[2] - joints[j].base[2]});
    }
  }
  pos_.resize(nv);
  nrm_.resize(nv);
  for (uint32_t v = 0; v < nv; ++v) pos_[v] = mesh.position(v);
  smooth_normals(pos_.data(), nv, tris_.data(), static_cast<uint32_t>(tris_.size() / 3), weld_.data(), nrm_.data());
  owner_.resize(nv);
  owner_weight_.resize(nv);
  t_.resize(nv);
  height_.resize(nv);
  for (uint32_t v = 0; v < nv; ++v) {
    int best = 0;
    for (int k = 1; k < 4; ++k)
      if (skin[v].weights[k] > skin[v].weights[best]) best = k;
    const uint32_t o = skin[v].joints[best];
    owner_[v] = static_cast<uint8_t>(o);
    owner_weight_[v] = static_cast<float>(skin[v].weights[best]) / 255.0f;
    const Vec3 p = mesh.position(v);
    height_[v] = p.y;
    const uint32_t b = bone_of_[o];
    const Vec3 a{joints[b].base[0], joints[b].base[1], joints[b].base[2]};
    float t = 0.0f;
    if (child[b] >= 0) {
      const asset::RigJoint& c = joints[static_cast<uint32_t>(child[b])];
      const Vec3 e = Vec3{c.base[0], c.base[1], c.base[2]} - a;
      const float l2 = math::length_sq(e);
      if (l2 > 1e-10f) t = math::dot(p - a, e) / l2;
    }
    t_[v] = t;
  }
  return true;
}

bool GarmentBody::covers(const GarmentRule& r, uint32_t v) const {
  const uint32_t o = owner_[v];
  if (o != r.joint && bone_of_[o] != r.joint) return false;
  if (owner_weight_[v] < r.min_weight) return false;
  const float x = r.use_height ? height_[v] - joint_y_[r.ref] : t_[v];
  return x >= r.lo && x <= r.hi;
}

namespace {

constexpr float kFar = 0.05f;  // "clearly outside" for discontinuous rules (owner bone mismatch)

// Signed distance to a polygon (positive inside), even-odd inside test.
float polygon_distance(const math::Vec2* p, uint32_t n, math::Vec2 q) {
  bool inside = false;
  float best = 1e9f;
  for (uint32_t i = 0, j = n - 1; i < n; j = i++) {
    const math::Vec2 a = p[j], b = p[i];
    if (((b.y > q.y) != (a.y > q.y)) && (q.x < (a.x - b.x) * (q.y - b.y) / (a.y - b.y) + b.x)) inside = !inside;
    const math::Vec2 e{b.x - a.x, b.y - a.y}, w{q.x - a.x, q.y - a.y};
    const float l2 = e.x * e.x + e.y * e.y;
    const float t = l2 > 0.0f ? std::min(1.0f, std::max(0.0f, (w.x * e.x + w.y * e.y) / l2)) : 0.0f;
    const float dx = w.x - e.x * t, dy = w.y - e.y * t;
    best = std::min(best, std::sqrt(dx * dx + dy * dy));
  }
  return inside ? best : -best;
}

}  // namespace

float GarmentBody::field_at(const GarmentDef& def, const GarmentRule& r, const Vec3& p, const Vec3& n) const {
  switch (r.kind) {
    case GarmentRule::Kind::Bone:
      return -kFar;  // per vertex only (field())
    case GarmentRule::Kind::Band:
      return std::min(std::min(p.y - r.lo, r.hi - p.y), r.x_max - std::fabs(p.x));
    case GarmentRule::Kind::Region: {
      // Facing term: fades the region out where the surface turns away from the view (a clean cut
      // along the body's silhouette instead of a jagged one).
      const float facing = (n.z * r.view - 0.15f) * 0.1f;
      return std::min(polygon_distance(def.poly.data() + r.first, r.count, {p.x, p.y}), facing);
    }
    case GarmentRule::Kind::Strip: {
      // Distance to the centre line's segments, measured in the surface's tangent plane (the line may
      // sit a little above or below the skin; that must not narrow the strap).
      float best = 1e9f;
      for (uint32_t i = 0; i + 1 < r.count; ++i) {
        const Vec3 a = def.samples[r.first + i], ab = def.samples[r.first + i + 1] - a;
        const float t = std::clamp(math::dot(p - a, ab) / std::max(math::dot(ab, ab), 1e-12f), 0.0f, 1.0f);
        // Up to 1 cm off the surface along its normal is forgiven; beyond that it counts (so the
        // arm or the other side of the body never picks up a strap).
        const Vec3 d = p - (a + ab * t);
        const float dn = math::dot(d, n), off = std::max(std::fabs(dn) - 0.01f, 0.0f);
        best = std::min(best, math::length_sq(d - n * dn) + off * off);
      }
      if (r.count == 1) best = math::length_sq(p - def.samples[r.first]);
      return r.width * 0.5f - std::sqrt(best);
    }
  }
  return -kFar;
}

float GarmentBody::field(const GarmentDef& def, const GarmentRule& r, uint32_t v) const {
  if (r.kind != GarmentRule::Kind::Bone) return field_at(def, r, pos_[v], nrm_[v]);
  const uint32_t o = owner_[v];
  if ((o != r.joint && bone_of_[o] != r.joint) || owner_weight_[v] < r.min_weight) return -kFar;
  if (r.use_height) {
    const float h = height_[v] - joint_y_[r.ref];
    return std::min(h - r.lo, r.hi - h);
  }
  const float len = std::max(bone_len_[bone_of_[o]], 0.05f);
  return std::min(t_[v] - r.lo, r.hi - t_[v]) * len;
}

Vec3 GarmentBody::surface_point(float x, float y, float face) const {
  // The vertex facing that way nearest to (x, y) in the view plane, moved onto (x, y).
  float best = 1e9f;
  uint32_t at = 0;
  for (uint32_t v = 0; v < static_cast<uint32_t>(pos_.size()); ++v) {
    if (nrm_[v].z * face < 0.2f) continue;
    const float d = (pos_[v].x - x) * (pos_[v].x - x) + (pos_[v].y - y) * (pos_[v].y - y);
    if (d < best) best = d, at = v;
  }
  return project_to_surface({x, y, pos_[at].z});
}

Vec3 GarmentBody::project_to_surface(const Vec3& p) const {
  float best = 1e9f;
  uint32_t at = 0;
  for (uint32_t v = 0; v < static_cast<uint32_t>(pos_.size()); ++v) {
    const float d = math::length_sq(pos_[v] - p);
    if (d < best) best = d, at = v;
  }
  return p - nrm_[at] * math::dot(p - pos_[at], nrm_[at]);
}

namespace {

bool parse_slot(std::string_view s, GarmentSlot& out) {
  const std::pair<const char*, GarmentSlot> slots[] = {{"underwear", GarmentSlot::Underwear}, {"base", GarmentSlot::Base},
                                                       {"mid", GarmentSlot::Mid},             {"outer", GarmentSlot::Outer},
                                                       {"legwear", GarmentSlot::Legwear},     {"socks", GarmentSlot::Socks},
                                                       {"shoes", GarmentSlot::Shoes}};
  for (const auto& [n, v] : slots)
    if (s == n) {
      out = v;
      return true;
    }
  return false;
}

float num(yyjson_val* o, const char* k, float fallback) {
  yyjson_val* v = yyjson_obj_get(o, k);
  return v && yyjson_is_num(v) ? static_cast<float>(yyjson_get_num(v)) : fallback;
}

}  // namespace

bool load_garments(const char* json, size_t size, const GarmentBody& body, core::Array<GarmentDef>& out, const char** error) {
  auto fail = [&](const char* why) {
    if (error) *error = why;
    return false;
  };
  yyjson_doc* doc = yyjson_read(json, size, 0);
  if (!doc) return fail("garments: not valid JSON");
  yyjson_val* arr = yyjson_obj_get(yyjson_doc_get_root(doc), "garments");
  const char* why = nullptr;
  size_t i, n;
  yyjson_val* g;
  yyjson_arr_foreach(arr, i, n, g) {
    GarmentDef d(out.allocator());
    const char* id = yyjson_get_str(yyjson_obj_get(g, "id"));
    const char* name = yyjson_get_str(yyjson_obj_get(g, "name"));
    const char* slot = yyjson_get_str(yyjson_obj_get(g, "slot"));
    if (!id || !d.id.set(id) || !name || !d.name.set(name) || !slot || !parse_slot(slot, d.slot)) {
      why = "garment: bad id, name or slot";
      break;
    }
    d.layer = static_cast<uint32_t>(num(g, "layer", 2.0f));
    d.thickness = num(g, "thickness", d.thickness);
    d.roughness = num(g, "roughness", d.roughness);
    d.uv_scale = num(g, "uv_scale", 1.0f);
    d.ease = num(g, "ease", 0.0f);
    d.drape = static_cast<uint32_t>(num(g, "drape", 0.0f));
    if (const char* sx = yyjson_get_str(yyjson_obj_get(g, "sex"))) {
      const std::string_view sv(sx);
      if (sv == "female") d.sex = GarmentSex::Female;
      else if (sv == "male") d.sex = GarmentSex::Male;
      else if (sv != "unisex") {
        why = "garment: sex must be \"female\", \"male\" or \"unisex\"";
        break;
      }
    }
    if (const char* m = yyjson_get_str(yyjson_obj_get(g, "modesty"))) {
      const std::string_view mv(m);
      if (mv == "always") d.modesty = Modesty::Always;
      else if (mv == "female") d.modesty = Modesty::Female;
      else {
        why = "garment: modesty must be \"always\" or \"female\"";
        break;
      }
    }
    if (yyjson_val* rep = yyjson_obj_get(g, "replaces")) {
      size_t ri, rn;
      yyjson_val* r;
      yyjson_arr_foreach(rep, ri, rn, r) {
        const char* rs = yyjson_get_str(r);
        if (!rs || d.replace_count >= GarmentDef::kMaxReplaces || !d.replaces[d.replace_count].set(rs)) {
          why = "garment: replaces must be a list of up to 2 garment ids";
          break;
        }
        ++d.replace_count;
      }
      if (why) break;
    }
    if (const char* tex = yyjson_get_str(yyjson_obj_get(g, "texture"))) {
      if (!d.texture.set(tex)) {
        why = "garment: texture path too long";
        break;
      }
    }
    if (const char* tex = yyjson_get_str(yyjson_obj_get(g, "normal_map")); tex && !d.normal_map.set(tex)) {
      why = "garment: normal_map path too long";
      break;
    }
    if (const char* tex = yyjson_get_str(yyjson_obj_get(g, "rough_map")); tex && !d.rough_map.set(tex)) {
      why = "garment: rough_map path too long";
      break;
    }
    if (yyjson_val* c = yyjson_obj_get(g, "color"))
      for (int k = 0; k < 3; ++k) d.color[k] = static_cast<float>(yyjson_get_num(yyjson_arr_get(c, static_cast<size_t>(k))));
    size_t ri, rn;
    yyjson_val* r;
    yyjson_arr_foreach(yyjson_obj_get(g, "cover"), ri, rn, r) {
      GarmentRule rule;
      const bool mirror = yyjson_get_bool(yyjson_obj_get(r, "mirror"));
      if (yyjson_val* band = yyjson_obj_get(r, "band")) {
        rule.kind = GarmentRule::Kind::Band;
        rule.lo = num(band, "y_from", -1e9f);
        rule.hi = num(band, "y_to", 1e9f);
        rule.x_max = num(band, "x_max", 1e9f);
        if (const char* bj = yyjson_get_str(yyjson_obj_get(band, "joint"))) {  // heights relative to a joint
          const int32_t j = body.joint(bj);
          if (j < 0) {
            why = "garment: a band names an unknown joint";
            break;
          }
          rule.lo += body.joint_rest_y(static_cast<uint32_t>(j));
          rule.hi += body.joint_rest_y(static_cast<uint32_t>(j));
        }
        d.rules.push_back(rule);
        continue;
      }
      if (yyjson_val* reg = yyjson_obj_get(r, "region")) {
        rule.kind = GarmentRule::Kind::Region;
        const char* view = yyjson_get_str(yyjson_obj_get(reg, "view"));
        rule.view = view && std::strcmp(view, "back") == 0 ? -1.0f : 1.0f;
        for (int side = 0; side < (mirror ? 2 : 1); ++side) {
          rule.first = static_cast<uint32_t>(d.poly.size());
          size_t pi, pn;
          yyjson_val* pt;
          yyjson_arr_foreach(yyjson_obj_get(reg, "poly"), pi, pn, pt) {
            const float x = static_cast<float>(yyjson_get_num(yyjson_arr_get(pt, 0)));
            d.poly.push_back({side ? -x : x, static_cast<float>(yyjson_get_num(yyjson_arr_get(pt, 1)))});
          }
          rule.count = static_cast<uint32_t>(d.poly.size()) - rule.first;
          if (rule.count < 3) {
            why = "garment: a region needs a polygon of 3 or more points";
            break;
          }
          d.rules.push_back(rule);
        }
        if (why) break;
        continue;
      }
      if (yyjson_val* strip = yyjson_obj_get(r, "strip")) {
        rule.kind = GarmentRule::Kind::Strip;
        rule.width = num(strip, "width", 0.01f);
        for (int side = 0; side < (mirror ? 2 : 1); ++side) {
          // Snap the points to the body, then sample the polyline every 3 mm on the surface.
          core::Array<Vec3> anchors;
          size_t pi, pn;
          yyjson_val* pt;
          yyjson_arr_foreach(yyjson_obj_get(strip, "points"), pi, pn, pt) {
            const char* face = yyjson_get_str(yyjson_obj_get(pt, "face"));
            const float x = num(pt, "x", 0.0f);
            anchors.push_back(body.surface_point(side ? -x : x, num(pt, "y", 0.0f), face && std::strcmp(face, "back") == 0 ? -1.0f : 1.0f));
          }
          if (anchors.size() < 2) {
            why = "garment: a strip needs 2 or more points";
            break;
          }
          rule.first = static_cast<uint32_t>(d.samples.size());
          for (size_t k = 0; k + 1 < anchors.size(); ++k) {
            const float len = math::length(anchors[k + 1] - anchors[k]);
            const uint32_t steps = std::max(1u, static_cast<uint32_t>(len / 0.003f));
            for (uint32_t s = 0; s < steps; ++s)
              d.samples.push_back(body.project_to_surface(anchors[k] + (anchors[k + 1] - anchors[k]) * (static_cast<float>(s) / steps)));
          }
          d.samples.push_back(anchors.back());
          // Projection onto the nearest vertex's tangent plane jumps a little from vertex to vertex:
          // smooth the centre line (ends fixed) so straps and strings run as clean curves.
          for (int pass = 0; pass < 6; ++pass) {
            Vec3 prev = d.samples[rule.first];
            for (size_t k = rule.first + 1; k + 1 < d.samples.size(); ++k) {
              const Vec3 cur = d.samples[k];
              d.samples[k] = (prev + cur * 2.0f + d.samples[k + 1]) * 0.25f;
              prev = cur;
            }
          }
          rule.count = static_cast<uint32_t>(d.samples.size()) - rule.first;
          d.rules.push_back(rule);
        }
        if (why) break;
        continue;
      }
      const char* jn = yyjson_get_str(yyjson_obj_get(r, "joint"));
      const int32_t j = jn ? body.joint(jn) : -1;
      if (j < 0) {
        why = "garment: a cover rule names an unknown joint";
        break;
      }
      rule.joint = static_cast<uint32_t>(j);
      rule.ref = rule.joint;
      if (const char* ref = yyjson_get_str(yyjson_obj_get(r, "ref"))) {
        const int32_t rj = body.joint(ref);
        if (rj < 0) {
          why = "garment: a cover rule's ref names an unknown joint";
          break;
        }
        rule.ref = static_cast<uint32_t>(rj);
      }
      rule.use_height = yyjson_obj_get(r, "y_from") || yyjson_obj_get(r, "y_to");
      rule.lo = num(r, rule.use_height ? "y_from" : "from", -1e9f);
      rule.hi = num(r, rule.use_height ? "y_to" : "to", 1e9f);
      rule.min_weight = num(r, "min_weight", 0.0f);
      d.rules.push_back(rule);
    }
    if (why) break;
    if (d.rules.empty()) {
      why = "garment: no cover rules";
      break;
    }
    out.push_back(static_cast<GarmentDef&&>(d));
  }
  yyjson_doc_free(doc);
  return why ? fail(why) : true;
}

const GarmentDef* find_garment(const core::Array<GarmentDef>& defs, std::string_view id) {
  for (const GarmentDef& d : defs)
    if (d.id.view() == id) return &d;
  return nullptr;
}

bool garment_fits(const GarmentDef& def, float sex) {
  return def.sex == GarmentSex::Unisex || (def.sex == GarmentSex::Female) == (sex >= 0.5f);
}

void worn_garments(const core::Array<GarmentDef>& defs, const DnaId* requested, uint32_t count, float sex,
                   core::Array<const GarmentDef*>& out) {
  out.clear();
  auto requested_has = [&](std::string_view id) {
    for (uint32_t i = 0; i < count; ++i)
      if (requested[i].view() == id) return true;
    return false;
  };
  auto replaced = [&](std::string_view id) {
    for (uint32_t i = 0; i < count; ++i)
      if (const GarmentDef* r = find_garment(defs, requested[i].view()); r && garment_fits(*r, sex))
        for (uint32_t k = 0; k < r->replace_count; ++k)
          if (r->replaces[k].view() == id) return true;
    return false;
  };
  for (const GarmentDef& d : defs) {
    const bool applies = d.modesty == Modesty::Always || (d.modesty == Modesty::Female && sex >= 0.5f);
    if (applies && !requested_has(d.id.view()) && !replaced(d.id.view())) out.push_back(&d);
  }
  for (uint32_t i = 0; i < count; ++i)
    if (const GarmentDef* d = find_garment(defs, requested[i].view()); d && garment_fits(*d, sex)) out.push_back(d);
}

bool build_garment(const GarmentDef& def, const GarmentBody& body, GarmentMesh& out) {
  ZoneScopedN("build_garment");
  const uint32_t nv = body.vertex_count(), nt = body.triangle_count();
  const uint32_t* tris = body.triangles();
  out.source.clear();
  out.source_b.clear();
  out.source_c.clear();
  out.bu.clear();
  out.bv.clear();
  out.lift.clear();
  out.indices.clear();
  out.body_triangles.clear();
  out.shell_body.clear();
  out.offset = def.thickness + kLayerGap * static_cast<float>(def.layer);
  out.ease = def.ease;
  out.drape = def.drape;
  out.canon.clear();
  out.canon_anchor.clear();
  out.adj_offset.clear();
  out.adj.clear();
  // 1. Fields at the body vertices (welded, so both sides of a UV seam agree): all rules, and the
  //    bone rules alone (those are per vertex: inside triangles they're interpolated).
  bool shapes = false;
  for (const GarmentRule& r : def.rules) shapes = shapes || r.kind != GarmentRule::Kind::Bone;
  core::Array<float> fv, fb;
  fv.resize(nv);
  fb.resize(nv);
  for (uint32_t v = 0; v < nv; ++v) {
    const uint32_t w = body.weld(v);
    if (w != v) {  // the weld target is the lowest index: already computed
      fv[v] = fv[w];
      fb[v] = fb[w];
      continue;
    }
    float all = -1e9f, bones = -1e9f;
    for (const GarmentRule& r : def.rules) {
      const float x = body.field(def, r, v);
      all = std::max(all, x);
      if (r.kind == GarmentRule::Kind::Bone) bones = std::max(bones, x);
    }
    fv[v] = all;
    fb[v] = bones;
  }
  // 2. Grid points. A body triangle near the garment's edge is split into kSub x kSub small
  //    triangles; grid point (i, j) has barycentric (u, v) = (i, j) / n on (a, b, c). Keys: corners
  //    by vertex, edge points by (edge, step), interior points by (triangle, i, j); render keys use
  //    the real vertices (UV seams keep their copies), canonical keys the welded ones.
  constexpr uint32_t kSub = 4;
  struct Key {
    uint64_t hi, lo;
    bool operator<(const Key& o) const { return hi != o.hi ? hi < o.hi : lo < o.lo; }
  };
  auto grid_key = [&](uint32_t t, uint32_t va, uint32_t vb, uint32_t vc, uint32_t n, uint32_t i, uint32_t j, bool weld) {
    const uint32_t wa = n - i - j;
    auto id = [&](uint32_t v) { return weld ? body.weld(v) : v; };
    if ((wa == n) || (i == n) || (j == n)) return Key{0, id(wa == n ? va : i == n ? vb : vc)};
    uint32_t p, q, wq;  // edge p-q, weight of q (in units of 1/n), p < q
    if (j == 0) p = id(va), q = id(vb), wq = i;
    else if (i == 0) p = id(va), q = id(vc), wq = j;
    else if (wa == 0) p = id(vb), q = id(vc), wq = j;
    else return Key{(uint64_t{2} << 60) | (uint64_t{n} << 48) | (uint64_t{i} << 24) | j, t};
    if (p > q) std::swap(p, q), wq = n - wq;
    // Normalise the step to kSub units so a subdivided and an unsubdivided neighbour agree on corners.
    return Key{(uint64_t{1} << 60) | (uint64_t{wq * (kSub / n)} << 48), (uint64_t{p} << 32) | q};
  };
  std::map<Key, float> field_of;  // by canonical key: one value per surface point
  auto add_vertex = [&](uint32_t a, uint32_t b, uint32_t c, float u, float v, float lift) {
    out.source.push_back(a);
    out.source_b.push_back(b);
    out.source_c.push_back(c);
    out.bu.push_back(u);
    out.bv.push_back(v);
    out.lift.push_back(lift);
    return static_cast<uint32_t>(out.source.size() - 1);
  };
  // Shell vertices are keyed by a pair of grid keys: (p, p) for a grid point, (p, q) sorted for the
  // cut on the small edge p-q. Render and canonical keys are kept apart (see above).
  using PairKey = std::pair<Key, Key>;
  std::map<PairKey, uint32_t> render_of2, canon_of2;
  auto shell_vertex = [&](const PairKey& rk, const PairKey& ck, uint32_t a, uint32_t b, uint32_t c, float u, float v) {
    const auto it = render_of2.find(rk);
    if (it != render_of2.end()) return it->second;
    const uint32_t id = add_vertex(a, b, c, u, v, out.offset);
    render_of2.emplace(rk, id);
    const auto cit = canon_of2.find(ck);
    if (cit == canon_of2.end()) {
      canon_of2.emplace(ck, static_cast<uint32_t>(out.canon_anchor.size()));
      out.canon.push_back(static_cast<uint32_t>(out.canon_anchor.size()));
      out.canon_anchor.push_back(id);
    } else {
      out.canon.push_back(cit->second);
    }
    return id;
  };
  struct GridPoint {
    Key rk, ck;
    float u, v, f;
  };
  GridPoint g[(kSub + 1) * (kSub + 2) / 2];
  for (uint32_t t = 0; t < nt; ++t) {
    const uint32_t va = tris[t * 3], vb = tris[t * 3 + 1], vc = tris[t * 3 + 2];
    const float fa = fv[va], fbv = fv[vb], fc = fv[vc];
    const Vec3 pa = body.base_position(va), pb = body.base_position(vb), pc = body.base_position(vc);
    const float edge = std::max(std::max(math::length(pb - pa), math::length(pc - pb)), math::length(pa - pc));
    const float lo = std::min(std::min(fa, fbv), fc), hi = std::max(std::max(fa, fbv), fc);
    if (hi <= 0.0f && (!shapes || hi < -edge)) continue;  // clearly outside
    const uint32_t n = shapes && lo < edge ? kSub : 1;     // near an edge of a shape: refine
    uint32_t k = 0;
    bool all_in = true;
    for (uint32_t j = 0; j <= n; ++j)
      for (uint32_t i = 0; i + j <= n; ++i, ++k) {
        GridPoint& gp = g[k];
        gp.u = static_cast<float>(i) / n;
        gp.v = static_cast<float>(j) / n;
        gp.rk = grid_key(t, va, vb, vc, n, i, j, false);
        gp.ck = grid_key(t, va, vb, vc, n, i, j, true);
        const auto it = field_of.find(gp.ck);
        if (it != field_of.end()) {
          gp.f = it->second;
        } else if (n == 1) {
          gp.f = fv[i == 1 ? vb : j == 1 ? vc : va];
          field_of.emplace(gp.ck, gp.f);
        } else {
          const float w0 = 1.0f - gp.u - gp.v;
          const Vec3 p = pa * w0 + pb * gp.u + pc * gp.v;
          const Vec3 nrm = math::normalize_or(body.base_normal(va) * w0 + body.base_normal(vb) * gp.u + body.base_normal(vc) * gp.v,
                                              body.base_normal(va));
          float f = fb[va] * w0 + fb[vb] * gp.u + fb[vc] * gp.v;
          for (const GarmentRule& r : def.rules)
            if (r.kind != GarmentRule::Kind::Bone) f = std::max(f, body.field_at(def, r, p, nrm));
          gp.f = f;
          field_of.emplace(gp.ck, f);
        }
        all_in = all_in && gp.f > 0.0f;
      }
    if (all_in) out.body_triangles.push_back(t);
    auto at = [&](uint32_t i, uint32_t j) -> const GridPoint& {  // row j starts after rows 0..j-1
      return g[j * (n + 1) - (j * (j - 1)) / 2 + i];
    };
    auto vertex_of = [&](const GridPoint& p) { return shell_vertex({p.rk, p.rk}, {p.ck, p.ck}, va, vb, vc, p.u, p.v); };
    auto cut_of = [&](const GridPoint& p, const GridPoint& q) {  // p inside, q outside
      const PairKey rk = q.rk < p.rk ? PairKey{q.rk, p.rk} : PairKey{p.rk, q.rk};
      const PairKey ck = q.ck < p.ck ? PairKey{q.ck, p.ck} : PairKey{p.ck, q.ck};
      const float s = p.f / (p.f - q.f);
      return shell_vertex(rk, ck, va, vb, vc, p.u + (q.u - p.u) * s, p.v + (q.v - p.v) * s);
    };
    auto emit = [&](const GridPoint& p0, const GridPoint& p1, const GridPoint& p2) {
      const GridPoint* v[3] = {&p0, &p1, &p2};
      uint32_t poly[4];
      int m = 0;
      for (int e = 0; e < 3; ++e) {
        const GridPoint& p = *v[e];
        const GridPoint& q = *v[(e + 1) % 3];
        const bool pin = p.f > 0.0f, qin = q.f > 0.0f;
        if (pin) poly[m++] = vertex_of(p);
        if (pin != qin) poly[m++] = pin ? cut_of(p, q) : cut_of(q, p);
      }
      for (int e = 1; e + 1 < m; ++e) {
        out.indices.push_back(poly[0]);
        out.indices.push_back(poly[e]);
        out.indices.push_back(poly[e + 1]);
        out.shell_body.push_back(t);
      }
    };
    for (uint32_t j = 0; j < n; ++j)
      for (uint32_t i = 0; i + j < n; ++i) {
        emit(at(i, j), at(i + 1, j), at(i, j + 1));
        if (i + j + 1 < n) emit(at(i + 1, j), at(i + 1, j + 1), at(i, j + 1));
      }
  }
  if (out.indices.empty()) return false;
  out.shell_triangles = static_cast<uint32_t>(out.indices.size() / 3);
  const size_t shell_count = out.source.size();
  // 4. Hem: every shell edge used by only one shell triangle is open (keyed by canonical vertices,
  //    so a UV seam isn't). A strip from the edge down to just above the skin closes it.
  struct Edge {
    uint32_t a, b;  // as wound in the triangle
    uint64_t key;
  };
  core::Array<Edge> edges;
  for (size_t t = 0; t < out.shell_triangles; ++t)
    for (int k = 0; k < 3; ++k) {
      const uint32_t a = out.indices[t * 3 + static_cast<size_t>(k)], b = out.indices[t * 3 + static_cast<size_t>((k + 1) % 3)];
      const uint32_t ca = out.canon[a], cb = out.canon[b];
      edges.push_back({a, b, (uint64_t{std::min(ca, cb)} << 32) | std::max(ca, cb)});
    }
  std::sort(edges.begin(), edges.end(), [](const Edge& x, const Edge& y) { return x.key < y.key; });
  core::Array<int32_t> inner;  // shell vertex -> hem inner vertex
  inner.resize(shell_count);
  for (int32_t& i : inner) i = -1;
  constexpr float kHemLift = 0.0005f;  // inner edge just above the skin
  for (size_t i = 0; i < edges.size();) {
    size_t j = i + 1;
    while (j < edges.size() && edges[j].key == edges[i].key) ++j;
    if (j - i == 1) {
      const Edge& e = edges[i];
      auto inner_vertex = [&](uint32_t s) {
        if (inner[s] < 0)
          inner[s] = static_cast<int32_t>(add_vertex(out.source[s], out.source_b[s], out.source_c[s], out.bu[s], out.bv[s], kHemLift));
        return static_cast<uint32_t>(inner[s]);
      };
      const uint32_t ia = inner_vertex(e.a), ib = inner_vertex(e.b);
      // The triangle wound a->b faces out; the strip continues the surface over the edge.
      out.indices.push_back(e.b);
      out.indices.push_back(e.a);
      out.indices.push_back(ia);
      out.indices.push_back(e.b);
      out.indices.push_back(ia);
      out.indices.push_back(ib);
    }
    i = j;
  }
  out.canon.resize(out.source.size());
  for (size_t i = shell_count; i < out.source.size(); ++i) out.canon[i] = GarmentMesh::kHem;
  // 5. Fit topology: neighbours from the shell triangles (unique, sorted: deterministic).
  {
    core::Array<uint64_t> pairs;
    for (size_t t = 0; t < out.shell_triangles; ++t)
      for (int k = 0; k < 3; ++k) {
        const uint32_t a = out.canon[out.indices[t * 3 + static_cast<size_t>(k)]];
        const uint32_t b = out.canon[out.indices[t * 3 + static_cast<size_t>((k + 1) % 3)]];
        pairs.push_back((uint64_t{a} << 32) | b);
        pairs.push_back((uint64_t{b} << 32) | a);
      }
    std::sort(pairs.begin(), pairs.end());
    const uint32_t nc = static_cast<uint32_t>(out.canon_anchor.size());
    out.adj_offset.resize(nc + 1);
    uint32_t c = 0;
    out.adj_offset[0] = 0;
    for (size_t i = 0; i < pairs.size(); ++i) {
      if (i > 0 && pairs[i] == pairs[i - 1]) continue;
      const uint32_t from = static_cast<uint32_t>(pairs[i] >> 32);
      while (c < from) out.adj_offset[++c] = static_cast<uint32_t>(out.adj.size());
      out.adj.push_back(static_cast<uint32_t>(pairs[i]));
    }
    while (c < nc) out.adj_offset[++c] = static_cast<uint32_t>(out.adj.size());
  }
  return true;
}

void fit_garment(const GarmentMesh& g, const Vec3* bp, const Vec3* bn, Vec3* op, Vec3* on, float* layer_floor) {
  ZoneScopedN("fit_garment");
  const uint32_t nc = static_cast<uint32_t>(g.canon_anchor.size());
  core::Array<Vec3> cp, tmp, cn, ap, an;
  cp.resize(nc);
  tmp.resize(nc);
  cn.resize(nc);
  ap.resize(nc);
  an.resize(nc);
  // Anchors on the shaped body (cut vertices sit between two body vertices).
  for (uint32_t c = 0; c < nc; ++c) {
    const uint32_t i = g.canon_anchor[c];
    ap[c] = g.anchor(i, bp);
    an[c] = math::normalize_or(g.anchor(i, bn), bn[g.source[i]]);
  }
  // 1. Lift every canonical vertex to thickness + layer gap + ease.
  const float lift = g.offset + g.ease;
  for (uint32_t c = 0; c < nc; ++c) cp[c] = ap[c] + an[c] * lift;
  // 2. Drape: Taubin smoothing (a shrink step and an inflate step per pass, so the garment keeps its
  //    size) lets the fabric span hollows. 3. Keep it off the skin: never closer than the minimum
  //    offset, never further than a few times its ease (so open edges don't balloon).
  // Lowest lift per canonical vertex: the offset, or just above the garments under it.
  core::Array<float> lo;
  lo.resize(nc);
  for (uint32_t c = 0; c < nc; ++c) {
    lo[c] = g.offset;
    if (!layer_floor) continue;
    const uint32_t i = g.canon_anchor[c];
    const float w0 = 1.0f - g.bu[i] - g.bv[i];
    const float under = layer_floor[g.source[i]] * w0 + layer_floor[g.source_b[i]] * g.bu[i] + layer_floor[g.source_c[i]] * g.bv[i];
    if (under > 0.0f) lo[c] = std::max(lo[c], under + 2.0f * kLayerGap);  // 2 gaps: drape slides vertices sideways a little
  }
  for (uint32_t c = 0; c < nc; ++c) cp[c] = ap[c] + an[c] * std::max(lift, lo[c]);
  const float max_lift = g.offset + 3.0f * g.ease + 0.002f;
  auto pass = [&](float k) {
    for (uint32_t c = 0; c < nc; ++c) {
      const uint32_t b = g.adj_offset[c], e = g.adj_offset[c + 1];
      if (e == b) {
        tmp[c] = cp[c];
        continue;
      }
      Vec3 avg{0, 0, 0};
      for (uint32_t i = b; i < e; ++i) avg += cp[g.adj[i]];
      avg = avg / static_cast<float>(e - b);
      tmp[c] = cp[c] + (avg - cp[c]) * k;
    }
    for (uint32_t c = 0; c < nc; ++c) cp[c] = tmp[c];
  };
  auto constrain = [&]() {
    for (uint32_t c = 0; c < nc; ++c) {
      const float d = math::dot(cp[c] - ap[c], an[c]);
      if (d < lo[c]) cp[c] += an[c] * (lo[c] - d);
      else if (d > std::max(max_lift, lo[c])) cp[c] -= an[c] * (d - std::max(max_lift, lo[c]));
    }
  };
  for (uint32_t it = 0; it < g.drape; ++it) {
    pass(0.5f);
    pass(-0.53f);
    constrain();
  }
  constrain();
  if (layer_floor)
    for (uint32_t c = 0; c < nc; ++c) {
      const uint32_t i = g.canon_anchor[c];
      const float d = math::dot(cp[c] - ap[c], an[c]);
      const float w[3] = {1.0f - g.bu[i] - g.bv[i], g.bu[i], g.bv[i]};
      const uint32_t v[3] = {g.source[i], g.source_b[i], g.source_c[i]};
      for (int k = 0; k < 3; ++k)
        if (w[k] > 0.0f) layer_floor[v[k]] = std::max(layer_floor[v[k]], d);
    }
  // 4. Normals of the draped surface (area-weighted over the shell triangles, on canonical ids).
  for (Vec3& n : cn) n = Vec3{0, 0, 0};
  for (size_t t = 0; t < g.shell_triangles; ++t) {
    const uint32_t a = g.canon[g.indices[t * 3]], b = g.canon[g.indices[t * 3 + 1]], c = g.canon[g.indices[t * 3 + 2]];
    const Vec3 fn = math::cross(cp[b] - cp[a], cp[c] - cp[a]);
    cn[a] += fn;
    cn[b] += fn;
    cn[c] += fn;
  }
  for (uint32_t c = 0; c < nc; ++c) cn[c] = math::normalize_or(cn[c], an[c]);
  // 5. Write out: shell vertices take their canonical position; a hem's inner edge sits on the skin,
  //    so the open edge shows the fabric's real distance from the body.
  for (size_t i = 0; i < g.source.size(); ++i) {
    const uint32_t c = g.canon[i];
    if (c == GarmentMesh::kHem) {
      const Vec3 n = math::normalize_or(g.anchor(static_cast<uint32_t>(i), bn), bn[g.source[i]]);
      op[i] = g.anchor(static_cast<uint32_t>(i), bp) + n * g.lift[i];
      on[i] = n;
    } else {
      op[i] = cp[c];
      on[i] = cn[c];
    }
  }
}

void visible_triangles(const GarmentBody& body, const GarmentMesh* const* garments, const GarmentDef* const* defs,
                       uint32_t count, core::Array<uint8_t>& body_visible, core::Array<uint8_t>* garment_visible) {
  const uint32_t nt = body.triangle_count();
  body_visible.resize(nt);
  for (uint8_t& v : body_visible) v = 1;
  // Outermost layer covering each body triangle (0 = none).
  core::Array<uint8_t> top;
  top.resize(nt);
  for (uint8_t& v : top) v = 0;
  for (uint32_t g = 0; g < count; ++g)
    for (uint32_t t : garments[g]->body_triangles) {
      body_visible[t] = 0;
      top[t] = static_cast<uint8_t>(std::max<uint32_t>(top[t], defs[g]->layer));
    }
  if (!garment_visible) return;
  for (uint32_t g = 0; g < count; ++g) {
    const GarmentMesh& m = *garments[g];
    core::Array<uint8_t>& vis = garment_visible[g];
    vis.resize(m.indices.size() / 3);
    for (uint8_t& v : vis) v = 1;
    // A shell triangle is hidden when a higher layer fully covers the body triangle under it.
    for (size_t k = 0; k < m.shell_body.size(); ++k)
      if (top[m.shell_body[k]] > defs[g]->layer) vis[k] = 0;
  }
}

void smooth_normals(const Vec3* p, uint32_t nv, const uint32_t* tris, uint32_t nt, const uint32_t* weld, Vec3* out) {
  for (uint32_t v = 0; v < nv; ++v) out[v] = Vec3{0, 0, 0};
  for (uint32_t t = 0; t < nt; ++t) {
    const uint32_t a = tris[t * 3], b = tris[t * 3 + 1], c = tris[t * 3 + 2];
    const Vec3 n = math::cross(p[b] - p[a], p[c] - p[a]);
    out[weld[a]] += n;
    out[weld[b]] += n;
    out[weld[c]] += n;
  }
  for (uint32_t v = 0; v < nv; ++v) out[v] = math::normalize_or(out[weld[v]], Vec3::unit_y());
}

}  // namespace kiln::character
