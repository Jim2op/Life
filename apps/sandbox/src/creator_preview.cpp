#include "creator_preview.h"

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

}  // namespace

bool CreatorPreview::init(rhi::Device& device, VkPipelineLayout layout, const char* shader_dir, VkPipelineCache cache,
                          const char* cooked_dir, const char* specs_dir) {
  ZoneScopedN("CreatorPreview::init");
  device_ = &device;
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
  character::CharacterDNA neutral;
  neutral.sex = 0.0f;
  return set_dna(neutral);
}

bool CreatorPreview::set_dna(const character::CharacterDNA& dna) {
  ZoneScopedN("CreatorPreview::set_dna");
  dna_ = dna;
  body_.build(dna_, nullptr, nullptr, positions_.data(), weights_.data());
  fitter_.build_skeleton(weights_.data(), skeleton_);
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
  // Modesty clothes depend on the body: re-apply the outfit when that changes.
  if (garment_defs_.size() > 0 && (female_ != (dna_.sex >= 0.5f) || !outfit_applied_)) {
    outfit_applied_ = true;
    return apply_outfit();
  }
  refit_garments();
  return true;
}

void CreatorPreview::refit_garments() {
  for (uint32_t g = 0; g < worn_count_; ++g) {
    Worn& w = worn_[g];
    const size_t n = w.mesh.source.size();
    gpos_.resize(n);
    gnrm_.resize(n);
    character::fit_garment(w.mesh, positions_.data(), normals_.data(), gpos_.data(), gnrm_.data());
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
    if (!character::find_garment(garment_defs_, id.view())) KILN_LOG_WARN("creator", "unknown garment '%s'", ids[i]);
    else requested_.push_back(id);
  }
  return apply_outfit();
}

bool CreatorPreview::apply_outfit() {
  ZoneScopedN("CreatorPreview::apply_outfit");
  core::Array<const character::GarmentDef*> wear;
  female_ = dna_.sex >= 0.5f;
  character::worn_garments(garment_defs_, requested_.data(), static_cast<uint32_t>(requested_.size()), dna_.sex, wear);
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
      w.skin[k] = body_skin[w.mesh.source[k]];  // same joints and weights as the skin under it
      const Vec2 uv = mesh_.uv(w.mesh.source[k]);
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
      {"swimsuit_full", nullptr, nullptr, nullptr, nullptr, nullptr},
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
                w.def->roughness, w.def->texture.s, w.def->uv_scale, w.def->normal_map.s, w.def->rough_map.s};
  return d;
}

uint32_t CreatorPreview::texture_count() const { return static_cast<uint32_t>(garment_defs_.size()) * 3; }
const char* CreatorPreview::texture_path(uint32_t i) const {
  const character::GarmentDef& d = garment_defs_[i / 3];
  return i % 3 == 0 ? d.texture.s : i % 3 == 1 ? d.normal_map.s : d.rough_map.s;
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
  anim::local_to_model(skeleton_, local_.data(), model_pose_.data());
  anim::skinning_matrices(skeleton_, model_pose_.data(), matrices_.data());
  for (uint32_t j = 0; j < nj; ++j) {
    const anim::DualQuat q = anim::dual_quat_from_matrix(matrices_[j]);
    const float v[8] = {q.real.x, q.real.y, q.real.z, q.real.w, q.dual.x, q.dual.y, q.dual.z, q.dual.w};
    std::memcpy(&dual_quats_[size_t{j} * 8], v, sizeof(v));
  }
  skinner_.set_pose_dual_quat(skinned_, frame % render::SkinnedMesh::kFrames, dual_quats_.data());
  for (uint32_t g = 0; g < worn_count_; ++g)
    skinner_.set_pose_dual_quat(worn_[g].skinned, frame % render::SkinnedMesh::kFrames, dual_quats_.data());
}

void CreatorPreview::record(VkCommandBuffer cmd, uint32_t frame) const {
  skinner_.record(cmd, skinned_, frame % render::SkinnedMesh::kFrames, render::SkinMode::DualQuaternion, false);
  for (uint32_t g = 0; g < worn_count_; ++g)
    skinner_.record(cmd, worn_[g].skinned, frame % render::SkinnedMesh::kFrames, render::SkinMode::DualQuaternion, false);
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
  skinner_.shutdown();
  rhi::destroy_buffer(*device_, indices_);
  device_ = nullptr;
}

}  // namespace kiln::sandbox
