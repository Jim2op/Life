#include <kiln/character/garment.h>
#include <kiln/core/string_id.h>

#include <tracy/Tracy.hpp>
#include <yyjson.h>

#include <algorithm>
#include <cmath>
#include <cstring>

namespace kiln::character {

using math::Vec3;

GarmentBody::GarmentBody(core::Allocator& a)
    : tris_(a), weld_(a), owner_(a), owner_weight_(a), bone_of_(a), t_(a), height_(a), joint_y_(a) {}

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
  for (const GarmentDef& d : defs) {
    const bool applies = d.modesty == Modesty::Always || (d.modesty == Modesty::Female && sex >= 0.5f);
    if (applies && !requested_has(d.id.view())) out.push_back(&d);
  }
  for (uint32_t i = 0; i < count; ++i)
    if (const GarmentDef* d = find_garment(defs, requested[i].view()); d && garment_fits(*d, sex)) out.push_back(d);
}

bool build_garment(const GarmentDef& def, const GarmentBody& body, GarmentMesh& out) {
  ZoneScopedN("build_garment");
  const uint32_t nv = body.vertex_count(), nt = body.triangle_count();
  const uint32_t* tris = body.triangles();
  out.source.clear();
  out.lift.clear();
  out.indices.clear();
  out.body_triangles.clear();
  out.offset = def.thickness + kLayerGap * static_cast<float>(def.layer);
  out.ease = def.ease;
  out.drape = def.drape;
  out.canon.clear();
  out.canon_source.clear();
  out.adj_offset.clear();
  out.adj.clear();
  core::Array<uint8_t> covered;
  covered.resize(nv);
  for (uint32_t v = 0; v < nv; ++v) {
    covered[v] = 0;
    for (const GarmentRule& r : def.rules)
      if (body.covers(r, v)) {
        covered[v] = 1;
        break;
      }
  }
  // Shell: every body triangle with all three corners covered; one shell vertex per body vertex.
  core::Array<int32_t> shell;
  shell.resize(nv);
  for (int32_t& s : shell) s = -1;
  auto shell_vertex = [&](uint32_t v) {
    if (shell[v] < 0) {
      shell[v] = static_cast<int32_t>(out.source.size());
      out.source.push_back(v);
      out.lift.push_back(out.offset);
    }
    return static_cast<uint32_t>(shell[v]);
  };
  for (uint32_t t = 0; t < nt; ++t) {
    const uint32_t a = tris[t * 3], b = tris[t * 3 + 1], c = tris[t * 3 + 2];
    if (!covered[a] || !covered[b] || !covered[c]) continue;
    out.body_triangles.push_back(t);
    out.indices.push_back(shell_vertex(a));
    out.indices.push_back(shell_vertex(b));
    out.indices.push_back(shell_vertex(c));
  }
  if (out.indices.empty()) return false;
  // Hem: every shell edge used by only one shell triangle is an open edge. A strip from the shell
  // edge down to just above the skin closes it (the fabric's visible thickness at cuffs and hems).
  // Edges as (min, max) pairs of shell vertices, counted with their triangle's winding.
  struct Edge {
    uint32_t a, b;  // as wound in the triangle
    uint64_t key;
  };
  core::Array<Edge> edges;
  const size_t shell_tris = out.indices.size() / 3;
  for (size_t t = 0; t < shell_tris; ++t)
    for (int k = 0; k < 3; ++k) {
      const uint32_t a = out.indices[t * 3 + static_cast<size_t>(k)], b = out.indices[t * 3 + static_cast<size_t>((k + 1) % 3)];
      // Keyed by welded body vertices: across a UV seam the two sides use different (copied) vertices
      // but the same positions, and that edge isn't open.
      const uint32_t wa = body.weld(out.source[a]), wb = body.weld(out.source[b]);
      edges.push_back({a, b, (uint64_t{std::min(wa, wb)} << 32) | std::max(wa, wb)});
    }
  std::sort(edges.begin(), edges.end(), [](const Edge& x, const Edge& y) { return x.key < y.key; });
  core::Array<int32_t> inner;  // shell vertex -> hem inner vertex
  inner.resize(out.source.size());
  for (int32_t& i : inner) i = -1;
  constexpr float kHemLift = 0.0005f;  // inner edge just above the skin
  for (size_t i = 0; i < edges.size();) {
    size_t j = i + 1;
    while (j < edges.size() && edges[j].key == edges[i].key) ++j;
    if (j - i == 1) {
      const Edge& e = edges[i];
      auto inner_vertex = [&](uint32_t s) {
        if (inner[s] < 0) {
          inner[s] = static_cast<int32_t>(out.source.size());
          out.source.push_back(out.source[s]);
          out.lift.push_back(kHemLift);
        }
        return static_cast<uint32_t>(inner[s]);
      };
      const uint32_t ia = inner_vertex(e.a), ib = inner_vertex(e.b);
      // The triangle wound a->b faces out; the strip continues the surface over the edge: b, a, ia
      // and b, ia, ib keep the outward winding on the edge's outside.
      out.indices.push_back(e.b);
      out.indices.push_back(e.a);
      out.indices.push_back(ia);
      out.indices.push_back(e.b);
      out.indices.push_back(ia);
      out.indices.push_back(ib);
    }
    i = j;
  }
  // Fit topology: weld shell vertices by their welded body vertex, then neighbours from the shell
  // triangles (unique, sorted: deterministic).
  {
    core::Array<int32_t> canon_of_body;  // welded body vertex -> canonical id
    canon_of_body.resize(nv);
    for (int32_t& c : canon_of_body) c = -1;
    out.canon.resize(out.source.size());
    for (size_t i = 0; i < out.source.size(); ++i) {
      if (out.lift[i] < out.offset * 0.5f) {  // hem inner vertex
        out.canon[i] = GarmentMesh::kHem;
        continue;
      }
      const uint32_t w = body.weld(out.source[i]);
      if (canon_of_body[w] < 0) {
        canon_of_body[w] = static_cast<int32_t>(out.canon_source.size());
        out.canon_source.push_back(out.source[i]);
      }
      out.canon[i] = static_cast<uint32_t>(canon_of_body[w]);
    }
    core::Array<uint64_t> pairs;
    for (size_t t = 0; t < shell_tris; ++t)
      for (int k = 0; k < 3; ++k) {
        const uint32_t a = out.canon[out.indices[t * 3 + static_cast<size_t>(k)]];
        const uint32_t b = out.canon[out.indices[t * 3 + static_cast<size_t>((k + 1) % 3)]];
        pairs.push_back((uint64_t{a} << 32) | b);
        pairs.push_back((uint64_t{b} << 32) | a);
      }
    std::sort(pairs.begin(), pairs.end());
    const uint32_t nc = static_cast<uint32_t>(out.canon_source.size());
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

void fit_garment(const GarmentMesh& g, const Vec3* bp, const Vec3* bn, Vec3* op, Vec3* on) {
  ZoneScopedN("fit_garment");
  const uint32_t nc = static_cast<uint32_t>(g.canon_source.size());
  core::Array<Vec3> cp, tmp, cn;
  cp.resize(nc);
  tmp.resize(nc);
  cn.resize(nc);
  // 1. Lift every canonical vertex to thickness + layer gap + ease.
  const float lift = g.offset + g.ease;
  for (uint32_t c = 0; c < nc; ++c) cp[c] = bp[g.canon_source[c]] + bn[g.canon_source[c]] * lift;
  // 2. Drape: Taubin smoothing (a shrink step and an inflate step per pass, so the garment keeps its
  //    size) lets the fabric span hollows. 3. Keep it off the skin: never closer than the minimum
  //    offset, never further than a few times its ease (so open edges don't balloon).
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
      const Vec3 s = bp[g.canon_source[c]], n = bn[g.canon_source[c]];
      const float d = math::dot(cp[c] - s, n);
      if (d < g.offset) cp[c] += n * (g.offset - d);
      else if (d > max_lift) cp[c] -= n * (d - max_lift);
    }
  };
  for (uint32_t it = 0; it < g.drape; ++it) {
    pass(0.5f);
    pass(-0.53f);
    constrain();
  }
  constrain();
  // 4. Normals of the draped surface (area-weighted over the shell triangles, on canonical ids).
  for (Vec3& n : cn) n = Vec3{0, 0, 0};
  for (size_t t = 0; t + 2 < g.indices.size(); t += 3) {
    const uint32_t a = g.canon[g.indices[t]], b = g.canon[g.indices[t + 1]], c = g.canon[g.indices[t + 2]];
    if (a == GarmentMesh::kHem || b == GarmentMesh::kHem || c == GarmentMesh::kHem) continue;  // hem strips
    const Vec3 fn = math::cross(cp[b] - cp[a], cp[c] - cp[a]);
    cn[a] += fn;
    cn[b] += fn;
    cn[c] += fn;
  }
  for (uint32_t c = 0; c < nc; ++c) cn[c] = math::normalize_or(cn[c], bn[g.canon_source[c]]);
  // 5. Write out: shell vertices take their canonical position; a hem's inner edge sits on the skin,
  //    so the open edge shows the fabric's real distance from the body.
  for (size_t i = 0; i < g.source.size(); ++i) {
    const uint32_t c = g.canon[i];
    if (c == GarmentMesh::kHem) {
      const uint32_t v = g.source[i];
      op[i] = bp[v] + bn[v] * g.lift[i];
      on[i] = bn[v];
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
    // Shell triangles come first, one per body triangle, in body_triangles order.
    for (size_t k = 0; k < m.body_triangles.size(); ++k)
      if (top[m.body_triangles[k]] > defs[g]->layer) vis[k] = 0;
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
