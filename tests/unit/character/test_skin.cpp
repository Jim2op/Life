// Skin weights (M8 rig builder) on the real cooked MakeHuman body, posed with the fitted skeleton.
// Skipped when the cooked files are missing.

#include <doctest/doctest.h>
#include <kiln/anim/skinning.h>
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
using math::Quat;
using math::Transform;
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
    ok = mesh.skinned();
  }
  int32_t joint(const char* n) const { return rig.find_joint(core::StringId(n).value()); }
};

Rig& rig() {
  static Rig r;
  return r;
}

struct Built {
  std::vector<Vec3> rest;  // morphed body at rest
  anim::Skeleton skeleton;
  std::vector<anim::SkinVertex> skin;
};

Built build(const Rig& r, const CharacterDNA& d) {
  Built b;
  std::vector<float> w(r.ids.size());
  b.rest.resize(r.body.vertex_count());
  r.body.build(d, nullptr, nullptr, b.rest.data(), w.data());
  r.fitter.build_skeleton(w.data(), b.skeleton);
  b.skin.resize(b.rest.size());
  const asset::ArrayView<asset::PackedSkin> ps = r.mesh.skin();
  for (uint32_t v = 0; v < b.rest.size(); ++v) {
    b.skin[v].position = b.rest[v];
    b.skin[v].normal = r.mesh.normal(v);
    for (int k = 0; k < 4; ++k) {
      b.skin[v].joints[k] = ps[v].joints[k];
      b.skin[v].weights[k] = static_cast<float>(ps[v].weights[k]) / 255.0f;
    }
  }
  return b;
}

// Model-space pose: rest with extra local rotations on some joints.
std::vector<Transform> pose(const anim::Skeleton& sk, const std::vector<std::pair<int32_t, Quat>>& rots) {
  std::vector<Transform> local(sk.rest_pose(), sk.rest_pose() + sk.joint_count()), model(sk.joint_count());
  for (const auto& [j, q] : rots) local[static_cast<uint32_t>(j)].rotation = q;
  anim::local_to_model(sk, local.data(), model.data());
  return model;
}

std::vector<Vec3> skin_lbs(const Built& b, const std::vector<Transform>& model) {
  std::vector<math::Mat4> m(b.skeleton.joint_count());
  anim::skinning_matrices(b.skeleton, model.data(), m.data());
  std::vector<Vec3> p(b.skin.size()), n(b.skin.size());
  anim::skin_lbs(b.skin.data(), static_cast<uint32_t>(b.skin.size()), m.data(), p.data(), n.data());
  return p;
}

std::vector<Vec3> skin_dqs(const Built& b, const std::vector<Transform>& model) {
  std::vector<math::Mat4> m(b.skeleton.joint_count());
  anim::skinning_matrices(b.skeleton, model.data(), m.data());
  std::vector<anim::DualQuat> dq(m.size());
  for (size_t i = 0; i < m.size(); ++i) dq[i] = anim::dual_quat_from_matrix(m[i]);
  std::vector<Vec3> p(b.skin.size()), n(b.skin.size());
  anim::skin_dqs(b.skin.data(), static_cast<uint32_t>(b.skin.size()), dq.data(), p.data(), n.data());
  return p;
}

int new_folds(const Rig& r, const std::vector<Vec3>& rest, const std::vector<Vec3>& posed) {
  std::vector<uint8_t> a(r.body.triangle_count()), b(r.body.triangle_count());
  r.body.folded(rest.data(), a.data());
  r.body.folded(posed.data(), b.data());
  int n = 0;
  for (size_t t = 0; t < a.size(); ++t) n += b[t] && !a[t];
  return n;
}

CharacterDNA dna(float sex) {
  CharacterDNA d;
  d.sex = sex;
  d.skin.age = 30.0f;
  return d;
}

}  // namespace

TEST_CASE("skin: every vertex is weighted to valid joints, weights sum to one") {
  Rig& r = rig();
  if (!r.ok) {
    MESSAGE("cooked skinned MakeHuman body missing: skipped (cook data/cook_makehuman.json)");
    return;
  }
  std::vector<uint32_t> per_joint(r.rig.joint_count(), 0);
  const asset::ArrayView<asset::PackedSkin> ps = r.mesh.skin();
  REQUIRE(ps.count == r.mesh.vertex_count());
  for (const asset::PackedSkin& s : ps) {
    uint32_t sum = 0;
    for (int k = 0; k < 4; ++k) {
      CHECK(s.joints[k] < r.rig.joint_count());
      sum += s.weights[k];
      if (s.weights[k] > 25) ++per_joint[s.joints[k]];
    }
    CHECK(sum == 255);
  }
  // Every bone that should move skin has some: main bones, twist bones, jiggle bones, jaw.
  std::string unweighted;
  for (uint32_t j = 0; j < r.rig.joint_count(); ++j) {
    const std::string n = r.rig.joint_name(j);
    const bool needs = n != "root" && n.rfind("eye_", 0) != 0 && n != "tongue_01";  // eyes/tongue are separate meshes
    if (needs && per_joint[j] == 0) unweighted += " " + n;
  }
  CHECK_MESSAGE(unweighted.empty(), "joints with no skin:" << unweighted);
  MESSAGE("vertices on twist upperarm_l: " << per_joint[static_cast<uint32_t>(r.joint("upperarm_twist_01_l"))]
                                           << ", breast_l: " << per_joint[static_cast<uint32_t>(r.joint("breast_l"))]
                                           << ", jaw: " << per_joint[static_cast<uint32_t>(r.joint("jaw"))]);
}

TEST_CASE("skin: rest pose reproduces the shaped body exactly (any DNA)") {
  Rig& r = rig();
  if (!r.ok) return;
  for (float sex : {0.0f, 1.0f}) {
    CharacterDNA d = dna(sex);
    CharacterDNA::set(d.body, "height", 0.7f);
    CharacterDNA::set(d.body, "arm.length", -0.5f);
    const Built b = build(r, d);
    const std::vector<Transform> model = pose(b.skeleton, {});
    const std::vector<Vec3> p = skin_lbs(b, model);
    float worst = 0;
    for (size_t v = 0; v < p.size(); ++v) worst = std::max(worst, math::length(p[v] - b.rest[v]));
    CHECK(worst < 1e-5f);
  }
}

TEST_CASE("skin: posed arms and legs follow their bones without tearing") {
  Rig& r = rig();
  if (!r.ok) return;
  for (float sex : {0.0f, 1.0f}) {
    const Built b = build(r, dna(sex));
    const int32_t ua = r.joint("upperarm_l"), la = r.joint("lowerarm_l"), hand = r.joint("hand_l");
    const int32_t th = r.joint("thigh_r"), ca = r.joint("calf_r"), jaw = r.joint("jaw"), head = r.joint("neck_01");
    // Arm forward 50 deg, elbow bent 90 deg, knee bent 60 deg, hip flexed 40 deg, jaw open 15 deg,
    // head turned 30 deg: typical creator preview poses.
    const std::vector<Transform> model =
        pose(b.skeleton, {{ua, Quat::from_axis_angle(Vec3::unit_x(), math::radians(-50.0f))},
                          {la, Quat::from_axis_angle(Vec3::unit_y(), math::radians(-90.0f))},
                          {th, Quat::from_axis_angle(Vec3::unit_x(), math::radians(-40.0f))},
                          {ca, Quat::from_axis_angle(Vec3::unit_x(), math::radians(60.0f))},
                          {jaw, Quat::from_axis_angle(Vec3::unit_x(), math::radians(15.0f))},
                          {head, Quat::from_axis_angle(Vec3::unit_y(), math::radians(30.0f))}});
    const std::vector<Vec3> lbs = skin_lbs(b, model), dqs = skin_dqs(b, model);
    // Hand vertices (weight > 0.95 on hand_l) move rigidly with the hand joint.
    const asset::ArrayView<asset::PackedSkin> ps = r.mesh.skin();
    std::vector<Transform> rest_model(b.skeleton.joint_count());
    anim::local_to_model(b.skeleton, b.skeleton.rest_pose(), rest_model.data());
    float worst_rigid = 0;
    int hand_verts = 0;
    for (uint32_t v = 0; v < ps.count; ++v) {
      if (ps[v].joints[0] != hand || ps[v].weights[0] < 243) continue;
      ++hand_verts;
      const float d_rest = math::length(b.rest[v] - rest_model[static_cast<uint32_t>(hand)].translation);
      const float d_pose = math::length(lbs[v] - model[static_cast<uint32_t>(hand)].translation);
      worst_rigid = std::max(worst_rigid, std::fabs(d_rest - d_pose));
    }
    bool finite = true;
    for (const Vec3& p : lbs) finite = finite && std::isfinite(p.x) && std::isfinite(p.y) && std::isfinite(p.z);
    const int folds_lbs = new_folds(r, b.rest, lbs), folds_dqs = new_folds(r, b.rest, dqs);
    MESSAGE("sex " << sex << ": " << hand_verts << " rigid hand vertices, worst distance change " << worst_rigid * 1000
                   << " mm; new folds LBS " << folds_lbs << ", DQS " << folds_dqs);
    CHECK(finite);
    CHECK(hand_verts > 50);  // 86 on the base mesh: the rest of the hand blends into the fingers
    CHECK(worst_rigid < 0.002f);
    CHECK(folds_dqs <= 40);  // a few thin creases at the bent elbow/knee are expected until correctives
  }
}
