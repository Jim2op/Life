// M8 done-when checks on the real MakeHuman body (cooked by data/cook_makehuman.json into
// data/cooked/makehuman/). Skipped when the cooked mesh isn't there (fresh clone without the
// git-ignored MakeHuman data). Release builds run the full counts; debug runs fewer DNAs.

#include <doctest/doctest.h>
#include <kiln/asset/views.h>
#include <kiln/character/body.h>
#include <kiln/core/file.h>
#include <kiln/core/hash.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <string>
#include <vector>

using namespace kiln;
using namespace kiln::character;
using math::Vec3;

namespace {

#if defined(NDEBUG)
constexpr int kRandomDnas = 1000;
#else
constexpr int kRandomDnas = 40;
#endif

std::string repo(const char* rel) { return std::string(KILN_REPO_DIR) + "/" + rel; }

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

struct Result {
  std::vector<Vec3> p;
  BodyStats stats;
  int bad_values = 0;
  int folded = 0;          // folded triangles outside the neutral creases (must be 0)
  float repair_shift = 0;  // largest vertex move caused by the repair (m)
};

struct Body {
  core::Blob blob;
  asset::MeshView mesh;
  SliderCatalogue cat;
  ShapeModel model;
  BodyBuilder builder;
  bool ok = false;
  double init_ms = 0;

  Body() {
    const std::string path = repo("data/cooked/makehuman/characters/mh_base.kmesh");
    if (!std::filesystem::exists(path)) return;
    REQUIRE(core::read_file(path.c_str(), core::default_allocator(), blob) == core::FileError::None);
    REQUIRE(mesh.open(blob.data(), blob.size()));
    for (const char* rel : {"data/specs/body_sliders.json", "data/specs/face_sliders.json"}) {
      core::Blob b;
      REQUIRE(core::read_file(repo(rel).c_str(), core::default_allocator(), b) == core::FileError::None);
      REQUIRE(cat.load_json(reinterpret_cast<const char*>(b.data()), b.size(),
                            std::strstr(rel, "face") ? SliderSet::Face : SliderSet::Body));
    }
    core::Blob macro;
    REQUIRE(core::read_file(repo("data/specs/makehuman_macro.json").c_str(), core::default_allocator(), macro) ==
            core::FileError::None);
    std::vector<uint64_t> ids;
    for (const asset::MorphTarget& t : mesh.morphs()) ids.push_back(t.name);
    REQUIRE(model.init(cat, reinterpret_cast<const char*>(macro.data()), macro.size(), ids.data(),
                       static_cast<uint32_t>(ids.size())));
    const auto t0 = std::chrono::steady_clock::now();
    REQUIRE(builder.init(mesh, model));
    init_ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    ok = true;
  }

  Result build(const CharacterDNA& dna) const {
    Result r;
    r.p.resize(builder.vertex_count());
    std::vector<float> w(model.morph_count());
    std::vector<Vec3> raw(builder.vertex_count());
    builder.build_unrepaired(dna, raw.data(), w.data());
    r.stats = builder.build(dna, nullptr, nullptr, r.p.data(), w.data());
    for (size_t v = 0; v < r.p.size(); ++v) {
      const Vec3 x = r.p[v];
      if (!std::isfinite(x.x) || !std::isfinite(x.y) || !std::isfinite(x.z)) ++r.bad_values;
      r.repair_shift = std::max(r.repair_shift, math::length(x - raw[v]));
    }
    std::vector<uint8_t> f(builder.triangle_count());
    builder.folded(r.p.data(), f.data());
    for (uint32_t t = 0; t < builder.triangle_count(); ++t) r.folded += f[t] && !builder.neutral_crease(t);
    return r;
  }
};

Body& body() {
  static Body b;
  return b;
}

uint64_t hash_positions(const std::vector<Vec3>& p) { return core::xxh64(p.data(), p.size() * sizeof(Vec3), 0); }

}  // namespace

TEST_CASE("shape mesh: every catalogue target exists in the cooked body") {
  Body& b = body();
  if (!b.ok) {
    MESSAGE("cooked MakeHuman body missing: skipped (cook data/cook_makehuman.json)");
    return;
  }
  uint32_t creases = 0;
  for (uint32_t t = 0; t < b.builder.triangle_count(); ++t) creases += b.builder.neutral_crease(t);
  MESSAGE("body: " << b.mesh.vertex_count() << " vertices, " << b.builder.triangle_count() << " triangles, "
                   << b.mesh.morphs().count << " morph targets; " << creases
                   << " neutral-crease triangles; builder init " << b.init_ms << " ms");
  CHECK(b.model.missing() == 0);
}

TEST_CASE("shape mesh: random DNAs build without NaNs or inverted triangles (M8 done-when)") {
  Body& b = body();
  if (!b.ok) return;
  Rng r{20261129};
  int worst_after = 0, total_bad = 0, repaired_dnas = 0;
  uint32_t worst_before = 0;
  float worst_shift = 0;
  double total_ms = 0, worst_ms = 0;
  for (int i = 0; i < kRandomDnas; ++i) {
    CharacterDNA d;
    d.sex = r.unit();
    d.skin.age = 18.0f + r.unit() * 72.0f;
    for (size_t s = 0; s < b.cat.size(); ++s) {
      const SliderDef& def = b.cat[s];
      float v = (r.unit() + r.unit() + r.unit()) / 1.5f - 1.0f;  // most values near 0
      if (r.unit() < 0.05f) v = r.unit() < 0.5f ? -1.0f : 1.0f;  // some at the extremes
      CharacterDNA::set(def.set == SliderSet::Face ? d.face : d.body, def.key.view(), v);
    }
    std::vector<Vec3> p(b.builder.vertex_count());
    std::vector<float> w(b.model.morph_count());
    const auto t0 = std::chrono::steady_clock::now();
    b.builder.build(d, nullptr, nullptr, p.data(), w.data());
    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    total_ms += ms;
    worst_ms = std::max(worst_ms, ms);
    const Result res = b.build(d);
    worst_after = std::max(worst_after, res.folded);
    worst_before = std::max(worst_before, res.stats.folded_before);
    repaired_dnas += res.stats.folded_before > 0;
    worst_shift = std::max(worst_shift, res.repair_shift);
    total_bad += res.bad_values;
  }
  MESSAGE(kRandomDnas << " random DNAs: build " << total_ms / kRandomDnas << " ms avg, " << worst_ms
                      << " ms worst (budget 50 ms); folds before repair: worst " << worst_before << ", in "
                      << repaired_dnas << " DNAs; after repair: worst " << worst_after << "; largest repair move "
                      << worst_shift * 1000 << " mm");
  CHECK(total_bad == 0);
  CHECK(worst_after == 0);
#if defined(NDEBUG)
  CHECK(worst_ms < 50.0);  // the rebuild budget is a release budget (sub-plan 01 §6)
#endif
}

TEST_CASE("shape mesh: every body slider sweeps smoothly on both sexes (M8 done-when)") {
  Body& b = body();
  if (!b.ok) return;
  int failures = 0, repaired = 0;
  for (float sex : {0.0f, 1.0f}) {
    for (size_t s = 0; s < b.cat.size(); ++s) {
      const SliderDef& def = b.cat[s];
      if (def.set != SliderSet::Body) continue;
      std::vector<Vec3> prev;
      std::vector<float> steps;
      int folded = 0, bad = 0;
      for (int k = 0; k <= 20; ++k) {
        CharacterDNA d;
        d.sex = sex;
        d.skin.age = 30.0f;
        CharacterDNA::set(d.body, def.key.view(), -1.0f + 0.1f * static_cast<float>(k));
        const Result res = b.build(d);
        folded += res.folded;
        bad += res.bad_values;
        repaired += res.stats.folded_before > 0;
        if (!prev.empty()) {
          float m = 0;
          for (size_t v = 0; v < res.p.size(); ++v) m = std::max(m, math::length(res.p[v] - prev[v]));
          steps.push_back(m);
        }
        prev = res.p;
      }
      // Popping = one step moving far more than the typical step (the morphs are piecewise linear,
      // so a smooth slider has nearly equal steps; the repair only nudges a few vertices).
      std::vector<float> sorted = steps;
      std::sort(sorted.begin(), sorted.end());
      const float median = sorted[sorted.size() / 2];
      const float worst = sorted.back();
      if (worst > 3.0f * median + 0.002f || folded || bad) {
        ++failures;
        MESSAGE("slider " << def.key.view() << " sex " << sex << ": worst step " << worst * 1000 << " mm, median "
                          << median * 1000 << " mm, folded " << folded << ", bad " << bad);
      }
    }
  }
  MESSAGE("slider sweeps: " << repaired << " of " << 2 * 42 * 21 << " sweep steps needed a fold repair");
  CHECK(failures == 0);
}

TEST_CASE("shape mesh: extreme corners build cleanly after the clamp (M8 done-when)") {
  Body& b = body();
  if (!b.ok) return;
  for (float corner : {-1.0f, 1.0f}) {
    for (float sex : {0.0f, 1.0f}) {
      CharacterDNA d;
      d.sex = sex;
      d.skin.age = corner < 0 ? 18.0f : 90.0f;
      for (size_t s = 0; s < b.cat.size(); ++s)
        if (b.cat[s].set == SliderSet::Body) CharacterDNA::set(d.body, b.cat[s].key.view(), corner);
      const Result res = b.build(d);
      MESSAGE("all body sliders at " << corner << ", sex " << sex << ": folds before repair "
                                     << res.stats.folded_before << ", after " << res.folded << ", repair move "
                                     << res.repair_shift * 1000 << " mm");
      CHECK(res.bad_values == 0);
      CHECK(res.folded == 0);
    }
  }
}

TEST_CASE("shape mesh: the same DNA gives an identical mesh hash (M8 done-when)") {
  Body& b = body();
  if (!b.ok) return;
  CharacterDNA d;
  d.sex = 0.3f;
  d.skin.age = 41.0f;
  CharacterDNA::set(d.body, "height", 0.4f);
  CharacterDNA::set(d.body, "fat", 0.6f);
  CharacterDNA::set(d.body, "muscle", -1.0f);  // needs a fold repair: the repair must be deterministic too
  CharacterDNA::set(d.face, "nose.width1", -0.3f);
  CHECK(hash_positions(b.build(d).p) == hash_positions(b.build(d).p));
}

TEST_CASE("shape mesh: height slider spans a realistic adult range") {
  Body& b = body();
  if (!b.ok) return;
  auto stature = [&](float sex, float h) {
    CharacterDNA d;
    d.sex = sex;
    d.skin.age = 30.0f;
    CharacterDNA::set(d.body, "height", h);
    const Result res = b.build(d);
    float lo = 1e9f, hi = -1e9f;
    for (const Vec3& v : res.p) {
      lo = std::min(lo, v.y);
      hi = std::max(hi, v.y);
    }
    return hi - lo;
  };
  const float m_lo = stature(0, -1), m_mid = stature(0, 0), m_hi = stature(0, 1);
  const float f_lo = stature(1, -1), f_mid = stature(1, 0), f_hi = stature(1, 1);
  MESSAGE("stature male " << m_lo << " / " << m_mid << " / " << m_hi << " m, female " << f_lo << " / " << f_mid << " / "
                          << f_hi << " m");
  CHECK(m_lo > 1.45f);
  CHECK(m_hi < 2.05f);
  CHECK(f_lo > 1.35f);
  CHECK(f_hi < 1.95f);
  CHECK(m_lo < m_mid);
  CHECK(m_mid < m_hi);
}

// Measures the realism limits used by tools/scripts/gen_slider_catalogues.py (FACE_RANGES). Not a
// pass/fail check: run with -tc="*safe ranges*" after changing the base mesh or targets.
TEST_CASE("shape mesh: safe ranges per slider (measurement)" * doctest::skip()) {
  Body& b = body();
  if (!b.ok) return;
  auto folds = [&](const SliderDef& def, float v) {
    int worst = 0;
    for (float sex : {0.0f, 0.5f, 1.0f})
      for (float age : {18.0f, 45.0f, 90.0f}) {
        CharacterDNA d;
        d.sex = sex;
        d.skin.age = age;
        CharacterDNA::set(def.set == SliderSet::Face ? d.face : d.body, def.key.view(), v);
        std::vector<Vec3> p(b.builder.vertex_count());
        std::vector<float> w(b.model.morph_count());
        b.builder.build_unrepaired(d, p.data(), w.data());
        std::vector<uint8_t> f(b.builder.triangle_count());
        b.builder.folded(p.data(), f.data());
        int n = 0;
        for (uint32_t t = 0; t < f.size(); ++t) n += f[t] && !b.builder.neutral_crease(t);
        worst = std::max(worst, n);
      }
    return worst;
  };
  std::string out;
  for (size_t s = 0; s < b.cat.size(); ++s) {
    const SliderDef& def = b.cat[s];
    if (def.macro != MacroVar::None) continue;
    float lim[2] = {1.0f, 1.0f};
    for (int side = 0; side < 2; ++side) {
      const float sign = side == 0 ? -1.0f : 1.0f;
      if (folds(def, sign) == 0) continue;
      float lo = 0.0f, hi = 1.0f;
      for (int it = 0; it < 7; ++it) {
        const float mid = 0.5f * (lo + hi);
        (folds(def, sign * mid) == 0 ? lo : hi) = mid;
      }
      lim[side] = std::floor(lo * 0.9f * 20.0f) / 20.0f;  // 10% margin, 0.05 steps
    }
    if (lim[0] < 1.0f || lim[1] < 1.0f) {
      char buf[96];
      std::snprintf(buf, sizeof buf, " | %s [%.2f, %.2f]", std::string(def.key.view()).c_str(), -lim[0] * -def.range_lo, lim[1] * def.range_hi);
      out += buf;
    }
  }
  MESSAGE("slider limits without folds (effect at -1, +1):" << out);
}

