#include <doctest/doctest.h>
#include <kiln/character/shape.h>
#include <kiln/core/file.h>
#include <kiln/core/string_id.h>

#include <cstring>
#include <string>
#include <vector>

using namespace kiln;
using namespace kiln::character;

namespace {

std::string repo(const char* rel) { return std::string(KILN_REPO_DIR) + "/" + rel; }

std::string read(const char* rel) {
  core::Blob b;
  REQUIRE(core::read_file(repo(rel).c_str(), core::default_allocator(), b) == core::FileError::None);
  return std::string(reinterpret_cast<const char*>(b.data()), b.size());
}

const char* kBody = R"({"version": 1, "sliders": [
  {"key": "height", "region": "overall", "macro": "height"},
  {"key": "fat", "region": "overall", "macro": "weight"},
  {"key": "muscle", "region": "overall", "macro": "muscle"},
  {"key": "proportions", "region": "overall", "macro": "proportions"},
  {"key": "chest.size", "region": "chest", "macro": "cupsize"},
  {"key": "breast.firmness", "region": "chest", "macro": "firmness"},
  {"key": "waist.width", "region": "waist",
   "minus": [{"target": "torso/measure-waist-circ-decr"}], "plus": [{"target": "torso/measure-waist-circ-incr"}]},
  {"key": "hand.size", "region": "hands",
   "minus": [{"target": "hands/l-hand-scale-decr"}, {"target": "hands/r-hand-scale-decr"}],
   "plus": [{"target": "hands/l-hand-scale-incr", "weight": 0.5}, {"target": "hands/r-hand-scale-incr", "weight": 0.5}]}
]})";
const char* kFace = R"({"version": 1, "sliders": [
  {"key": "nose.width1", "region": "nose",
   "minus": [{"target": "nose/nose-width1-decr"}], "plus": [{"target": "nose/nose-width1-incr"}]},
  {"key": "head.oval", "region": "head_shape", "minus": [], "plus": [{"target": "head/head-oval"}]},
  {"key": "ancestry.african", "region": "head_shape", "macro": "race:african"},
  {"key": "ancestry.asian", "region": "head_shape", "macro": "race:asian"},
  {"key": "ancestry.caucasian", "region": "head_shape", "macro": "race:caucasian"}
]})";

// A fake mesh's morph list: the slider targets plus every macro combination name.
struct Fixture {
  SliderCatalogue cat;
  std::vector<std::string> names;
  std::vector<uint64_t> ids;
  ShapeModel model;
  std::string macro = read("data/specs/makehuman_macro.json");

  int index(const std::string& n) const {
    for (size_t i = 0; i < names.size(); ++i)
      if (names[i] == n) return static_cast<int>(i);
    return -1;
  }
  float w(const std::vector<float>& weights, const std::string& n) const {
    const int i = index(n);
    REQUIRE_MESSAGE(i >= 0, n);
    return weights[static_cast<size_t>(i)];
  }

  Fixture() {
    REQUIRE(cat.load_json(kBody, std::strlen(kBody), SliderSet::Body));
    REQUIRE(cat.load_json(kFace, std::strlen(kFace), SliderSet::Face));
    names = {"torso.measure-waist-circ-decr", "torso.measure-waist-circ-incr", "hands.l-hand-scale-decr",
             "hands.r-hand-scale-decr",       "hands.l-hand-scale-incr",       "hands.r-hand-scale-incr",
             "nose.nose-width1-decr",         "nose.nose-width1-incr",         "head.head-oval"};
    const char* genders[] = {"female", "male"};
    const char* ages[] = {"baby", "child", "young", "old"};
    const char* muscles[] = {"minmuscle", "averagemuscle", "maxmuscle"};
    const char* weights[] = {"minweight", "averageweight", "maxweight"};
    for (const char* g : genders)
      for (const char* a : ages) {
        for (const char* r : {"african", "asian", "caucasian"}) names.push_back(std::string("macrodetails.") + r + "-" + g + "-" + a);
        for (const char* m : muscles)
          for (const char* wt : weights) {
            const std::string base = std::string(g) + "-" + a + "-" + m + "-" + wt;
            names.push_back("macrodetails.universal-" + base);
            names.push_back("macrodetails.height." + base + "-minheight");
            names.push_back("macrodetails.height." + base + "-maxheight");
            names.push_back("macrodetails.proportions." + base + "-idealproportions");
            names.push_back("macrodetails.proportions." + base + "-uncommonproportions");
            if (std::strcmp(g, "female") == 0)
              for (const char* c : {"mincup", "averagecup", "maxcup"})
                for (const char* f : {"minfirmness", "averagefirmness", "maxfirmness"})
                  names.push_back("breast." + base + "-" + c + "-" + f);
          }
      }
    for (const std::string& n : names) ids.push_back(core::StringId(n).value());
    const char* err = nullptr;
    REQUIRE(model.init(cat, macro.data(), macro.size(), ids.data(), static_cast<uint32_t>(ids.size()), &err));
    CHECK(model.missing() == 0);
  }
  std::vector<float> solve(const CharacterDNA& d, const CharacterDNA* a = nullptr, const CharacterDNA* b = nullptr) {
    std::vector<float> out(ids.size(), -1.0f);
    model.solve(d, a, b, out.data());
    return out;
  }
  float sum_prefix(const std::vector<float>& weights, const std::string& prefix) const {
    float s = 0;
    for (size_t i = 0; i < names.size(); ++i)
      if (names[i].rfind(prefix, 0) == 0) s += weights[i];
    return s;
  }
};

}  // namespace

TEST_CASE("shape: MakeHuman age mapping") {
  CHECK(makehuman_age(1.0f) == doctest::Approx(0.0f));
  CHECK(makehuman_age(11.0f) == doctest::Approx(0.1875f));
  CHECK(makehuman_age(25.0f) == doctest::Approx(0.5f));
  CHECK(makehuman_age(90.0f) == doctest::Approx(1.0f));
  CHECK(makehuman_age(200.0f) == doctest::Approx(1.0f));
  CHECK(makehuman_age(57.5f) == doctest::Approx(0.75f));
}

TEST_CASE("shape: minus/plus sliders drive their targets") {
  Fixture f;
  CharacterDNA d;
  d.skin.age = 25.0f;
  CharacterDNA::set(d.body, "waist.width", 0.6f);
  CharacterDNA::set(d.body, "hand.size", -0.4f);
  CharacterDNA::set(d.face, "nose.width1", 0.25f);
  CharacterDNA::set(d.face, "head.oval", -0.5f);  // one-directional: negative does nothing
  const std::vector<float> w = f.solve(d);
  CHECK(f.w(w, "torso.measure-waist-circ-incr") == doctest::Approx(0.6f));
  CHECK(f.w(w, "torso.measure-waist-circ-decr") == 0.0f);
  CHECK(f.w(w, "hands.l-hand-scale-decr") == doctest::Approx(0.4f));
  CHECK(f.w(w, "hands.r-hand-scale-decr") == doctest::Approx(0.4f));
  CHECK(f.w(w, "hands.l-hand-scale-incr") == 0.0f);
  CHECK(f.w(w, "nose.nose-width1-incr") == doctest::Approx(0.25f));
  CHECK(f.w(w, "head.head-oval") == 0.0f);
  CharacterDNA::set(d.body, "hand.size", 1.0f);
  const std::vector<float> w2 = f.solve(d);
  CHECK(f.w(w2, "hands.r-hand-scale-incr") == doctest::Approx(0.5f));  // per-target weight
}

TEST_CASE("shape: neutral DNA gives MakeHuman's average young adult blend") {
  Fixture f;
  CharacterDNA d;
  d.sex = 0.5f;
  d.skin.age = 25.0f;
  const std::vector<float> w = f.solve(d);
  CHECK(f.w(w, "macrodetails.universal-female-young-averagemuscle-averageweight") == doctest::Approx(0.5f));
  CHECK(f.w(w, "macrodetails.universal-male-young-averagemuscle-averageweight") == doctest::Approx(0.5f));
  CHECK(f.sum_prefix(w, "macrodetails.universal-") == doctest::Approx(1.0f));
  CHECK(f.sum_prefix(w, "macrodetails.height.") == doctest::Approx(0.0f));       // height 0.5 = no height target
  CHECK(f.sum_prefix(w, "macrodetails.proportions.") == doctest::Approx(0.0f));  // 0.5 = neither end
  // Ancestry defaults to an even three-way blend.
  CHECK(f.w(w, "macrodetails.asian-female-young") == doctest::Approx(0.5f / 3.0f));
  CHECK(f.sum_prefix(w, "macrodetails.african-") + f.sum_prefix(w, "macrodetails.asian-") +
            f.sum_prefix(w, "macrodetails.caucasian-") ==
        doctest::Approx(1.0f));
}

TEST_CASE("shape: macro sliders split weights like MakeHuman") {
  Fixture f;
  CharacterDNA d;
  d.sex = 0.0f;         // male
  d.skin.age = 57.5f;   // halfway young -> old
  CharacterDNA::set(d.body, "muscle", 1.0f);   // maxmuscle
  CharacterDNA::set(d.body, "fat", -0.5f);     // 0.25: half min, half average
  CharacterDNA::set(d.body, "height", 1.0f);   // maxheight
  CharacterDNA::set(d.body, "proportions", -1.0f);
  CharacterDNA::set(d.face, "ancestry.african", 1.0f);
  CharacterDNA::set(d.face, "ancestry.asian", -1.0f);
  CharacterDNA::set(d.face, "ancestry.caucasian", -1.0f);
  const std::vector<float> w = f.solve(d);
  CHECK(f.w(w, "macrodetails.universal-male-young-maxmuscle-minweight") == doctest::Approx(0.25f));
  CHECK(f.w(w, "macrodetails.universal-male-old-maxmuscle-averageweight") == doctest::Approx(0.25f));
  CHECK(f.sum_prefix(w, "macrodetails.universal-female") == doctest::Approx(0.0f));
  CHECK(f.w(w, "macrodetails.height.male-old-maxmuscle-minweight-maxheight") == doctest::Approx(0.25f));
  CHECK(f.w(w, "macrodetails.proportions.male-young-maxmuscle-averageweight-uncommonproportions") ==
        doctest::Approx(0.25f));
  CHECK(f.w(w, "macrodetails.african-male-old") == doctest::Approx(0.5f));
  CHECK(f.sum_prefix(w, "macrodetails.asian-") == doctest::Approx(0.0f));
  CHECK(f.sum_prefix(w, "breast.") == doctest::Approx(0.0f));  // no male breast targets in the data
}

TEST_CASE("shape: realism clamp limits extreme muscle + fat") {
  Fixture f;
  CharacterDNA d;
  CharacterDNA::set(d.body, "muscle", 1.0f);
  CharacterDNA::set(d.body, "fat", 1.0f);
  std::vector<float> sv(f.cat.size());
  f.model.slider_values(d, nullptr, nullptr, sv.data());
  const MacroValues m = f.model.macro_values(d, sv.data());
  CHECK(m.muscle + m.weight == doctest::Approx(1.75f));
  CHECK(m.muscle == doctest::Approx(m.weight));
}

TEST_CASE("shape: heritage blends the parents' faces, plus the child's own offsets") {
  Fixture f;
  CharacterDNA a, b, child;
  CharacterDNA::set(a.face, "nose.width1", -0.8f);
  CharacterDNA::set(b.face, "nose.width1", 0.4f);
  child.heritage.shape_mix = 0.25f;
  CharacterDNA::set(child.face, "nose.width1", 0.1f);
  std::vector<float> sv(f.cat.size());
  f.model.slider_values(child, &a, &b, sv.data());
  const int s = static_cast<int>(f.cat.find("nose.width1") - &f.cat[0]);
  CHECK(sv[static_cast<size_t>(s)] == doctest::Approx(-0.8f * 0.75f + 0.4f * 0.25f + 0.1f));
}

TEST_CASE("shape: same DNA gives bit-identical weights") {
  Fixture f;
  CharacterDNA d;
  d.sex = 0.37f;
  d.skin.age = 44.0f;
  CharacterDNA::set(d.body, "fat", 0.3f);
  CharacterDNA::set(d.body, "chest.size", 0.7f);
  const std::vector<float> a = f.solve(d), b = f.solve(d);
  CHECK(std::memcmp(a.data(), b.data(), a.size() * sizeof(float)) == 0);
  CHECK(f.sum_prefix(a, "breast.") > 0.0f);
}

TEST_CASE("shape: missing targets are counted, not fatal") {
  SliderCatalogue cat;
  REQUIRE(cat.load_json(kBody, std::strlen(kBody), SliderSet::Body));
  const std::string macro = read("data/specs/makehuman_macro.json");
  const uint64_t ids[] = {core::StringId("torso.measure-waist-circ-incr").value()};
  ShapeModel m;
  REQUIRE(m.init(cat, macro.data(), macro.size(), ids, 1));
  CHECK(m.missing() == 5);  // waist decr + 4 hand targets
}
