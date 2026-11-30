#include "creator_preview.h"

#include <kiln/character/proxy_fit.h>
#include <kiln/character/skin_tone.h>
#include <kiln/core/log.h>
#include <kiln/core/string_id.h>
#include <kiln/rhi/uploader.h>

#include <tracy/Tracy.hpp>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace kiln::sandbox {

using namespace math;

namespace {

bool read(const char* dir, const char* rel, core::Blob& out) {
  char path[700];
  std::snprintf(path, sizeof(path), "%s/%s", dir, rel);
  if (core::read_file(path, core::default_allocator(), out) != core::FileError::None) {
    KILN_LOG_ERROR("creator", "cannot read %s", path);
    return false;
  }
  return true;
}

struct Rng {
  uint64_t s;
  uint64_t next() {
    uint64_t z = (s += 0x9E3779B97F4A7C15ull);
    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
    z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
    return z ^ (z >> 31);
  }
  float unit() { return static_cast<float>(next() >> 40) / static_cast<float>(1u << 24); }
};

// Iris colours (MakeHuman eye materials, CC0), indexed by DNA eyes.iris.
const char* const kIris[CreatorPreview::kIrisCount] = {
    "textures/eye_brown.ktex", "textures/eye_brownlight.ktex", "textures/eye_blue.ktex", "textures/eye_deepblue.ktex",
    "textures/eye_bluegreen.ktex", "textures/eye_green.ktex", "textures/eye_grey.ktex", "textures/eye_ice.ktex"};

// Hairstyles (MakeHuman CC0 hair cards, cooked as characters/hair_<name>.kmesh/.kfit + texture).
const char* const kHairStyles[CreatorPreview::kHairStyleCount] = {"short02", "short04", "bob02", "long01", "ponytail01", "afro01"};

}  // namespace

bool CreatorPreview::init(rhi::Device& device, VkPipelineLayout layout, const char* shader_dir, VkPipelineCache cache,
                          const char* cooked_dir, const char* specs_dir) {
  ZoneScopedN("CreatorPreview::init");
  device_ = &device;
  cooked_dir_ = cooked_dir;
  if (!read(cooked_dir, "characters/mh_base.kmesh", mesh_blob_) || !read(cooked_dir, "characters/mh_base.krig", rig_blob_))
    return false;
  if (!mesh_.open(mesh_blob_.data(), mesh_blob_.size()) || !rig_.open(rig_blob_.data(), rig_blob_.size()) || !mesh_.skinned()) {
    KILN_LOG_ERROR("creator", "cooked body/rig invalid or not skinned: re-cook data/cook_makehuman.json");
    return false;
  }
  for (const char* rel : {"body_sliders.json", "face_sliders.json"}) {
    core::Blob b;
    if (!read(specs_dir, rel, b)) return false;
    const character::SliderSet set = std::strstr(rel, "face") ? character::SliderSet::Face : character::SliderSet::Body;
    const char* err = nullptr;
    if (!catalogue_.load_json(reinterpret_cast<const char*>(b.data()), b.size(), set, &err)) {
      KILN_LOG_ERROR("creator", "%s: %s", rel, err ? err : "?");
      return false;
    }
  }
  core::Blob macro;
  if (!read(specs_dir, "makehuman_macro.json", macro)) return false;
  for (const asset::MorphTarget& t : mesh_.morphs()) morph_ids_.push_back(t.name);
  const uint32_t nm = static_cast<uint32_t>(morph_ids_.size());
  const char* err = nullptr;
  if (!model_.init(catalogue_, reinterpret_cast<const char*>(macro.data()), macro.size(), morph_ids_.data(), nm, &err)) {
    KILN_LOG_ERROR("creator", "shape model: %s", err ? err : "?");
    return false;
  }
  if (!body_.init(mesh_, model_) || !fitter_.init(rig_, morph_ids_.data(), nm)) {
    KILN_LOG_ERROR("creator", "body builder / skeleton fitter init failed");
    return false;
  }
  if (!garment_body_.init(mesh_, rig_)) {
    KILN_LOG_ERROR("creator", "garment body init failed");
    return false;
  }
  {
    core::Blob g;
    char path[700];
    std::snprintf(path, sizeof(path), "%s/../defs/garments.json", specs_dir);
    const char* gerr = nullptr;
    if (core::read_file(path, core::default_allocator(), g) != core::FileError::None ||
        !character::load_garments(reinterpret_cast<const char*>(g.data()), g.size(), garment_body_, garment_defs_, &gerr)) {
      KILN_LOG_ERROR("creator", "cannot load garments %s: %s", path, gerr ? gerr : "read failed");
      return false;
    }
  }
  neck_ = rig_.find_joint(core::StringId("neck_01").value());
  head_ = rig_.find_joint(core::StringId("head").value());
  spine_ = rig_.find_joint(core::StringId("spine_02").value());
  upperarm_l_ = rig_.find_joint(core::StringId("upperarm_l").value());
  upperarm_r_ = rig_.find_joint(core::StringId("upperarm_r").value());

  // Seam welding for smooth normals: bit-identical base positions share one normal.
  const uint32_t nv = mesh_.vertex_count();
  {
    core::Array<uint32_t> order;
    order.resize(nv);
    for (uint32_t i = 0; i < nv; ++i) order[i] = i;
    const Vec3* b = body_.base_positions();
    std::sort(order.begin(), order.end(), [&](uint32_t x, uint32_t y) {
      if (b[x].x != b[y].x) return b[x].x < b[y].x;
      if (b[x].y != b[y].y) return b[x].y < b[y].y;
      if (b[x].z != b[y].z) return b[x].z < b[y].z;
      return x < y;
    });
    weld_.resize(nv);
    for (uint32_t i = 0; i < nv; ++i) {
      const uint32_t v = order[i];
      const bool same = i > 0 && b[order[i - 1]].x == b[v].x && b[order[i - 1]].y == b[v].y && b[order[i - 1]].z == b[v].z;
      weld_[v] = same ? weld_[order[i - 1]] : v;
    }
  }
  positions_.resize(nv);
  weights_.resize(nm);
  rest_.resize(nv);
  for (uint32_t v = 0; v < nv; ++v) {
    const Vec2 uv = mesh_.uv(v);
    rest_[v] = {{0, 0, 0}, {0, 1, 0}, {uv.x, uv.y}};
  }
  if (!skinner_.init(device, layout, shader_dir, cache)) {
    KILN_LOG_ERROR("creator", "GPU skinner init failed (skin.cs.spv in %s?)", shader_dir);
    return false;
  }
  render::SkinMeshDesc sd;
  sd.rest = rest_.data();
  sd.skin = mesh_.skin().data;
  sd.vertex_count = nv;
  sd.joint_count = rig_.joint_count();
  if (!skinner_.create(sd, skinned_)) {
    KILN_LOG_ERROR("creator", "GPU skinned mesh creation failed");
    return false;
  }
  // Index buffer (GPU only).
  index_count_ = mesh_.index_count();
  core::Array<uint32_t> idx;
  idx.resize(index_count_);
  for (uint32_t i = 0; i < index_count_; ++i) idx[i] = mesh_.index(i);
  if (!rhi::create_buffer(device, size_t{index_count_} * 4, VK_BUFFER_USAGE_INDEX_BUFFER_BIT, rhi::MemoryUsage::Upload, indices_))
    return false;
  std::memcpy(indices_.mapped, idx.data(), idx.size() * 4);
  rhi::flush_buffer(device, indices_);
  visible_index_count_ = index_count_;
  normals_.resize(nv);
  const uint32_t nj = rig_.joint_count();
  local_.resize(nj);
  model_pose_.resize(nj);
  matrices_.resize(nj);
  dual_quats_.resize(size_t{nj} * 8);
  joint_pos_.resize(nj);
  if (!load_eyes(cooked_dir)) return false;
  fixed_parts_ = part_count_;
  character::CharacterDNA neutral;
  neutral.sex = 0.0f;
  return set_dna(neutral);
}

bool CreatorPreview::set_dna(const character::CharacterDNA& dna) {
  ZoneScopedN("CreatorPreview::set_dna");
  dna_ = dna;
  body_.build(dna_, nullptr, nullptr, positions_.data(), weights_.data());
  fitter_.build_skeleton(weights_.data(), skeleton_, joint_pos_.data());
  // Smooth normals over welded positions (area-weighted face normals).
  const uint32_t nv = mesh_.vertex_count();
  character::smooth_normals(positions_.data(), nv, body_.triangles(), body_.triangle_count(), body_.weld(), normals_.data());
  float lo = 1e9f, hi = -1e9f;
  for (uint32_t v = 0; v < nv; ++v) {
    const Vec3 p = positions_[v], n = normals_[v];
    rest_[v].position[0] = p.x, rest_[v].position[1] = p.y, rest_[v].position[2] = p.z;
    rest_[v].normal[0] = n.x, rest_[v].normal[1] = n.y, rest_[v].normal[2] = n.z;
    lo = std::min(lo, p.y);
    hi = std::max(hi, p.y);
  }
  floor_offset_ = -lo;
  height_ = hi - lo;
  // The GPU may still read the old rest pose for frames in flight; the sandbox only rebuilds on a
  // key press, so wait for the device rather than double-buffering the rest buffer.
  vkDeviceWaitIdle(device_->device());
  skinner_.set_rest(skinned_, rest_.data());
  setup_jiggle();
  if (!apply_hair()) return false;
  place_parts(joint_pos_.data());
  // Modesty clothes depend on the body: re-apply the outfit when that changes.
  if (garment_defs_.size() > 0 && (female_ != (dna_.sex >= 0.5f) || !outfit_applied_)) {
    outfit_applied_ = true;
    return apply_outfit();
  }
  refit_garments();
  return true;
}

bool CreatorPreview::load_eyes(const char* cooked_dir) {
  const int32_t jl = rig_.find_joint(core::StringId("eye_l").value());
  const int32_t jr = rig_.find_joint(core::StringId("eye_r").value());
  Part& p = parts_[part_count_];
  if (jl < 0 || jr < 0 || !read(cooked_dir, "characters/eyes_high.kmesh", p.blob) || !p.mesh.open(p.blob.data(), p.blob.size())) {
    KILN_LOG_WARN("creator", "no eyes (re-cook data/cook_makehuman.json?)");
    return true;
  }
  // The eye mesh is in its own frame: anchor each eyeball on its centre, so its joint places it.
  // The rig's base joint positions say which side is which.
  core::Array<float> zero;
  zero.resize(morph_ids_.size());
  for (float& w : zero) w = 0.0f;
  fitter_.fit(zero.data(), joint_pos_.data(), nullptr);
  const bool l_pos_x = joint_pos_[static_cast<uint32_t>(jl)].x > joint_pos_[static_cast<uint32_t>(jr)].x;
  const uint32_t nv = p.mesh.vertex_count();
  Vec3 sum[2] = {{0, 0, 0}, {0, 0, 0}};
  uint32_t count[2] = {0, 0};
  for (uint32_t v = 0; v < nv; ++v) {
    const Vec3 x = p.mesh.position(v);
    const uint32_t s = (x.x > 0.0f) == l_pos_x ? 0 : 1;  // 0 = left eye
    sum[s] += x;
    ++count[s];
  }
  if (count[0] == 0 || count[1] == 0) {
    KILN_LOG_WARN("creator", "eye mesh isn't two eyeballs: skipped");
    return true;
  }
  const Vec3 centre[2] = {sum[0] * (1.0f / static_cast<float>(count[0])), sum[1] * (1.0f / static_cast<float>(count[1]))};
  p.anchor.resize(nv);
  p.joint.resize(nv);
  p.skin.resize(nv);
  p.rest.resize(nv);
  for (uint32_t v = 0; v < nv; ++v) {
    const Vec3 x = p.mesh.position(v);
    const uint32_t s = (x.x > 0.0f) == l_pos_x ? 0 : 1;
    p.anchor[v] = x - centre[s];
    p.joint[v] = static_cast<uint32_t>(s == 0 ? jl : jr);
    p.skin[v] = {{static_cast<uint8_t>(p.joint[v]), 0, 0, 0}, {255, 0, 0, 0}};
    const Vec2 uv = p.mesh.uv(v);
    p.rest[v] = {{0, 0, 0}, {0, 1, 0}, {uv.x, uv.y}};
  }
  // MakeHuman's iris is a dish behind the cornea. Shading it with the eyeball's sphere normals
  // stands in for the cornea: one small round wet catchlight instead of a smeared one in the dish.
  p.roughness = 0.08f;
  p.sphere_normals = true;
  p.material = 0;
  // MakeHuman's eye has a transparent cornea shell in front of the iris (UVs on the small disc in
  // the texture's corner). Without a transparent pass it would hide the iris: leave it out.
  core::Array<uint32_t> idx;
  auto cornea = [&](uint32_t v) {
    const Vec2 uv = p.mesh.uv(v);
    return uv.x > 0.85f && (uv.y < 0.15f || uv.y > 0.85f);
  };
  for (uint32_t t = 0; t + 2 < p.mesh.index_count(); t += 3) {
    const uint32_t a = p.mesh.index(t), b = p.mesh.index(t + 1), c = p.mesh.index(t + 2);
    if (cornea(a) && cornea(b) && cornea(c)) continue;
    idx.push_back(a);
    idx.push_back(b);
    idx.push_back(c);
  }
  if (!create_part(p, idx.data(), static_cast<uint32_t>(idx.size()))) return false;
  ++part_count_;
  return true;
}

bool CreatorPreview::create_part(Part& p, const uint32_t* indices, uint32_t index_count) {
  render::SkinMeshDesc sd;
  sd.rest = p.rest.data();
  sd.skin = p.skin.data();
  sd.vertex_count = p.mesh.vertex_count();
  sd.joint_count = rig_.joint_count();
  p.index_count = index_count;
  if (!skinner_.create(sd, p.skinned) ||
      !rhi::create_buffer(*device_, size_t{p.index_count} * 4, VK_BUFFER_USAGE_INDEX_BUFFER_BIT, rhi::MemoryUsage::Upload, p.indices)) {
    KILN_LOG_ERROR("creator", "part GPU buffers failed");
    return false;
  }
  auto* idx = static_cast<uint32_t*>(p.indices.mapped);
  std::memcpy(idx, indices, size_t{index_count} * 4);
  rhi::flush_buffer(*device_, p.indices);
  return true;
}

bool CreatorPreview::load_fitted(Part::Kind kind, const char* name, const char* texture) {
  if (part_count_ >= kMaxParts) return false;
  Part& p = parts_[part_count_];
  char mesh_rel[160], fit_rel[160];
  std::snprintf(mesh_rel, sizeof(mesh_rel), "characters/%s.kmesh", name);
  std::snprintf(fit_rel, sizeof(fit_rel), "characters/%s.kfit", name);
  if (!read(cooked_dir_, mesh_rel, p.blob) || !p.mesh.open(p.blob.data(), p.blob.size()) || !read(cooked_dir_, fit_rel, p.fit_blob) ||
      !p.fit.open(p.fit_blob.data(), p.fit_blob.size())) {
    KILN_LOG_WARN("creator", "%s: not cooked or invalid (re-cook data/cook_makehuman.json)", name);
    p = Part{};
    return true;  // the character still shows without it
  }
  const uint32_t nv = p.mesh.vertex_count();
  if (p.fit.vertex_count() != nv || p.fit.body_vertex_count() != mesh_.vertex_count()) {
    KILN_LOG_WARN("creator", "%s: fit doesn't match its mesh or the body: skipped", name);
    p = Part{};
    return true;
  }
  p.kind = kind;
  std::snprintf(p.texture, sizeof(p.texture), "%s", texture);
  p.material = 3;
  p.roughness = kind == Part::Kind::Hair ? 0.35f : 0.5f;
  p.skin.resize(nv);
  p.rest.resize(nv);
  p.weld.resize(nv);
  const asset::ArrayView<asset::PackedSkin> body_skin = mesh_.skin();
  for (uint32_t v = 0; v < nv; ++v) {
    p.skin[v] = body_skin[character::fit_dominant_vertex(p.fit.bindings()[v])];  // moves with the skin under it
    const Vec2 uv = p.mesh.uv(v);
    p.rest[v] = {{0, 0, 0}, {0, 1, 0}, {uv.x, uv.y}};
    p.weld[v] = v;
  }
  p.tris.resize(p.mesh.index_count());
  for (uint32_t i = 0; i < p.mesh.index_count(); ++i) p.tris[i] = p.mesh.index(i);
  if (!create_part(p, p.tris.data(), static_cast<uint32_t>(p.tris.size()))) return false;
  ++part_count_;
  return true;
}

void CreatorPreview::unload_part(uint32_t i) {
  skinner_.destroy(parts_[i].skinned);
  rhi::destroy_buffer(*device_, parts_[i].indices);
  for (uint32_t k = i; k + 1 < part_count_; ++k) parts_[k] = std::move(parts_[k + 1]);
  parts_[part_count_ - 1] = Part{};
  --part_count_;
}

bool CreatorPreview::apply_hair() {
  // Style from the DNA; none given = a default by sex. "none" = bald.
  const std::string_view want = dna_.hair.style.view();
  const char* style = want.empty() ? (dna_.sex >= 0.5f ? "bob02" : "short02") : nullptr;
  for (const char* s : kHairStyles)
    if (!style && want == s) style = s;
  if (!style && want != "none") KILN_LOG_WARN("creator", "unknown hairstyle '%.*s'", static_cast<int>(want.size()), want.data());
  const bool female = dna_.sex >= 0.5f;
  if (part_count_ > fixed_parts_ && style == hair_loaded_ && female == brows_female_) return true;
  // Rebuild every fitted part (the GPU may still read them: the caller waited for the device).
  while (part_count_ > fixed_parts_) unload_part(part_count_ - 1);
  hair_loaded_ = style;
  brows_female_ = female;
  if (!load_fitted(Part::Kind::Brows, dna_.sex >= 0.5f ? "brow_010" : "brow_001", dna_.sex >= 0.5f ? "textures/brow_010.ktex" : "textures/brow_001.ktex"))
    return false;
  if (!load_fitted(Part::Kind::Lashes, "lashes_01", "textures/lashes_01.ktex")) return false;
  if (style) {
    char mesh[64], tex[64];
    std::snprintf(mesh, sizeof(mesh), "hair_%s", style);
    std::snprintf(tex, sizeof(tex), "textures/hair_%s.ktex", style);
    if (!load_fitted(Part::Kind::Hair, mesh, tex)) return false;
  }
  return true;
}

const char* CreatorPreview::hair_style(uint32_t i) { return kHairStyles[i % kHairStyleCount]; }

void CreatorPreview::set_hair_style(const char* style) {
  character::CharacterDNA d = dna_;
  d.hair.style.set(style);
  set_dna(d);
}

bool CreatorPreview::requested(std::string_view id) const {
  for (const character::DnaId& r : requested_)
    if (r.view() == id) return true;
  return false;
}

void CreatorPreview::toggle_garment(std::string_view id) {
  core::Array<const char*> ids;
  static char keep[16][48];
  uint32_t n = 0;
  bool removed = false;
  for (const character::DnaId& r : requested_) {
    if (r.view() == id) {
      removed = true;
      continue;
    }
    if (n < 16) std::snprintf(keep[n], sizeof(keep[n]), "%.*s", static_cast<int>(r.view().size()), r.view().data()), ids.push_back(keep[n++]);
  }
  if (!removed && n < 16) std::snprintf(keep[n], sizeof(keep[n]), "%.*s", static_cast<int>(id.size()), id.data()), ids.push_back(keep[n++]);
  set_outfit(ids.data(), static_cast<uint32_t>(ids.size()));
}

void CreatorPreview::next_hair() {
  uint32_t at = kHairStyleCount;  // bald
  for (uint32_t i = 0; i < kHairStyleCount; ++i)
    if (hair_loaded_ == kHairStyles[i]) at = i;
  const uint32_t next = (at + 1) % (kHairStyleCount + 1);
  character::CharacterDNA d = dna_;
  d.hair.style.set(next == kHairStyleCount ? "none" : kHairStyles[next]);
  set_dna(d);
}

void CreatorPreview::place_parts(const Vec3* joints) {
  for (uint32_t i = 0; i < part_count_; ++i) {
    Part& p = parts_[i];
    const uint32_t nv = p.mesh.vertex_count();
    if (p.kind != Part::Kind::Eyes) {
      gpos_.resize(nv);
      gnrm_.resize(nv);
      character::fit_proxy(p.fit, positions_.data(), gpos_.data());
      character::smooth_normals(gpos_.data(), nv, p.tris.data(), static_cast<uint32_t>(p.tris.size() / 3), p.weld.data(),
                                gnrm_.data());
      for (uint32_t v = 0; v < nv; ++v) {
        p.rest[v].position[0] = gpos_[v].x, p.rest[v].position[1] = gpos_[v].y, p.rest[v].position[2] = gpos_[v].z;
        p.rest[v].normal[0] = gnrm_[v].x, p.rest[v].normal[1] = gnrm_[v].y, p.rest[v].normal[2] = gnrm_[v].z;
      }
      skinner_.set_rest(p.skinned, p.rest.data());
      continue;
    }
    for (uint32_t v = 0; v < nv; ++v) {
      const Vec3 x = joints[p.joint[v]] + p.anchor[v];
      const Vec3 n = p.sphere_normals ? math::normalize(p.anchor[v]) : p.mesh.normal(v);
      p.rest[v].position[0] = x.x, p.rest[v].position[1] = x.y, p.rest[v].position[2] = x.z;
      p.rest[v].normal[0] = n.x, p.rest[v].normal[1] = n.y, p.rest[v].normal[2] = n.z;
    }
    skinner_.set_rest(p.skinned, p.rest.data());
  }
}

CreatorPreview::GarmentDraw CreatorPreview::part_draw(uint32_t i) const {
  const Part& p = parts_[i];
  Vec3 c{1, 1, 1};
  if (p.kind != Part::Kind::Eyes) {
    c = character::hair_albedo(dna_.hair.melanin, dna_.hair.pheomelanin, dna_.hair.grey);
    if (p.kind == Part::Kind::Brows) c = c * 0.85f;  // brows read a little darker than the hair
    if (p.kind == Part::Kind::Lashes) c = character::hair_albedo(std::max(dna_.hair.melanin, 0.85f), dna_.hair.pheomelanin, 0.0f);
  }
  GarmentDraw d{p.skinned.out.address, p.indices.buffer, p.index_count, {c.x, c.y, c.z}, p.roughness,
                p.kind == Part::Kind::Eyes ? kIris[dna_.eyes.iris % kIrisCount] : p.texture, 1.0f, "", "", p.material};
  return d;
}

void CreatorPreview::refit_garments() {
  // Inner layers first, so each garment rides on the ones under it.
  uint32_t order[kMaxGarments];
  for (uint32_t g = 0; g < worn_count_; ++g) order[g] = g;
  std::stable_sort(order, order + worn_count_, [&](uint32_t a, uint32_t b) { return worn_[a].def->layer < worn_[b].def->layer; });
  floor_.resize(positions_.size());
  for (float& f : floor_) f = 0.0f;
  for (uint32_t oi = 0; oi < worn_count_; ++oi) {
    Worn& w = worn_[order[oi]];
    const size_t n = w.mesh.source.size();
    gpos_.resize(n);
    gnrm_.resize(n);
    character::fit_garment(w.mesh, positions_.data(), normals_.data(), gpos_.data(), gnrm_.data(), floor_.data());
    for (size_t i = 0; i < n; ++i) {
      w.rest[i].position[0] = gpos_[i].x, w.rest[i].position[1] = gpos_[i].y, w.rest[i].position[2] = gpos_[i].z;
      w.rest[i].normal[0] = gnrm_[i].x, w.rest[i].normal[1] = gnrm_[i].y, w.rest[i].normal[2] = gnrm_[i].z;
    }
    skinner_.set_rest(w.skinned, w.rest.data());
  }
}

void CreatorPreview::update_visibility() {
  const character::GarmentMesh* meshes[kMaxGarments];
  const character::GarmentDef* defs[kMaxGarments];
  core::Array<uint8_t> gvis[kMaxGarments];
  for (uint32_t g = 0; g < worn_count_; ++g) {
    meshes[g] = &worn_[g].mesh;
    defs[g] = worn_[g].def;
  }
  core::Array<uint8_t> body_vis;
  character::visible_triangles(garment_body_, meshes, defs, worn_count_, body_vis, gvis);
  auto* bi = static_cast<uint32_t*>(indices_.mapped);
  uint32_t n = 0;
  for (uint32_t t = 0; t < body_vis.size(); ++t)
    if (body_vis[t]) {
      bi[n++] = mesh_.index(t * 3);
      bi[n++] = mesh_.index(t * 3 + 1);
      bi[n++] = mesh_.index(t * 3 + 2);
    }
  visible_index_count_ = n;
  rhi::flush_buffer(*device_, indices_);
  for (uint32_t g = 0; g < worn_count_; ++g) {
    Worn& w = worn_[g];
    auto* gi = static_cast<uint32_t*>(w.indices.mapped);
    uint32_t m = 0;
    for (size_t t = 0; t < gvis[g].size(); ++t)
      if (gvis[g][t]) {
        gi[m++] = w.mesh.indices[t * 3];
        gi[m++] = w.mesh.indices[t * 3 + 1];
        gi[m++] = w.mesh.indices[t * 3 + 2];
      }
    w.index_count = m;
    rhi::flush_buffer(*device_, w.indices);
  }
}

bool CreatorPreview::set_outfit(const char* const* ids, uint32_t count) {
  requested_.clear();
  for (uint32_t i = 0; i < count; ++i) {
    character::DnaId id;
    if (!id.set(ids[i])) continue;
    const character::GarmentDef* def = character::find_garment(garment_defs_, id.view());
    if (!def) {
      KILN_LOG_WARN("creator", "unknown garment '%s'", ids[i]);
      continue;
    }
    // Kept even if it doesn't fit this body: it goes on if the body's sex changes.
    if (!character::garment_fits(*def, dna_.sex))
      KILN_LOG_INFO("creator", "'%s' is made for %s bodies: not worn", ids[i], def->sex == character::GarmentSex::Female ? "female" : "male");
    requested_.push_back(id);
  }
  return apply_outfit();
}

bool CreatorPreview::apply_outfit() {
  ZoneScopedN("CreatorPreview::apply_outfit");
  core::Array<const character::GarmentDef*> wear;
  female_ = dna_.sex >= 0.5f;
  character::worn_garments(garment_defs_, requested_.data(), static_cast<uint32_t>(requested_.size()), dna_.sex, wear);
  if (!base_clothes_) {  // drop the modesty pieces unless they were asked for
    core::Array<const character::GarmentDef*> kept;
    for (const character::GarmentDef* d : wear)
      if (d->modesty == character::Modesty::None || requested(d->id.view())) kept.push_back(d);
    wear.clear();
    for (const character::GarmentDef* d : kept) wear.push_back(d);
  }
  vkDeviceWaitIdle(device_->device());
  for (uint32_t g = 0; g < worn_count_; ++g) {
    skinner_.destroy(worn_[g].skinned);
    rhi::destroy_buffer(*device_, worn_[g].indices);
    worn_[g].def = nullptr;
  }
  worn_count_ = 0;
  const asset::ArrayView<asset::PackedSkin> body_skin = mesh_.skin();
  for (uint32_t i = 0; i < wear.size() && worn_count_ < kMaxGarments; ++i) {
    const character::GarmentDef* def = wear[i];
    Worn& w = worn_[worn_count_];
    if (!character::build_garment(*def, garment_body_, w.mesh)) continue;
    w.def = def;
    const size_t n = w.mesh.source.size();
    w.skin.resize(n);
    w.rest.resize(n);
    for (size_t k = 0; k < n; ++k) {
      w.skin[k] = body_skin[w.mesh.skin_source(static_cast<uint32_t>(k))];  // same joints and weights as the skin under it
      const Vec2 ua = mesh_.uv(w.mesh.source[k]), ub = mesh_.uv(w.mesh.source_b[k]), uc = mesh_.uv(w.mesh.source_c[k]);
      const float u = w.mesh.bu[k], v = w.mesh.bv[k], w0 = 1.0f - u - v;
      const Vec2 uv{ua.x * w0 + ub.x * u + uc.x * v, ua.y * w0 + ub.y * u + uc.y * v};
      w.rest[k] = {{0, 0, 0}, {0, 1, 0}, {uv.x, uv.y}};
    }
    render::SkinMeshDesc sd;
    sd.rest = w.rest.data();
    sd.skin = w.skin.data();
    sd.vertex_count = static_cast<uint32_t>(n);
    sd.joint_count = rig_.joint_count();
    if (!skinner_.create(sd, w.skinned) ||
        !rhi::create_buffer(*device_, w.mesh.indices.size() * 4, VK_BUFFER_USAGE_INDEX_BUFFER_BIT, rhi::MemoryUsage::Upload,
                            w.indices)) {
      KILN_LOG_ERROR("creator", "garment '%s': GPU buffers failed", def->id.s);
      return false;
    }
    ++worn_count_;
  }
  refit_garments();
  update_visibility();
  return true;
}

void CreatorPreview::next_outfit() {
  static const char* const kOutfits[][6] = {
      {"tshirt", "jeans", "socks", "sneakers", nullptr, nullptr},
      {"swimsuit_full", "swim_trunks", nullptr, nullptr, nullptr, nullptr},  // each body wears its own
      {"tank_top", "shorts", "sneakers", nullptr, nullptr, nullptr},
      {"briefs", "longsleeve", "leggings", "socks", nullptr, nullptr},
      {"briefs", "tshirt", "hoodie", "vest", "jeans", "sneakers"},
      {nullptr, nullptr, nullptr, nullptr, nullptr, nullptr},
  };
  constexpr uint32_t kCount = sizeof(kOutfits) / sizeof(kOutfits[0]);
  outfit_index_ = (outfit_index_ + 1) % kCount;
  uint32_t n = 0;
  while (n < 6 && kOutfits[outfit_index_][n]) ++n;
  set_outfit(kOutfits[outfit_index_], n);
}

CreatorPreview::GarmentDraw CreatorPreview::garment_draw(uint32_t i) const {
  const Worn& w = worn_[i];
  GarmentDraw d{w.skinned.out.address, w.indices.buffer, w.index_count, {w.def->color[0], w.def->color[1], w.def->color[2]},
                w.def->roughness, w.def->texture.s, w.def->uv_scale, w.def->normal_map.s, w.def->rough_map.s, 2};
  return d;
}

namespace {
const char* const kHairTextures[] = {"textures/hair_short02.ktex", "textures/hair_short04.ktex", "textures/hair_bob02.ktex",
                                     "textures/hair_long01.ktex",  "textures/hair_ponytail01.ktex", "textures/hair_afro01.ktex",
                                     "textures/brow_001.ktex",     "textures/brow_010.ktex",     "textures/lashes_01.ktex"};
constexpr uint32_t kHairTextureCount = sizeof(kHairTextures) / sizeof(kHairTextures[0]);
}  // namespace

uint32_t CreatorPreview::texture_count() const {
  return static_cast<uint32_t>(garment_defs_.size()) * 3 + kIrisCount + kHairTextureCount;
}
const char* CreatorPreview::texture_path(uint32_t i) const {
  const uint32_t ng = static_cast<uint32_t>(garment_defs_.size()) * 3;
  if (i >= ng + kIrisCount) return kHairTextures[i - ng - kIrisCount];
  if (i >= ng) return kIris[i - ng];
  const character::GarmentDef& d = garment_defs_[i / 3];
  return i % 3 == 0 ? d.texture.s : i % 3 == 1 ? d.normal_map.s : d.rough_map.s;
}

math::Vec3 CreatorPreview::eye_centre() const {
  const int32_t jl = rig_.find_joint(core::StringId("eye_l").value());
  const int32_t jr = rig_.find_joint(core::StringId("eye_r").value());
  if (jl < 0 || jr < 0) return {0.0f, height_ - floor_offset_ - 0.12f, 0.08f};
  return (joint_pos_[static_cast<uint32_t>(jl)] + joint_pos_[static_cast<uint32_t>(jr)]) * 0.5f;
}

math::Vec3 CreatorPreview::skin_tone() const { return character::skin_albedo(dna_.skin.melanin, dna_.skin.hemoglobin); }

void CreatorPreview::randomize(uint64_t seed) {
  Rng r{seed};
  character::CharacterDNA d;
  d.seed = seed;
  d.sex = r.unit() < 0.5f ? r.unit() * 0.2f : 0.8f + r.unit() * 0.2f;  // mostly clearly male or female
  d.skin.age = 18.0f + r.unit() * 62.0f;
  for (size_t s = 0; s < catalogue_.size(); ++s) {
    const character::SliderDef& def = catalogue_[s];
    const float v = ((r.unit() + r.unit() + r.unit()) / 1.5f - 1.0f) * 0.8f;  // mostly near average
    character::CharacterDNA::set(def.set == character::SliderSet::Face ? d.face : d.body, def.key.view(), v);
  }
  set_dna(d);
}

void CreatorPreview::setup_jiggle() {
  static const char* const kBones[] = {"breast_l", "breast_r", "belly",          "glute_l",          "glute_r", "thigh_jiggle_l",
                                       "thigh_jiggle_r", "upperarm_jiggle_l", "upperarm_jiggle_r", nullptr,   nullptr};
  static_assert(sizeof(kBones) / sizeof(kBones[0]) == static_cast<size_t>(character::JiggleRegion::Count));
  for (uint32_t r = 0; r < static_cast<uint32_t>(character::JiggleRegion::Count); ++r)
    jiggle_bone_[r] = kBones[r] ? rig_.find_joint(core::StringId(kBones[r]).value()) : -1;
  // Body from the DNA: fat/muscle sliders are -1..1; chest and glutes grow with the sex slider.
  character::JiggleBody b;
  const float fat = character::CharacterDNA::get(dna_.body, "fat"), muscle = character::CharacterDNA::get(dna_.body, "muscle");
  b.fat = std::clamp(0.3f + 0.5f * fat, 0.0f, 1.0f);
  b.muscle = std::clamp(0.5f + 0.5f * muscle, 0.0f, 1.0f);
  b.chest_size = 0.15f + 0.55f * dna_.sex;
  b.glute_size = 0.4f + 0.25f * dna_.sex;
  b.belly_size = 0.2f + 0.5f * b.fat;
  b.age = dna_.skin.age;
  b.height_scale = height_ > 0.0f ? height_ / 1.75f : 1.0f;
  const uint32_t nj = skeleton_.joint_count();
  for (uint32_t j = 0; j < nj; ++j) local_[j] = skeleton_.rest(j);
  anim::local_to_model(skeleton_, local_.data(), model_pose_.data());
  jiggle_ = std::make_unique<character::JiggleSystem>();
  jiggle_handle_ = jiggle_->add(skeleton_, b, {}, model_pose_.data());
  last_t_ = -1.0f;
}

void CreatorPreview::update(float t, uint32_t frame) {
  ZoneScopedN("CreatorPreview::update");
  const uint32_t nj = skeleton_.joint_count();
  for (uint32_t j = 0; j < nj; ++j) local_[j] = skeleton_.rest(j);
  // Gentle idle: slow head look-around, a little breathing in the chest, arms relaxed off the A-pose.
  auto rot = [&](int32_t j, Vec3 axis, float angle) {
    if (j >= 0) local_[static_cast<uint32_t>(j)].rotation = Quat::from_axis_angle(axis, angle) * local_[static_cast<uint32_t>(j)].rotation;
  };
  rot(neck_, Vec3::unit_y(), 0.35f * std::sin(t * 0.45f));
  rot(head_, Vec3::unit_x(), 0.08f * std::sin(t * 0.31f + 1.0f));
  rot(spine_, Vec3::unit_x(), 0.025f * std::sin(t * 1.4f));
  rot(upperarm_l_, Vec3::unit_z(), -0.35f + 0.03f * std::sin(t * 1.4f));
  rot(upperarm_r_, Vec3::unit_z(), 0.35f - 0.03f * std::sin(t * 1.4f));
  if (hop_ && nj > 0) {  // test hop: 2 small jumps a second, sharp landings
    const float ph = std::fmod(t * 2.0f, 1.0f);
    local_[0].translation.y += 0.07f * 4.0f * ph * (1.0f - ph);
  }
  anim::local_to_model(skeleton_, local_.data(), model_pose_.data());
  if (jiggle_) {
    ZoneScopedN("creator jiggle");
    const float dt = last_t_ < 0.0f ? 0.0f : std::clamp(t - last_t_, 0.0f, 0.1f);
    last_t_ = t;
    jiggle_->set_pose(jiggle_handle_, model_pose_.data());
    if (dt > 0.0f) jiggle_->update(dt);
    if (jiggle_on_)
      for (uint32_t r = 0; r < static_cast<uint32_t>(character::JiggleRegion::Count); ++r)
        if (jiggle_bone_[r] >= 0)
          model_pose_[static_cast<uint32_t>(jiggle_bone_[r])].translation +=
              jiggle_->offset(jiggle_handle_, static_cast<character::JiggleRegion>(r));
  }
  anim::skinning_matrices(skeleton_, model_pose_.data(), matrices_.data());
  for (uint32_t j = 0; j < nj; ++j) {
    const anim::DualQuat q = anim::dual_quat_from_matrix(matrices_[j]);
    const float v[8] = {q.real.x, q.real.y, q.real.z, q.real.w, q.dual.x, q.dual.y, q.dual.z, q.dual.w};
    std::memcpy(&dual_quats_[size_t{j} * 8], v, sizeof(v));
  }
  skinner_.set_pose_dual_quat(skinned_, frame % render::SkinnedMesh::kFrames, dual_quats_.data());
  for (uint32_t g = 0; g < worn_count_; ++g)
    skinner_.set_pose_dual_quat(worn_[g].skinned, frame % render::SkinnedMesh::kFrames, dual_quats_.data());
  for (uint32_t i = 0; i < part_count_; ++i)
    skinner_.set_pose_dual_quat(parts_[i].skinned, frame % render::SkinnedMesh::kFrames, dual_quats_.data());
}

void CreatorPreview::record(VkCommandBuffer cmd, uint32_t frame) const {
  skinner_.record(cmd, skinned_, frame % render::SkinnedMesh::kFrames, render::SkinMode::DualQuaternion, false);
  for (uint32_t g = 0; g < worn_count_; ++g)
    skinner_.record(cmd, worn_[g].skinned, frame % render::SkinnedMesh::kFrames, render::SkinMode::DualQuaternion, false);
  for (uint32_t i = 0; i < part_count_; ++i)
    skinner_.record(cmd, parts_[i].skinned, frame % render::SkinnedMesh::kFrames, render::SkinMode::DualQuaternion, false);
}

void CreatorPreview::shutdown() {
  if (!device_) return;
  vkDeviceWaitIdle(device_->device());
  skinner_.destroy(skinned_);
  for (uint32_t g = 0; g < worn_count_; ++g) {
    skinner_.destroy(worn_[g].skinned);
    rhi::destroy_buffer(*device_, worn_[g].indices);
  }
  worn_count_ = 0;
  for (uint32_t i = 0; i < part_count_; ++i) {
    skinner_.destroy(parts_[i].skinned);
    rhi::destroy_buffer(*device_, parts_[i].indices);
  }
  part_count_ = 0;
  skinner_.shutdown();
  rhi::destroy_buffer(*device_, indices_);
  device_ = nullptr;
}

}  // namespace kiln::sandbox
