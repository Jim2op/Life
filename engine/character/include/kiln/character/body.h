#pragma once

// BodyBuilder (sub-plan 01 M8): DNA -> morphed body positions. Headless-safe and deterministic:
// shape solve (shape.h) -> sparse morph targets (anim::apply_morphs) -> fold repair.
//
// Fold repair: a few MakeHuman regions (the groin crease, nail beds, toe creases, and the head/neck
// when many sliders shrink it at once) can fold a triangle over its neighbours at slider extremes.
// After morphing, any triangle folded against its own neighbourhood (its normal points away from
// the average normal of its three vertices) that isn't already folded in the neutral bodies is
// repaired by relaxing its vertices toward their neighbours' average, a few fixed iterations.
// Triangles folded in the neutral bodies (MakeHuman's own tight eyelid creases) are left alone.

#include <kiln/anim/skinning.h>
#include <kiln/asset/views.h>
#include <kiln/character/shape.h>
#include <kiln/core/array.h>

#include <cstdint>

namespace kiln::character {

struct BodyStats {
  uint32_t folded_before = 0;  // newly folded triangles before repair
  uint32_t folded_after = 0;   // still folded after repair (0 when the repair succeeded)
  uint32_t repaired_vertices = 0;
};

// build() is const and keeps no shared scratch, so several characters can build at once on job
// workers (it allocates its own scratch: a rebuild is an async, off-frame task, budget 50 ms).
class BodyBuilder {
 public:
  explicit BodyBuilder(core::Allocator& allocator = core::default_allocator());
  // Seam copies (vertices the cooker split by UV/normal) are welded: folds, adjacency and repair
  // work on canonical vertices, and repaired positions are copied to every copy.

  // `mesh` and `model` must outlive the builder. Builds the neutral-crease mask from neutral bodies
  // of both sexes at a few ages (a one-time cost of a few builds).
  bool init(const asset::MeshView& mesh, const ShapeModel& model);

  uint32_t vertex_count() const { return static_cast<uint32_t>(base_.size()); }
  uint32_t triangle_count() const { return static_cast<uint32_t>(tris_.size() / 3); }
  const uint32_t* triangles() const { return tris_.data(); }
  const math::Vec3* base_positions() const { return base_.data(); }

  // Morph weights only (no repair), `weights` sized to the mesh's morph count.
  void solve(const CharacterDNA& dna, const CharacterDNA* parent_a, const CharacterDNA* parent_b, float* weights) const;
  // Full build. `positions` has vertex_count() entries; `weights` scratch has morph_count entries.
  BodyStats build(const CharacterDNA& dna, const CharacterDNA* parent_a, const CharacterDNA* parent_b,
                  math::Vec3* positions, float* weights) const;
  // As build() without the repair pass (tests compare both).
  void build_unrepaired(const CharacterDNA& dna, math::Vec3* positions, float* weights) const;

  // Per-triangle fold flags for `positions` (1 = folded against its neighbourhood).
  void folded(const math::Vec3* positions, uint8_t* out) const;
  bool neutral_crease(uint32_t triangle) const { return crease_[triangle] != 0; }
  const uint32_t* weld() const { return weld_.data(); }  // vertex -> canonical vertex (seam copies welded)

 private:
  uint32_t repair(math::Vec3* positions, BodyStats& stats) const;

  const asset::MeshView* mesh_ = nullptr;
  const ShapeModel* model_ = nullptr;
  core::Array<math::Vec3> base_;
  core::Array<uint32_t> tris_;
  core::Array<uint32_t> weld_;        // vertex -> canonical vertex (UV-seam copies share one position)
  core::Array<uint32_t> wtris_;       // triangles over canonical vertices
  core::Array<uint32_t> adj_offset_;  // vertex -> neighbour list (CSR), sorted, unique
  core::Array<uint32_t> adj_;
  core::Array<uint8_t> crease_;       // triangle folded in a neutral body
};

}  // namespace kiln::character
