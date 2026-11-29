#include <doctest/doctest.h>
#include <kiln/character/catalogue.h>
#include <kiln/core/file.h>
#include <kiln/core/string_id.h>

#include <yyjson.h>

#include <cstring>
#include <filesystem>
#include <set>
#include <string>

using namespace kiln;
using namespace kiln::character;

namespace {

std::string repo(const char* rel) { return std::string(KILN_REPO_DIR) + "/" + rel; }

bool read_text(const std::string& path, core::Blob& out) {
  return core::read_file(path.c_str(), core::default_allocator(), out) == core::FileError::None;
}

bool load(SliderCatalogue& cat, const char* rel) {
  const SliderSet set = std::strstr(rel, "face") ? SliderSet::Face : SliderSet::Body;
  core::Blob b;
  REQUIRE(read_text(repo(rel), b));
  const char* err = nullptr;
  const bool ok = cat.load_json(reinterpret_cast<const char*>(b.data()), b.size(), set, &err);
  if (!ok) MESSAGE("catalogue error: " << std::string(err ? err : "?"));
  return ok;
}

}  // namespace

TEST_CASE("catalogue: body and face catalogues load with unique keys") {
  SliderCatalogue cat;
  REQUIRE(load(cat, "data/specs/body_sliders.json"));
  const size_t body = cat.size();
  REQUIRE(load(cat, "data/specs/face_sliders.json"));
  const size_t face = cat.size() - body;
  MESSAGE("body sliders: " << body << ", face sliders: " << face);
  CHECK(body >= 40);   // sub-plan 01: ~40 body sliders
  CHECK(face >= 100);  // ~100 face keys
  std::set<std::string> keys;
  for (size_t i = 0; i < cat.size(); ++i) {
    const SliderDef& d = cat[i];
    CHECK(keys.insert(std::string(d.key.view())).second);
    CHECK(!d.region.empty());
    if (d.macro == MacroVar::None) CHECK(d.minus.size() + d.plus.size() > 0);
    for (const SliderTarget& t : d.minus) CHECK(t.morph != 0);
    for (const SliderTarget& t : d.plus) CHECK(t.morph != 0);
  }
  // The plan's example keys exist.
  for (const char* k : {"height", "muscle", "fat", "chest.size", "waist.width", "hips.width"}) {
    if (std::strcmp(k, "hips.width") == 0) continue;  // catalogue uses "hip.width"
    CHECK(cat.find(k) != nullptr);
  }
  CHECK(cat.find("hip.width") != nullptr);
  CHECK(cat.find("height")->macro == MacroVar::Height);
  CHECK(cat.find("ancestry.asian")->macro == MacroVar::Race);
  CHECK(cat.find("ancestry.asian")->race.view() == "asian");
  // Loading the same file twice is a duplicate-key error and leaves the catalogue unchanged.
  const size_t before = cat.size();
  CHECK_FALSE(load(cat, "data/specs/body_sliders.json"));
  CHECK(cat.size() == before);
}

TEST_CASE("catalogue: morph ids match the cooker's naming") {
  CHECK(morph_id_for_target("torso/measure-shoulder-dist-incr") ==
        core::StringId("torso.measure-shoulder-dist-incr").value());
}

TEST_CASE("catalogue: a full-catalogue DNA round-trips through binary with the key table") {
  SliderCatalogue cat;
  REQUIRE(load(cat, "data/specs/body_sliders.json"));
  REQUIRE(load(cat, "data/specs/face_sliders.json"));
  CharacterDNA d;
  for (size_t i = 0; i < cat.size(); ++i) {
    const float v = static_cast<float>((i * 37) % 201) / 100.0f - 1.0f;
    CharacterDNA::set(cat[i].set == SliderSet::Face ? d.face : d.body, cat[i].key.view(), v);
  }
  core::Array<uint8_t> bin;
  REQUIRE(dna_to_binary(d, bin));
  MESSAGE("binary DNA with every catalogue key set: " << bin.size() << " bytes");
  CharacterDNA back;
  REQUIRE(dna_from_binary(bin.data(), bin.size(), cat.key_table(), back) == DnaError::None);
  bool text_equal = false;
  CHECK(dna_max_difference(d, back, &text_equal) <= 1.0f / 32767.0f);
  CHECK(text_equal);
  CHECK(dna_sanitize(back, cat.key_table()) == 0);
}

TEST_CASE("skeleton spec: valid hierarchy, sockets and 52 FACS shapes") {
  core::Blob b;
  REQUIRE(read_text(repo("data/specs/skeleton_spec.json"), b));
  yyjson_doc* doc = yyjson_read(reinterpret_cast<const char*>(b.data()), b.size(), 0);
  REQUIRE(doc);
  yyjson_val* root = yyjson_doc_get_root(doc);
  CHECK(yyjson_get_uint(yyjson_obj_get(root, "version")) == 1);
  yyjson_val* joints = yyjson_obj_get(root, "joints");
  REQUIRE(yyjson_is_arr(joints));
  std::set<std::string> names;
  std::set<std::string> mpfb_refs;
  size_t i, n, jiggle = 0, twist = 0;
  yyjson_val* j;
  yyjson_arr_foreach(joints, i, n, j) {
    const std::string name = yyjson_get_str(yyjson_obj_get(j, "name"));
    const std::string parent = yyjson_get_str(yyjson_obj_get(j, "parent"));
    CHECK(names.insert(name).second);
    if (i == 0) CHECK(parent.empty());
    else CHECK(names.count(parent) == 1);  // parents before children
    yyjson_val* place = yyjson_obj_get(j, "place");
    if (yyjson_val* m = yyjson_obj_get(place, "mpfb"))
      mpfb_refs.insert(std::string(yyjson_get_str(yyjson_obj_get(place, "rig"))) + ":" + yyjson_get_str(m));
    else {
      yyjson_val* l = yyjson_obj_get(place, "lerp");
      REQUIRE(yyjson_arr_size(l) == 2);
      CHECK(names.count(yyjson_get_str(yyjson_arr_get(l, 0))) == 1);
      // The second end may be any spec joint (a child is fine: placement isn't parenting).
    }
    size_t fi, fn;
    yyjson_val* f;
    yyjson_arr_foreach(yyjson_obj_get(j, "flags"), fi, fn, f) {
      jiggle += std::strcmp(yyjson_get_str(f), "jiggle") == 0;
      twist += std::strcmp(yyjson_get_str(f), "twist") == 0;
    }
  }
  MESSAGE("joints: " << names.size() << " (" << twist << " twist, " << jiggle << " jiggle)");
  CHECK(names.size() >= 75);  // ~80 body joints + face joints
  CHECK(jiggle == 11);        // M7b regions
  CHECK(twist == 8);
  for (const char* must : {"root", "pelvis", "spine_01", "spine_03", "neck_02", "head", "jaw", "eye_l", "tongue_01",
                           "upperarm_twist_01_l", "pinky_03_r", "ball_l"})
    CHECK(names.count(must) == 1);
  // Lerp second ends resolve too.
  yyjson_arr_foreach(joints, i, n, j) {
    if (yyjson_val* l = yyjson_obj_get(yyjson_obj_get(j, "place"), "lerp"))
      CHECK(names.count(yyjson_get_str(yyjson_arr_get(l, 1))) == 1);
  }
  yyjson_val* sockets = yyjson_obj_get(root, "sockets");
  std::set<std::string> socket_names;
  yyjson_arr_foreach(sockets, i, n, j) {
    socket_names.insert(yyjson_get_str(yyjson_obj_get(j, "name")));
    CHECK(names.count(yyjson_get_str(yyjson_obj_get(j, "joint"))) == 1);
  }
  for (const char* s : {"weapon_r", "weapon_l", "back", "holster_r", "head_attach", "glasses",
                        "prosthetic_below_knee_l", "prosthetic_above_elbow_r"})
    CHECK(socket_names.count(s) == 1);
  yyjson_val* facs = yyjson_obj_get(root, "facs_shapes");
  CHECK(yyjson_arr_size(facs) == 52);
  std::set<std::string> facs_names;
  yyjson_arr_foreach(facs, i, n, j) facs_names.insert(yyjson_get_str(j));
  CHECK(facs_names.size() == 52);
  for (const char* s : {"browInnerUp", "eyeBlinkLeft", "jawOpen", "mouthSmileRight", "noseSneerLeft", "tongueOut"})
    CHECK(facs_names.count(s) == 1);

  // Every MPFB joint referenced exists in the fetched MakeHuman rigs (skipped without the data).
  const std::string rigs = repo("data/source/makehuman/mpfb2_data/rigs/standard/");
  if (std::filesystem::exists(rigs)) {
    for (const std::string& ref : mpfb_refs) {
      const std::string rig = ref.substr(0, ref.find(':')), joint = ref.substr(ref.find(':') + 1);
      core::Blob rb;
      REQUIRE(read_text(rigs + "rig." + rig + ".json", rb));
      yyjson_doc* rd = yyjson_read(reinterpret_cast<const char*>(rb.data()), rb.size(), 0);
      REQUIRE(rd);
      CHECK_MESSAGE(yyjson_obj_get(yyjson_doc_get_root(rd), joint.c_str()) != nullptr, ref);
      yyjson_doc_free(rd);
    }
  } else {
    MESSAGE("MakeHuman data not fetched: skipped the MPFB joint check");
  }
  yyjson_doc_free(doc);
}
