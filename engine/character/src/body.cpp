#include <kiln/character/body.h>

#include <tracy/Tracy.hpp>

#include <algorithm>

namespace kiln::character {

using math::Vec3;

namespace {
constexpr int kRepairIterations = 32;
constexpr int kGrowEvery = 8;
constexpr float kRelax = 0.5f;  // move halfway to the neighbour average per iteration
}  // namespace

BodyBuilder::BodyBuilder(core::Allocator& a)
    : base_(a), tris_(a), weld_(a), wtris_(a), adj_offset_(a), adj_(a), crease_(a) {}

bool BodyBuilder::init(const asset::MeshView& mesh, const ShapeModel& model) {
  ZoneScopedN("BodyBuilder::init");
  if (model.morph_count() != mesh.morphs().count) return false;
  mesh_ = &mesh;
  model_ = &model;
  const uint32_t nv = mesh.vertex_count();
  base_.resize(nv);
  for (uint32_t v = 0; v < nv; ++v) base_[v] = mesh.position(v);
  tris_.resize(mesh.index_count());
  for (uint32_t i = 0; i < mesh.index_count(); ++i) tris_[i] = mesh.index(i);

  // Weld seam copies: vertices with bit-identical base positions map to the lowest index.
  {
    core::Array<uint32_t> order(base_.allocator());
    order.resize(nv);
    for (uint32_t i = 0; i < nv; ++i) order[i] = i;
    auto less = [&](uint32_t a, uint32_t b) {
      const Vec3 pa = base_[a], pb = base_[b];
      if (pa.x != pb.x) return pa.x < pb.x;
      if (pa.y != pb.y) return pa.y < pb.y;
      if (pa.z != pb.z) return pa.z < pb.z;
      return a < b;
    };
    std::sort(order.begin(), order.end(), less);
    weld_.resize(nv);
    for (uint32_t i = 0; i < nv; ++i) {
      const uint32_t v = order[i];
      const bool same = i > 0 && base_[order[i - 1]].x == base_[v].x && base_[order[i - 1]].y == base_[v].y &&
                        base_[order[i - 1]].z == base_[v].z;
      weld_[v] = same ? weld_[order[i - 1]] : v;
    }
    wtris_.resize(tris_.size());
    for (size_t i = 0; i < tris_.size(); ++i) wtris_[i] = weld_[tris_[i]];
  }

  // Vertex adjacency (CSR): edges of every triangle, sorted and de-duplicated per vertex.
  core::Array<uint64_t> edges(base_.allocator());
  edges.reserve(tris_.size() * 2);
  for (size_t t = 0; t + 2 < tris_.size(); t += 3)
    for (int k = 0; k < 3; ++k) {
      const uint32_t a = wtris_[t + k], b = wtris_[t + (k + 1) % 3];
      edges.push_back((uint64_t{a} << 32) | b);
      edges.push_back((uint64_t{b} << 32) | a);
    }
  std::sort(edges.begin(), edges.end());
  adj_offset_.resize(nv + 1);
  adj_.clear();
  uint32_t v = 0;
  adj_offset_[0] = 0;
  for (size_t i = 0; i < edges.size(); ++i) {
    if (i > 0 && edges[i] == edges[i - 1]) continue;
    const uint32_t from = static_cast<uint32_t>(edges[i] >> 32);
    while (v < from) adj_offset_[++v] = static_cast<uint32_t>(adj_.size());
    adj_.push_back(static_cast<uint32_t>(edges[i]));
  }
  while (v < nv) adj_offset_[++v] = static_cast<uint32_t>(adj_.size());

  // Neutral-crease mask: triangles folded in any neutral body (both sexes, several ages).
  crease_.resize(triangle_count());
  for (uint8_t& c : crease_) c = 0;
  core::Array<Vec3> p(base_.allocator());
  core::Array<float> w(base_.allocator());
  core::Array<uint8_t> f(base_.allocator());
  p.resize(nv);
  w.resize(model.morph_count());
  f.resize(triangle_count());
  for (float sex : {0.0f, 0.5f, 1.0f})
    for (float age : {18.0f, 30.0f, 55.0f, 90.0f}) {
      CharacterDNA n;
      n.sex = sex;
      n.skin.age = age;
      build_unrepaired(n, p.data(), w.data());
      folded(p.data(), f.data());
      for (uint32_t t = 0; t < triangle_count(); ++t) crease_[t] |= f[t];
    }
  return true;
}

void BodyBuilder::solve(const CharacterDNA& dna, const CharacterDNA* pa, const CharacterDNA* pb, float* weights) const {
  model_->solve(dna, pa, pb, weights);
}

void BodyBuilder::build_unrepaired(const CharacterDNA& dna, Vec3* positions, float* weights) const {
  model_->solve(dna, nullptr, nullptr, weights);
  for (size_t v = 0; v < base_.size(); ++v) positions[v] = base_[v];
  const anim::MorphInput in{mesh_->morphs().data, mesh_->deltas().data, mesh_->morphs().count};
  anim::apply_morphs(in, weights, positions, nullptr);
}

void BodyBuilder::folded(const Vec3* p, uint8_t* out) const {
  const uint32_t nt = triangle_count();
  core::Array<Vec3> fn(base_.allocator()), vn(base_.allocator());
  fn.resize(nt);
  vn.resize(base_.size());
  for (Vec3& n : vn) n = Vec3{0, 0, 0};
  for (uint32_t t = 0; t < nt; ++t) {
    const Vec3 a = p[wtris_[t * 3]], b = p[wtris_[t * 3 + 1]], c = p[wtris_[t * 3 + 2]];
    fn[t] = math::cross(b - a, c - a);
    for (int k = 0; k < 3; ++k) vn[wtris_[t * 3 + k]] += fn[t];
  }
  for (uint32_t t = 0; t < nt; ++t) {
    const Vec3 avg = vn[wtris_[t * 3]] + vn[wtris_[t * 3 + 1]] + vn[wtris_[t * 3 + 2]];
    out[t] = math::length_sq(fn[t]) < 1e-20f || math::dot(fn[t], avg) <= 0.0f;
  }
}

uint32_t BodyBuilder::repair(Vec3* p, BodyStats& stats) const {
  ZoneScopedN("BodyBuilder::repair");
  const uint32_t nt = triangle_count();
  core::Array<uint8_t> f(base_.allocator()), mark(base_.allocator());
  core::Array<uint32_t> verts(base_.allocator());
  core::Array<Vec3> next(base_.allocator());
  f.resize(nt);
  mark.resize(base_.size());
  for (uint8_t& m : mark) m = 0;
  uint32_t remaining = 0;
  for (int it = 0; it <= kRepairIterations; ++it) {
    folded(p, f.data());
    remaining = 0;
    verts.clear();
    for (uint32_t t = 0; t < nt; ++t) {
      if (!f[t] || crease_[t]) continue;
      ++remaining;
      // Relax the folded triangle's vertices and their one-ring, so the fix spreads smoothly.
      for (int k = 0; k < 3; ++k) {
        const uint32_t c = wtris_[t * 3 + k];
        for (uint32_t j = adj_offset_[c]; j <= adj_offset_[c + 1]; ++j) {
          const uint32_t v = j == adj_offset_[c + 1] ? c : adj_[j];
          if (mark[v] != it + 1) {
            if (mark[v] == 0) ++stats.repaired_vertices;
            mark[v] = static_cast<uint8_t>(it + 1);
            verts.push_back(v);
          }
        }
      }
    }
    // A fold that resists widens the relaxed area by one ring every kGrowEvery iterations.
    for (int ring = 0; ring < it / kGrowEvery; ++ring) {
      const size_t n = verts.size();
      for (size_t i = 0; i < n; ++i) {
        const uint32_t c = verts[i];
        for (uint32_t j = adj_offset_[c]; j < adj_offset_[c + 1]; ++j) {
          const uint32_t v = adj_[j];
          if (mark[v] != it + 1) {
            if (mark[v] == 0) ++stats.repaired_vertices;
            mark[v] = static_cast<uint8_t>(it + 1);
            verts.push_back(v);
          }
        }
      }
    }
    if (it == 0) stats.folded_before = remaining;
    if (remaining == 0 || it == kRepairIterations) break;
    // Jacobi relaxation over the affected vertices (sorted for a fixed order), then write back.
    std::sort(verts.begin(), verts.end());
    next.resize(verts.size());
    for (size_t i = 0; i < verts.size(); ++i) {
      const uint32_t v = verts[i];
      Vec3 avg{0, 0, 0};
      const uint32_t b = adj_offset_[v], e = adj_offset_[v + 1];
      for (uint32_t k = b; k < e; ++k) avg += p[adj_[k]];
      avg = avg / static_cast<float>(e > b ? e - b : 1);
      next[i] = p[v] + (avg - p[v]) * kRelax;
    }
    for (size_t i = 0; i < verts.size(); ++i) p[verts[i]] = next[i];
  }
  // Copy repaired canonical positions to their seam copies.
  if (stats.repaired_vertices)
    for (size_t v = 0; v < base_.size(); ++v)
      if (weld_[v] != v) p[v] = p[weld_[v]];
  stats.folded_after = remaining;
  return remaining;
}

BodyStats BodyBuilder::build(const CharacterDNA& dna, const CharacterDNA* pa, const CharacterDNA* pb, Vec3* positions,
                             float* weights) const {
  ZoneScopedN("BodyBuilder::build");
  BodyStats stats;
  model_->solve(dna, pa, pb, weights);
  for (size_t v = 0; v < base_.size(); ++v) positions[v] = base_[v];
  const anim::MorphInput in{mesh_->morphs().data, mesh_->deltas().data, mesh_->morphs().count};
  anim::apply_morphs(in, weights, positions, nullptr);
  repair(positions, stats);
  return stats;
}

}  // namespace kiln::character
