#include <kiln/character/shape.h>
#include <kiln/core/string_id.h>

#include <yyjson.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace kiln::character {

namespace {

constexpr const char* kVarNames[8] = {"gender", "age", "muscle", "weight", "proportions", "height", "cupsize", "firmness"};
enum Var : int { kGender, kAge, kMuscle, kWeight, kProportions, kHeight, kCupsize, kFirmness };
constexpr const char* kRaces[3] = {"african", "asian", "caucasian"};

float clamp01(float v) { return std::isnan(v) ? 0.5f : std::min(1.0f, std::max(0.0f, v)); }
float clamp11(float v) { return std::isnan(v) ? 0.0f : std::min(1.0f, std::max(-1.0f, v)); }

// MakeHuman stores part bounds with small epsilons (-0.01, 0.49998, 1.01); the nominal bounds are
// multiples of 1/16 (0, 0.1875, 0.5, 1).
float nominal(float x) { return std::min(1.0f, std::max(0.0f, std::round(x * 16.0f) / 16.0f)); }

struct Term {
  const char* name;  // part name ("" = no target for this side)
  float weight;
};

// Up to two terms for value v of a variable: the part containing v splits its weight linearly
// between its low and high names. Parts are half-open [lo, hi) except the last.
template <typename Parts>
int terms(const Parts& parts, float v, Term out[2]) {
  for (size_t i = 0; i < parts.size(); ++i) {
    const float lo = parts[i].lo, hi = parts[i].hi;
    const bool last = i + 1 == parts.size();
    if (v < lo || (last ? v > hi : v >= hi)) continue;
    const float t = hi > lo ? (v - lo) / (hi - lo) : 0.0f;
    out[0] = {parts[i].low.s, 1.0f - t};
    out[1] = {parts[i].high.s, t};
    return 2;
  }
  return 0;
}

}  // namespace

float makehuman_age(float years) {
  if (!(years > 1.0f)) return 0.0f;
  if (years < 11.0f) return (years - 1.0f) / 10.0f * 0.1875f;
  if (years < 25.0f) return 0.1875f + (years - 11.0f) / 14.0f * 0.3125f;
  return std::min(1.0f, 0.5f + (years - 25.0f) / 65.0f * 0.5f);
}

ShapeModel::ShapeModel(core::Allocator& a) : refs_(a), sorted_ids_(a), sorted_index_(a), vars_(a) {}

int32_t ShapeModel::find_morph(uint64_t id) const {
  const uint64_t* it = std::lower_bound(sorted_ids_.begin(), sorted_ids_.end(), id);
  if (it == sorted_ids_.end() || *it != id) return -1;
  return static_cast<int32_t>(sorted_index_[static_cast<size_t>(it - sorted_ids_.begin())]);
}

bool ShapeModel::init(const SliderCatalogue& catalogue, const char* macro_json, size_t macro_size,
                      const uint64_t* morph_names, uint32_t morph_count, const char** error) {
  auto fail = [&](const char* why) {
    if (error) *error = why;
    return false;
  };
  catalogue_ = &catalogue;
  morph_count_ = morph_count;
  missing_ = 0;
  refs_.clear();
  vars_.clear();

  // Sorted id -> index map (ties broken by index, so duplicates resolve to the first).
  core::Array<uint32_t> order(refs_.allocator());
  for (uint32_t i = 0; i < morph_count; ++i) order.push_back(i);
  std::sort(order.begin(), order.end(), [&](uint32_t a, uint32_t b) {
    return morph_names[a] != morph_names[b] ? morph_names[a] < morph_names[b] : a < b;
  });
  sorted_ids_.clear();
  sorted_index_.clear();
  for (uint32_t i : order) {
    if (!sorted_ids_.empty() && sorted_ids_.back() == morph_names[i]) continue;
    sorted_ids_.push_back(morph_names[i]);
    sorted_index_.push_back(i);
  }

  for (int& s : slider_of_macro_) s = -1;
  for (int& s : race_slider_) s = -1;
  for (uint32_t s = 0; s < catalogue.size(); ++s) {
    const SliderDef& d = catalogue[s];
    switch (d.macro) {
      case MacroVar::None:
        for (const SliderTarget& t : d.minus) {
          const int32_t m = find_morph(t.morph);
          if (m < 0) ++missing_;
          else refs_.push_back({s, m, -t.weight});
        }
        for (const SliderTarget& t : d.plus) {
          const int32_t m = find_morph(t.morph);
          if (m < 0) ++missing_;
          else refs_.push_back({s, m, t.weight});
        }
        break;
      case MacroVar::Height: slider_of_macro_[kHeight] = static_cast<int32_t>(s); break;
      case MacroVar::Weight: slider_of_macro_[kWeight] = static_cast<int32_t>(s); break;
      case MacroVar::Muscle: slider_of_macro_[kMuscle] = static_cast<int32_t>(s); break;
      case MacroVar::Proportions: slider_of_macro_[kProportions] = static_cast<int32_t>(s); break;
      case MacroVar::CupSize: slider_of_macro_[kCupsize] = static_cast<int32_t>(s); break;
      case MacroVar::Firmness: slider_of_macro_[kFirmness] = static_cast<int32_t>(s); break;
      case MacroVar::Race:
        for (int r = 0; r < 3; ++r)
          if (d.race.view() == kRaces[r]) race_slider_[r] = static_cast<int32_t>(s);
        break;
    }
  }

  yyjson_doc* doc = yyjson_read(macro_json, macro_size, 0);
  if (!doc) return fail("macro.json is not valid JSON");
  yyjson_val* mt = yyjson_obj_get(yyjson_doc_get_root(doc), "macrotargets");
  bool ok = yyjson_is_obj(mt);
  for (int v = 0; ok && v < 8; ++v) {
    Var var(vars_.allocator());
    yyjson_val* parts = yyjson_obj_get(yyjson_obj_get(mt, kVarNames[v]), "parts");
    ok = yyjson_is_arr(parts);
    size_t i, n;
    yyjson_val* p;
    yyjson_arr_foreach(parts, i, n, p) {
      Part part;
      part.lo = nominal(static_cast<float>(yyjson_get_num(yyjson_obj_get(p, "lowest"))));
      part.hi = nominal(static_cast<float>(yyjson_get_num(yyjson_obj_get(p, "highest"))));
      const char* lo = yyjson_get_str(yyjson_obj_get(p, "low"));
      const char* hi = yyjson_get_str(yyjson_obj_get(p, "high"));
      ok = ok && lo && hi && part.low.set(lo) && part.high.set(hi);
      var.parts.push_back(part);
    }
    ok = ok && !var.parts.empty();
    vars_.push_back(static_cast<Var&&>(var));
  }
  yyjson_doc_free(doc);
  if (!ok) return fail("macro.json is missing a macro variable or part");
  if (error) *error = nullptr;
  return true;
}

void ShapeModel::slider_values(const CharacterDNA& dna, const CharacterDNA* pa, const CharacterDNA* pb,
                               float* out) const {
  const float mix = clamp01(dna.heritage.shape_mix);
  for (uint32_t s = 0; s < catalogue_->size(); ++s) {
    const SliderDef& d = (*catalogue_)[s];
    if (d.set == SliderSet::Face) {
      float v = CharacterDNA::get(dna.face, d.key.view());
      if (pa && pb)
        v += CharacterDNA::get(pa->face, d.key.view()) * (1.0f - mix) + CharacterDNA::get(pb->face, d.key.view()) * mix;
      out[s] = clamp11(v);
    } else {
      out[s] = clamp11(CharacterDNA::get(dna.body, d.key.view()));
    }
  }
  // Realism clamp, region budget: many body sliders pushing one region the same way (e.g. chest
  // width, depth, V-shape, pectorals, breast lift and spacing all at -1) stack into shapes no real
  // body has and fold the mesh. Per region, the summed magnitude of the non-macro body sliders on
  // each side (shrink / grow) is capped at kRegionBudget; above it they're scaled down together.
  constexpr float kRegionBudget = 3.0f;
  const size_t n = catalogue_->size();
  for (size_t s = 0; s < n; ++s) {
    const SliderDef& d = (*catalogue_)[s];
    if (d.set != SliderSet::Body || d.macro != MacroVar::None) continue;
    bool first = true;  // handle each region once, at its first slider
    for (size_t q = 0; q < s && first; ++q) {
      const SliderDef& e = (*catalogue_)[q];
      first = !(e.set == SliderSet::Body && e.macro == MacroVar::None && e.region == d.region);
    }
    if (!first) continue;
    for (int side = 0; side < 2; ++side) {
      float sum = 0.0f;
      for (size_t q = s; q < n; ++q) {
        const SliderDef& e = (*catalogue_)[q];
        if (e.set == SliderSet::Body && e.macro == MacroVar::None && e.region == d.region)
          sum += side ? std::max(0.0f, out[q]) : std::max(0.0f, -out[q]);
      }
      if (sum <= kRegionBudget) continue;
      const float k = kRegionBudget / sum;
      for (size_t q = s; q < n; ++q) {
        const SliderDef& e = (*catalogue_)[q];
        if (e.set == SliderSet::Body && e.macro == MacroVar::None && e.region == d.region &&
            (side ? out[q] > 0.0f : out[q] < 0.0f))
          out[q] *= k;
      }
    }
  }
  // Realism clamp: extreme muscle and extreme fat together give broken, implausible shapes.
  // Keep (muscle01 + weight01) <= 1.75 by pulling both back equally.
  const int32_t sm = slider_of_macro_[kMuscle], sw = slider_of_macro_[kWeight];
  if (sm >= 0 && sw >= 0) {
    const float m = (out[sm] + 1.0f) * 0.5f, w = (out[sw] + 1.0f) * 0.5f;
    const float excess = m + w - 1.75f;
    if (excess > 0.0f) {
      out[sm] = clamp11((m - excess * 0.5f) * 2.0f - 1.0f);
      out[sw] = clamp11((w - excess * 0.5f) * 2.0f - 1.0f);
    }
  }
}

MacroValues ShapeModel::macro_values(const CharacterDNA& dna, const float* sv) const {
  MacroValues m;
  m.gender = 1.0f - clamp01(dna.sex);  // DNA: 0 = male; MakeHuman: 1 = male
  m.age = makehuman_age(dna.skin.age);
  auto from = [&](int var, float& dst) {
    const int32_t s = slider_of_macro_[var];
    if (s < 0) return;
    const SliderDef& d = (*catalogue_)[static_cast<size_t>(s)];
    const float v = sv[s];
    dst = clamp01(v >= 0.0f ? 0.5f + v * (d.range_hi - 0.5f) : 0.5f + v * (0.5f - d.range_lo));
  };
  from(kMuscle, m.muscle);
  from(kWeight, m.weight);
  from(kHeight, m.height);
  from(kProportions, m.proportions);
  from(kCupsize, m.cupsize);
  from(kFirmness, m.firmness);
  float sum = 0.0f;
  for (int r = 0; r < 3; ++r) {
    m.race[r] = race_slider_[r] >= 0 ? clamp01((sv[race_slider_[r]] + 1.0f) * 0.5f) : 0.5f;
    sum += m.race[r];
  }
  for (int r = 0; r < 3; ++r) m.race[r] = sum > 1e-6f ? m.race[r] / sum : 1.0f / 3.0f;
  return m;
}

void ShapeModel::add_macro(const MacroValues& m, float* weights) const {
  Term g[2], a[2], mu[2], w[2], ex[2], ex2[2];
  const int ng = terms(vars_[kGender].parts, m.gender, g);
  const int na = terms(vars_[kAge].parts, m.age, a);
  const int nm = terms(vars_[kMuscle].parts, m.muscle, mu);
  const int nw = terms(vars_[kWeight].parts, m.weight, w);
  char name[160];
  auto add = [&](float weight) {
    if (weight <= 1e-7f) return;
    const int32_t idx = find_morph(core::StringId(std::string_view(name)).value());
    if (idx >= 0) weights[idx] += weight;
  };
  for (int ig = 0; ig < ng; ++ig) {
    if (!*g[ig].name) continue;
    for (int ia = 0; ia < na; ++ia) {
      if (!*a[ia].name) continue;
      const float wga = g[ig].weight * a[ia].weight;
      for (int r = 0; r < 3; ++r) {  // racegenderage
        std::snprintf(name, sizeof name, "macrodetails.%s-%s-%s", kRaces[r], g[ig].name, a[ia].name);
        add(wga * m.race[r]);
      }
      for (int im = 0; im < nm; ++im) {
        if (!*mu[im].name) continue;
        for (int iw = 0; iw < nw; ++iw) {
          if (!*w[iw].name) continue;
          const float base = wga * mu[im].weight * w[iw].weight;
          if (base <= 1e-7f) continue;
          std::snprintf(name, sizeof name, "macrodetails.universal-%s-%s-%s-%s", g[ig].name, a[ia].name, mu[im].name,
                        w[iw].name);
          add(base);
          const int nh = terms(vars_[kHeight].parts, m.height, ex);
          for (int ih = 0; ih < nh; ++ih) {
            if (!*ex[ih].name) continue;
            std::snprintf(name, sizeof name, "macrodetails.height.%s-%s-%s-%s-%s", g[ig].name, a[ia].name, mu[im].name,
                          w[iw].name, ex[ih].name);
            add(base * ex[ih].weight);
          }
          const int np = terms(vars_[kProportions].parts, m.proportions, ex);
          for (int ip = 0; ip < np; ++ip) {
            if (!*ex[ip].name) continue;
            std::snprintf(name, sizeof name, "macrodetails.proportions.%s-%s-%s-%s-%s", g[ig].name, a[ia].name,
                          mu[im].name, w[iw].name, ex[ip].name);
            add(base * ex[ip].weight);
          }
          const int nc = terms(vars_[kCupsize].parts, m.cupsize, ex);
          const int nf = terms(vars_[kFirmness].parts, m.firmness, ex2);
          for (int ic = 0; ic < nc; ++ic) {
            if (!*ex[ic].name) continue;
            for (int iff = 0; iff < nf; ++iff) {
              if (!*ex2[iff].name) continue;
              std::snprintf(name, sizeof name, "breast.%s-%s-%s-%s-%s-%s", g[ig].name, a[ia].name, mu[im].name,
                            w[iw].name, ex[ic].name, ex2[iff].name);
              add(base * ex[ic].weight * ex2[iff].weight);
            }
          }
        }
      }
    }
  }
}

void ShapeModel::solve(const CharacterDNA& dna, const CharacterDNA* pa, const CharacterDNA* pb, float* weights) const {
  for (uint32_t i = 0; i < morph_count_; ++i) weights[i] = 0.0f;
  if (!catalogue_) return;
  // Slider values live on the stack for typical catalogues; larger ones fall back to the heap.
  constexpr uint32_t kStack = 512;
  float stack_values[kStack];
  core::Array<float> heap(refs_.allocator());
  float* sv = stack_values;
  if (catalogue_->size() > kStack) {
    heap.resize(catalogue_->size());
    sv = heap.data();
  }
  slider_values(dna, pa, pb, sv);
  for (const Ref& r : refs_) {
    const SliderDef& d = (*catalogue_)[r.slider];
    const float raw = sv[r.slider];
    const float v = raw >= 0.0f ? raw * d.range_hi : raw * -d.range_lo;
    if (r.weight < 0.0f && v < 0.0f) weights[r.morph] += -r.weight * -v;
    else if (r.weight > 0.0f && v > 0.0f) weights[r.morph] += r.weight * v;
  }
  add_macro(macro_values(dna, sv), weights);
}

}  // namespace kiln::character
