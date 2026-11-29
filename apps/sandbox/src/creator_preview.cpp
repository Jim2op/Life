#include "creator_preview.h"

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
  if (!rhi::create_buffer(device, size_t{index_count_} * 4, VK_BUFFER_USAGE_INDEX_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                          rhi::MemoryUsage::GpuOnly, indices_))
    return false;
  rhi::Uploader up;
  if (!up.init(device, 1u << 20) || !up.upload_buffer(indices_.buffer, 0, idx.data(), idx.size() * 4) || !up.flush()) {
    KILN_LOG_ERROR("creator", "index upload failed");
    return false;
  }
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
  core::Array<Vec3> acc;
  acc.resize(nv);
  for (Vec3& a : acc) a = Vec3{0, 0, 0};
  for (uint32_t t = 0; t + 2 < index_count_; t += 3) {
    const uint32_t a = mesh_.index(t), b = mesh_.index(t + 1), c = mesh_.index(t + 2);
    const Vec3 n = cross(positions_[b] - positions_[a], positions_[c] - positions_[a]);
    acc[weld_[a]] += n;
    acc[weld_[b]] += n;
    acc[weld_[c]] += n;
  }
  float lo = 1e9f, hi = -1e9f;
  for (uint32_t v = 0; v < nv; ++v) {
    const Vec3 p = positions_[v], n = normalize_or(acc[weld_[v]], Vec3::unit_y());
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
  return true;
}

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
}

void CreatorPreview::record(VkCommandBuffer cmd, uint32_t frame) const {
  skinner_.record(cmd, skinned_, frame % render::SkinnedMesh::kFrames, render::SkinMode::DualQuaternion, false);
}

void CreatorPreview::shutdown() {
  if (!device_) return;
  vkDeviceWaitIdle(device_->device());
  skinner_.destroy(skinned_);
  skinner_.shutdown();
  rhi::destroy_buffer(*device_, indices_);
  device_ = nullptr;
}

}  // namespace kiln::sandbox
