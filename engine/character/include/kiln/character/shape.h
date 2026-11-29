#pragma once

// Shape solver (sub-plan 01 M8): CharacterDNA -> one weight per morph target of the base mesh.
// Headless-safe and deterministic (fixed iteration order, no hashing containers): the server
// builds the same body from the same DNA.
//
// Three layers:
//   1. Heritage: face values = lerp(parent A, parent B, heritage.shape_mix) + the DNA's own face
//      values (offsets), clamped to -1..1. Body values are the DNA's own.
//   2. Realism clamp: a constraint layer keeps slider combinations inside plausible human ranges
//      (e.g. extreme muscle + extreme fat), so no DNA produces broken geometry.
//   3. Expansion: catalogue sliders with minus/plus targets add weight * |value| to their
//      targets; macro sliders (height, weight, muscle, proportions, cup size, firmness, ancestry)
//      plus DNA sex and age are expanded through MakeHuman's macro model (macro.json): each
//      combination target gets the product of its variables' part weights.
//
// Joint positions aren't solved here: they follow the morphed mesh through rig landmarks (the
// skeleton fitter), so height and length sliders move joints, not just the mesh.

#include <kiln/character/catalogue.h>
#include <kiln/character/dna.h>
#include <kiln/core/array.h>

#include <cstdint>

namespace kiln::character {

// MakeHuman macro inputs, all 0..1 (MakeHuman conventions: gender 1 = male, age 0.5 = 25 years).
struct MacroValues {
  float gender = 0.5f, age = 0.5f, muscle = 0.5f, weight = 0.5f, height = 0.5f, proportions = 0.5f;
  float cupsize = 0.5f, firmness = 0.5f;
  float race[3] = {1.0f / 3, 1.0f / 3, 1.0f / 3};  // african, asian, caucasian; sums to 1
};

// DNA age in years -> MakeHuman age (0 = 1 year, 0.1875 = 11, 0.5 = 25, 1 = 90).
float makehuman_age(float years);

class ShapeModel {
 public:
  explicit ShapeModel(core::Allocator& allocator = core::default_allocator());

  // `macro_json`: MakeHuman's macrodetails/macro.json (copy in data/specs/makehuman_macro.json).
  // `morph_names`: the mesh's morph StringIds in mesh order (asset::MorphTarget::name).
  // Slider and macro targets the mesh doesn't contain are skipped and counted in missing().
  bool init(const SliderCatalogue& catalogue, const char* macro_json, size_t macro_size, const uint64_t* morph_names,
            uint32_t morph_count, const char** error = nullptr);

  uint32_t morph_count() const { return morph_count_; }
  uint32_t missing() const { return missing_; }  // slider targets not found in the mesh

  // Effective slider values after heritage + clamp, in catalogue order (for tools and tests).
  void slider_values(const CharacterDNA& dna, const CharacterDNA* parent_a, const CharacterDNA* parent_b,
                     float* out) const;
  MacroValues macro_values(const CharacterDNA& dna, const float* slider_values) const;

  // Fills `weights` (morph_count() floats). Parents may be null (no heritage blend).
  void solve(const CharacterDNA& dna, const CharacterDNA* parent_a, const CharacterDNA* parent_b,
             float* weights) const;

 private:
  struct Ref {
    uint32_t slider;
    int32_t morph;  // index into the mesh's morphs
    float weight;   // signed: negative refs fire on negative slider values
  };
  struct Part {
    float lo, hi;
    DnaText<24> low, high;
  };
  struct Var {
    explicit Var(core::Allocator& a) : parts(a) {}
    core::Array<Part> parts;
  };
  int32_t find_morph(uint64_t id) const;
  void add_macro(const MacroValues& m, float* weights) const;

  const SliderCatalogue* catalogue_ = nullptr;
  core::Array<Ref> refs_;
  core::Array<uint64_t> sorted_ids_;    // morph ids sorted
  core::Array<uint32_t> sorted_index_;  // matching mesh indices
  core::Array<Var> vars_;               // gender, age, muscle, weight, proportions, height, cupsize, firmness
  int32_t slider_of_macro_[8] = {-1, -1, -1, -1, -1, -1, -1, -1};  // MacroVar -> slider index
  int32_t race_slider_[3] = {-1, -1, -1};
  uint32_t morph_count_ = 0;
  uint32_t missing_ = 0;
};

}  // namespace kiln::character
