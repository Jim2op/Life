// Skeleton fitter on the real cooked MakeHuman rig and body (data/cooked/makehuman/). Skipped when
// the cooked files are missing (fresh clone without the git-ignored MakeHuman data).

#include <doctest/doctest.h>
#include <kiln/character/body.h>
#include <kiln/character/fit.h>
#include <kiln/core/file.h>
#include <kiln/core/string_id.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <string>
#include <vector>

using namespace kiln;
using namespace kiln::character;
using math::Vec3;

namespace {

std::string repo(const char* rel) { return std::string(KILN_REPO_DIR) + "/" + rel; }

struct Rig {
  core::Blob mesh_blob, rig_blob;
  asset::MeshView mesh;
  asset::RigView rig;
  SliderCatalogue cat;
  ShapeModel model;
  BodyBuilder body;
  SkeletonFitter fitter;
  std::vector<uint64_t> ids;
  bool ok = false;

  Rig() {
    const std::string mp = repo("data/cooked/makehuman/characters/mh_base.kmesh");
    const std::string rp = repo("data/cooked/makehuman/characters/mh_base.krig");
    if (!std::filesystem::exists(mp) || !std::filesystem::exists(rp)) return;
    REQUIRE(core::read_file(mp.c_str(), core::default_allocator(), mesh_blob) == core::FileError::None);
    REQUIRE(core::read_file(rp.c_str(), core::default_allocator(), rig_blob) == core::FileError::None);
    REQUIRE(mesh.open(mesh_blob.data(), mesh_blob.size()));
    REQUIRE(rig.open(rig_blob.data(), rig_blob.size()));
    for (const char* rel : {"data/specs/body_sliders.json", "data/specs/face_sliders.json"}) {
      core::Blob b;
      REQUIRE(core::read_file(repo(rel).c_str(), core::default_allocator(), b) == core::FileError::None);
      REQUIRE(cat.load_json(reinterpret_cast<const char*>(b.data()), b.size(),
                            std::strstr(rel, "face") ? SliderSet::Face : SliderSet::Body));
    }
    core::Blob macro;
    REQUIRE(core::read_file(repo("data/specs/makehuman_macro.json").c_str(), core::default_allocator(), macro) ==
            core::FileError::None);
    for (const asset::MorphTarget& t : mesh.morphs()) ids.push_back(t.name);
    REQUIRE(model.init(cat, reinterpret_cast<const char*>(macro.data()), macro.size(), ids.data(),
                       static_cast<uint32_t>(ids.size())));
    REQUIRE(body.init(mesh, model));
    REQUIRE(fitter.init(rig, ids.data(), static_cast<uint32_t>(ids.size())));
    ok = true;
  }
  int32_t joint(const char* name) const { return rig.find_joint(core::StringId(name).value()); }
  std::vector<Vec3> fit(const CharacterDNA& d, std::vector<Vec3>* body_out = nullptr) const {
    std::vector<float> w(ids.size());
    std::vector<Vec3> p(body.vertex_count());
    body.build(d, nullptr, nullptr, p.data(), w.data());
    if (body_out) *body_out = p;
    std::vector<Vec3> j(fitter.joint_count());
    fitter.fit(w.data(), j.data(), nullptr);
    return j;
  }
};

Rig& rig() {
  static Rig r;
  return r;
}

CharacterDNA dna(float sex, std::initializer_list<std::pair<const char*, float>> body = {}) {
  CharacterDNA d;
  d.sex = sex;
  d.skin.age = 30.0f;
  for (const auto& [k, v] : body) CharacterDNA::set(d.body, k, v);
  return d;
}

}  // namespace

TEST_CASE("fit: cooked rig matches the spec") {
  Rig& r = rig();
  if (!r.ok) {
    MESSAGE("cooked MakeHuman rig missing: skipped (cook data/cook_makehuman.json)");
    return;
  }
  CHECK(r.rig.joint_count() == 77);
  CHECK(r.rig.socket_count() == 14);
  CHECK(r.rig.facs().count == 52);
  CHECK(r.fitter.missing() == 0);
  CHECK(std::strcmp(r.rig.joint_name(0), "root") == 0);
  CHECK(std::strcmp(r.rig.socket_name(0), "weapon_r") == 0);
  int twist = 0, jiggle = 0;
  for (const asset::RigJoint& j : r.rig.joints()) {
    twist += (j.flags & asset::kRigTwist) != 0;
    jiggle += (j.flags & asset::kRigJiggle) != 0;
  }
  CHECK(twist == 8);
  CHECK(jiggle == 11);
  MESSAGE("rig: " << r.rig.deltas().count << " morph deltas over " << r.rig.joint_count() << " joints and "
                  << r.rig.socket_count() << " sockets");
}

TEST_CASE("fit: joints sit inside the body, mirror left/right and stack in anatomical order") {
  Rig& r = rig();
  if (!r.ok) return;
  for (float sex : {0.0f, 1.0f}) {
    std::vector<Vec3> body;
    const std::vector<Vec3> j = r.fit(dna(sex), &body);
    Vec3 lo{1e9f, 1e9f, 1e9f}, hi{-1e9f, -1e9f, -1e9f};
    for (const Vec3& v : body) {
      lo = math::min(lo, v);
      hi = math::max(hi, v);
    }
    for (uint32_t k = 0; k < j.size(); ++k) {
      const Vec3 p = j[k];
      const bool inside = p.x > lo.x - 0.02f && p.x < hi.x + 0.02f && p.y > lo.y - 0.02f && p.y < hi.y + 0.02f &&
                          p.z > lo.z - 0.02f && p.z < hi.z + 0.02f;
      CHECK_MESSAGE(inside, r.rig.joint_name(k));
    }
    // Mirror: every *_l joint has a *_r twin at -x.
    float worst = 0;
    for (uint32_t k = 0; k < j.size(); ++k) {
      std::string name = r.rig.joint_name(k);
      if (name.size() < 2 || name.substr(name.size() - 2) != "_l") continue;
      const int32_t twin = r.joint((name.substr(0, name.size() - 2) + "_r").c_str());
      REQUIRE(twin >= 0);
      const Vec3 a = j[k], b = j[static_cast<uint32_t>(twin)];
      worst = std::max(worst, math::length(Vec3{a.x + b.x, a.y - b.y, a.z - b.z}));
      CHECK(a.x > 0.0f);  // character's left = +X
    }
    MESSAGE("sex " << sex << ": worst left/right mirror error " << worst * 1000 << " mm");
    CHECK(worst < 0.002f);
    auto y = [&](const char* n) { return j[static_cast<uint32_t>(r.joint(n))].y; };
    CHECK(y("head") > y("neck_01"));
    CHECK(y("neck_01") > y("spine_03"));
    CHECK(y("spine_03") > y("spine_01"));
    CHECK(y("spine_01") > y("pelvis"));
    CHECK(y("pelvis") > y("calf_l"));
    CHECK(y("calf_l") > y("foot_l"));
    CHECK(y("eye_l") > y("jaw"));
    CHECK(j[static_cast<uint32_t>(r.joint("hand_l"))].x > j[static_cast<uint32_t>(r.joint("upperarm_l"))].x);
  }
}

TEST_CASE("fit: height sliders change joint positions, not just mesh scale (M8 done-when)") {
  Rig& r = rig();
  if (!r.ok) return;
  auto leg = [&](const std::vector<Vec3>& j) {
    return math::length(j[static_cast<uint32_t>(r.joint("thigh_l"))] - j[static_cast<uint32_t>(r.joint("calf_l"))]) +
           math::length(j[static_cast<uint32_t>(r.joint("calf_l"))] - j[static_cast<uint32_t>(r.joint("foot_l"))]);
  };
  auto spine = [&](const std::vector<Vec3>& j) {
    return j[static_cast<uint32_t>(r.joint("head"))].y - j[static_cast<uint32_t>(r.joint("pelvis"))].y;
  };
  for (float sex : {0.0f, 1.0f}) {
    const std::vector<Vec3> lo = r.fit(dna(sex, {{"height", -1.0f}}));
    const std::vector<Vec3> mid = r.fit(dna(sex));
    const std::vector<Vec3> hi = r.fit(dna(sex, {{"height", 1.0f}}));
    MESSAGE("sex " << sex << ": leg " << leg(lo) << " / " << leg(mid) << " / " << leg(hi) << " m, pelvis->head "
                   << spine(lo) << " / " << spine(mid) << " / " << spine(hi) << " m");
    CHECK(leg(lo) < leg(mid) - 0.02f);
    CHECK(leg(hi) > leg(mid) + 0.02f);
    CHECK(spine(lo) < spine(mid) - 0.01f);
    CHECK(spine(hi) > spine(mid) + 0.01f);
    // Longer legs without height: leg.length moves the knee/foot joints relative to the pelvis.
    const std::vector<Vec3> long_legs = r.fit(dna(sex, {{"leg.length", 1.0f}}));
    CHECK(leg(long_legs) > leg(mid) + 0.01f);
    const std::vector<Vec3> long_arms = r.fit(dna(sex, {{"arm.length", 1.0f}}));
    auto arm = [&](const std::vector<Vec3>& j) {
      return math::length(j[static_cast<uint32_t>(r.joint("upperarm_l"))] - j[static_cast<uint32_t>(r.joint("hand_l"))]);
    };
    CHECK(arm(long_arms) > arm(mid) + 0.01f);
  }
}

TEST_CASE("fit: fitted skeleton has identity rest rotations and reproduces the joint positions") {
  Rig& r = rig();
  if (!r.ok) return;
  std::vector<float> w(r.ids.size());
  std::vector<Vec3> p(r.body.vertex_count());
  const CharacterDNA d = dna(0.4f, {{"height", 0.6f}, {"fat", 0.3f}});
  r.body.build(d, nullptr, nullptr, p.data(), w.data());
  anim::Skeleton sk;
  std::vector<Vec3> j(r.fitter.joint_count());
  r.fitter.build_skeleton(w.data(), sk, j.data());
  REQUIRE(sk.joint_count() == r.fitter.joint_count());
  std::vector<math::Transform> model(sk.joint_count());
  anim::local_to_model(sk, sk.rest_pose(), model.data());
  float worst = 0;
  for (uint32_t k = 0; k < sk.joint_count(); ++k) {
    worst = std::max(worst, math::length(model[k].translation - j[k]));
    CHECK(sk.rest(k).rotation.w == 1.0f);
  }
  CHECK(worst < 1e-5f);
  // Refitting into the same skeleton object works (clear + rebuild).
  r.fitter.build_skeleton(w.data(), sk);
  CHECK(sk.joint_count() == r.fitter.joint_count());
  // Sockets sit near their joints.
  std::vector<Vec3> s(r.fitter.socket_count());
  r.fitter.fit(w.data(), j.data(), s.data());
  for (uint32_t k = 0; k < r.fitter.socket_count(); ++k)
    CHECK_MESSAGE(math::length(r.fitter.socket_offset(k, j.data(), s.data())) < 0.3f, r.rig.socket_name(k));
}

TEST_CASE("fit: same DNA gives identical joints") {
  Rig& r = rig();
  if (!r.ok) return;
  const CharacterDNA d = dna(0.7f, {{"height", -0.3f}, {"muscle", 0.8f}});
  const std::vector<Vec3> a = r.fit(d), b = r.fit(d);
  CHECK(std::memcmp(a.data(), b.data(), a.size() * sizeof(Vec3)) == 0);
}
