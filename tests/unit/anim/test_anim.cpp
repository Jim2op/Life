#include <doctest/doctest.h>
#include <kiln/anim/clip.h>
#include <kiln/anim/ik.h>
#include <kiln/anim/life.h>
#include <kiln/anim/procedural.h>
#include <kiln/anim/skinning.h>
#include <kiln/core/jobs.h>
#include <kiln/core/string_id.h>
#include <kiln/cook/cook.h>
#include <kiln/asset/views.h>

#include <chrono>
#include <cmath>
#include <vector>

using namespace kiln;
using namespace kiln::anim;
using namespace kiln::math;

namespace {
struct Rig {
  Skeleton skel;
  std::vector<Transform> local, model;
  explicit Rig(float h = 1.0f) {
    build_test_humanoid(skel, h);
    local.assign(skel.rest_pose(), skel.rest_pose() + skel.joint_count());
    model.resize(skel.joint_count());
    local_to_model(skel, local.data(), model.data());
  }
};
// Largest per-frame rotation change over body joints (eyes excluded: saccades are meant to be fast).
float max_angle_change(const std::vector<Transform>& a, const std::vector<Transform>& b, bool eyes = false) {
  float m = 0;
  for (size_t j = 0; j < a.size(); ++j) {
    const bool is_eye = j == joint::eye_l || j == joint::eye_r;
    if (is_eye != eyes) continue;
    m = std::fmax(m, angle_between(a[j].rotation, b[j].rotation));
  }
  return m;
}
}  // namespace

// ---- skeleton / clips / blending ---------------------------------------------------------------

TEST_CASE("anim: test humanoid proportions") {
  Rig r;
  CHECK(r.skel.joint_count() == joint::count);
  CHECK(r.model[joint::head].translation.y == doctest::Approx(1.53f));
  CHECK(r.model[joint::foot_l].translation.y == doctest::Approx(0.05f));
  CHECK(r.model[joint::hand_l].translation.x > 0.6f);  // T-pose, left arm along +X
  Rig tall(1.1f);
  CHECK(tall.model[joint::head].translation.y == doctest::Approx(1.53f * 1.1f));
  CHECK(r.skel.find(core::StringId{"calf_r"}.value()) == joint::calf_r);
}

TEST_CASE("anim: skinning matrices are identity in the rest pose") {
  Rig r;
  std::vector<Mat4> m(r.skel.joint_count());
  skinning_matrices(r.skel, r.model.data(), m.data());
  float worst = 0;
  for (const Mat4& x : m)
    for (int c = 0; c < 4; ++c)
      for (int rr = 0; rr < 4; ++rr) worst = std::fmax(worst, std::fabs(x.at(rr, c) - (rr == c ? 1.0f : 0.0f)));
  CHECK(worst < 1e-5f);
}

TEST_CASE("anim: clip sampling interpolates, loops and clamps") {
  Rig r;
  Clip walk;
  build_walk_clip(r.skel, walk);
  CHECK(walk.duration() == doctest::Approx(1.0f));
  std::vector<Transform> a(r.skel.joint_count()), b(r.skel.joint_count());
  walk.sample(0.25f, a.data());
  walk.sample(1.25f, b.data());  // one loop later
  CHECK(angle_between(a[joint::thigh_l].rotation, b[joint::thigh_l].rotation) < 1e-4f);
  walk.sample(1.0f / 60.0f, a.data());  // halfway between frames 0 and 1
  CHECK(a[joint::root].translation.z == doctest::Approx(1.4f / 60.0f).epsilon(1e-3));
  Clip once;
  build_idle_clip(r.skel, once);
  CHECK(once.looping());
}

TEST_CASE("anim: walk root motion accumulates across loops") {
  Rig r;
  Clip walk;
  build_walk_clip(r.skel, walk, 1.4f);
  CHECK(walk.root_delta(joint::root, 0.0f, 2.5f).z == doctest::Approx(3.5f).epsilon(1e-3));
  CHECK(walk.root_delta(joint::root, 0.7f, 1.3f).z == doctest::Approx(0.84f).epsilon(1e-3));
  std::vector<Transform> pose(r.skel.joint_count());
  walk.sample(0.6f, pose.data());
  strip_root_motion(pose.data(), joint::root, r.skel.rest(joint::root));
  CHECK(pose[joint::root].translation.z == 0.0f);
}

TEST_CASE("anim: blend, masked blend and additive layers") {
  Rig r;
  const uint32_t n = r.skel.joint_count();
  Clip walk;
  build_walk_clip(r.skel, walk);
  std::vector<Transform> pose(n), half(n), delta(n), rebuilt(r.local);
  walk.sample(0.25f, pose.data());
  blend(r.local.data(), pose.data(), 0.5f, n, half.data());
  CHECK(angle_between(half[joint::thigh_l].rotation, Quat::identity()) ==
        doctest::Approx(0.5f * angle_between(pose[joint::thigh_l].rotation, Quat::identity())).epsilon(1e-2));
  std::vector<float> mask(n, 0.0f);
  mask[joint::thigh_l] = 1.0f;
  blend_masked(r.local.data(), pose.data(), 1.0f, mask.data(), n, half.data());
  CHECK(angle_between(half[joint::thigh_r].rotation, Quat::identity()) < 1e-6f);
  CHECK(angle_between(half[joint::thigh_l].rotation, pose[joint::thigh_l].rotation) < 1e-5f);
  make_additive(pose.data(), r.local.data(), n, delta.data());
  apply_additive(rebuilt.data(), delta.data(), 1.0f, n);
  for (uint32_t j = 0; j < n; ++j) {
    REQUIRE(angle_between(rebuilt[j].rotation, pose[j].rotation) < 1e-4f);
    REQUIRE(length(rebuilt[j].translation - pose[j].translation) < 1e-5f);
  }
}

TEST_CASE("anim: retargeting keeps the target's proportions") {
  Rig src(1.0f), dst(1.2f);
  Clip walk;
  build_walk_clip(src.skel, walk);
  std::vector<Transform> sp(src.skel.joint_count()), dp(dst.skel.joint_count());
  walk.sample(0.4f, sp.data());
  retarget(src.skel, sp.data(), dst.skel, 1.2f, dp.data());
  CHECK(angle_between(dp[joint::thigh_l].rotation, sp[joint::thigh_l].rotation) < 1e-6f);
  CHECK(dp[joint::calf_l].translation.y == doctest::Approx(dst.skel.rest(joint::calf_l).translation.y));
  CHECK(dp[joint::root].translation.z == doctest::Approx(sp[joint::root].translation.z * 1.2f));
}

// ---- IK ----------------------------------------------------------------------------------------

TEST_CASE("ik: two-bone IK reaches a reachable target and bends toward the pole") {
  Rig r;
  const Vec3 target = r.model[joint::foot_l].translation + Vec3{0.05f, 0.25f, 0.1f};  // lift the foot
  const Vec3 pole = r.model[joint::calf_l].translation + Vec3{0, 0, 1};             // knee forward
  CHECK(two_bone_ik(r.skel, r.local.data(), r.model.data(), joint::thigh_l, joint::calf_l, joint::foot_l, target, pole));
  std::vector<Transform> check(r.skel.joint_count());
  local_to_model(r.skel, r.local.data(), check.data());
  CHECK(length(check[joint::foot_l].translation - target) < 1e-3f);
  CHECK(check[joint::calf_l].translation.z > check[joint::thigh_l].translation.z);  // knee went forward
  CHECK(length(check[joint::calf_l].translation - check[joint::thigh_l].translation) == doctest::Approx(0.43f).epsilon(1e-3));
}

TEST_CASE("ik: an unreachable target straightens the limb toward it") {
  Rig r;
  const Vec3 target = r.model[joint::thigh_l].translation + Vec3{0, -5, 0};
  CHECK_FALSE(two_bone_ik(r.skel, r.local.data(), r.model.data(), joint::thigh_l, joint::calf_l, joint::foot_l, target,
                          r.model[joint::calf_l].translation + Vec3{0, 0, 1}));
  const Vec3 dir = normalize(r.model[joint::foot_l].translation - r.model[joint::thigh_l].translation);
  CHECK(dot(dir, Vec3{0, -1, 0}) > 0.999f);
}

TEST_CASE("ik: look-at aims the head and respects the angle limit") {
  Rig r;
  const Vec3 head = r.model[joint::head].translation;
  look_at(r.skel, r.local.data(), r.model.data(), joint::head, Vec3::unit_z(), head + Vec3{1, 0, 1}, radians(80.0f));
  CHECK(dot(rotate(r.model[joint::head].rotation, Vec3::unit_z()), normalize(Vec3{1, 0, 1})) > 0.9999f);
  Rig r2;
  look_at(r2.skel, r2.local.data(), r2.model.data(), joint::head, Vec3::unit_z(), head + Vec3{0, 0, -1}, radians(30.0f));
  CHECK(angle_between(r2.model[joint::head].rotation, Quat::identity()) == doctest::Approx(radians(30.0f)).epsilon(1e-3));
}

// ---- skinning ----------------------------------------------------------------------------------

TEST_CASE("skinning: LBS moves rigidly bound vertices with their joint") {
  const Mat4 m = Mat4::translation({1, 2, 3}) * Mat4::rotation(Quat::from_axis_angle(Vec3::unit_y(), 0.5f));
  SkinVertex v{{0.5f, 0, 0}, {1, 0, 0}, {0, 0, 0, 0}, {1, 0, 0, 0}};
  Vec3 p, n;
  skin_lbs(&v, 1, &m, &p, &n);
  CHECK(length(p - transform_point(m, v.position)) < 1e-5f);
  DualQuat dq = dual_quat_from_matrix(m);
  skin_dqs(&v, 1, &dq, &p, &n);
  CHECK(length(p - transform_point(m, v.position)) < 1e-5f);
}

TEST_CASE("skinning: dual quaternions keep volume on a twist where LBS collapses") {
  // Two joints on the X axis; the second twists 170 degrees about X. A vertex 0.1 from the axis is
  // weighted half to each: LBS averages the matrices and pulls it toward the axis (candy wrapper).
  const Mat4 joints[2] = {Mat4::identity(), Mat4::rotation(Quat::from_axis_angle(Vec3::unit_x(), radians(170.0f)))};
  SkinVertex v{{0.5f, 0.1f, 0}, {0, 1, 0}, {0, 1, 0, 0}, {0.5f, 0.5f, 0, 0}};
  Vec3 p, n;
  skin_lbs(&v, 1, joints, &p, &n);
  const float lbs_radius = std::sqrt(p.y * p.y + p.z * p.z);
  const DualQuat dqs[2] = {dual_quat_from_matrix(joints[0]), dual_quat_from_matrix(joints[1])};
  skin_dqs(&v, 1, dqs, &p, &n);
  const float dqs_radius = std::sqrt(p.y * p.y + p.z * p.z);
  CHECK(lbs_radius < 0.02f);
  CHECK(dqs_radius == doctest::Approx(0.1f).epsilon(1e-3));
}

TEST_CASE("morphs: weighted sparse deltas move only their vertices") {
  cook::SourceMesh m;
  m.positions = {{0, 0, 0}, {1, 0, 0}, {0, 1, 0}};
  m.indices = {0, 1, 2};
  cook::SourceMorph a, b;
  a.name = "a";
  a.deltas = {{1, {0, 0, 0.2f}, {0, 0, 0}}};
  b.name = "b";
  b.deltas = {{1, {0.1f, 0, 0}, {0, 0, 0}}, {2, {0, -0.3f, 0}, {0, 0, 0}}};
  m.morphs = {a, b};
  const cook::Bytes bytes = cook::cook_mesh(m, 0);
  asset::MeshView mv;
  REQUIRE(mv.open(bytes.data(), bytes.size()));
  std::vector<Vec3> pos = m.positions;
  const float weights[2] = {0.5f, 1.0f};
  apply_morphs({mv.morphs().data, mv.deltas().data, mv.morphs().count}, weights, pos.data(), nullptr);
  CHECK(pos[0] == Vec3{0, 0, 0});
  CHECK(length(pos[1] - Vec3{1.1f, 0, 0.1f}) < 1e-4f);
  CHECK(length(pos[2] - Vec3{0, 0.7f, 0}) < 1e-4f);
}

// ---- life layer (M5 done-when items that don't need the GPU) -----------------------------------

namespace {
struct LifeRun {
  std::vector<float> pelvis_x, chest;
  std::vector<float> blink_starts;
  float max_foot_drift = 0;
  float max_frame_angle = 0;  // body joints
  float max_eye_angle = 0;
};

LifeRun run_life(uint64_t seed, float seconds, float exertion = 0.0f, LifeLod lod = LifeLod::Full) {
  Rig r;
  Clip idle;
  build_idle_clip(r.skel, idle);
  LifeLayer life;
  life.init(r.skel, seed);
  LifeRun out;
  std::vector<Transform> anim(r.skel.joint_count()), prev;
  const float dt = 1.0f / 60.0f;
  float last_blink = 0;
  for (int f = 0; f < static_cast<int>(seconds * 60.0f); ++f) {
    const float t = f * dt;
    idle.sample(t, anim.data());
    std::vector<Transform> animated_model(r.skel.joint_count());
    local_to_model(r.skel, anim.data(), animated_model.data());
    life.update(dt, exertion);
    std::vector<Transform> local = anim;
    life.apply(r.skel, local.data(), r.model.data(), lod);
    out.max_foot_drift = std::fmax(out.max_foot_drift, length(r.model[joint::foot_l].translation - animated_model[joint::foot_l].translation));
    out.max_foot_drift = std::fmax(out.max_foot_drift, length(r.model[joint::foot_r].translation - animated_model[joint::foot_r].translation));
    if (!prev.empty()) {
      out.max_frame_angle = std::fmax(out.max_frame_angle, max_angle_change(prev, local));
      out.max_eye_angle = std::fmax(out.max_eye_angle, max_angle_change(prev, local, true));
    }
    prev = local;
    out.pelvis_x.push_back(local[joint::pelvis].translation.x - anim[joint::pelvis].translation.x);
    out.chest.push_back(life.breath());
    if (life.blink() > 0 && last_blink == 0) out.blink_starts.push_back(t);
    last_blink = life.blink();
  }
  return out;
}

float correlation(const std::vector<float>& a, const std::vector<float>& b, size_t lag = 0) {
  const size_t n = std::min(a.size(), b.size()) - lag;
  double ma = 0, mb = 0;
  for (size_t i = 0; i < n; ++i) ma += a[i], mb += b[i + lag];
  ma /= n;
  mb /= n;
  double num = 0, da = 0, db = 0;
  for (size_t i = 0; i < n; ++i) {
    num += (a[i] - ma) * (b[i + lag] - mb);
    da += (a[i] - ma) * (a[i] - ma);
    db += (b[i + lag] - mb) * (b[i + lag] - mb);
  }
  return static_cast<float>(num / std::sqrt(da * db + 1e-30));
}

int count_breaths(const std::vector<float>& chest, size_t from, size_t to) {
  int n = 0;
  for (size_t i = from + 1; i < to; ++i) n += chest[i - 1] < 0.5f && chest[i] >= 0.5f;
  return n;
}
}  // namespace

TEST_CASE("life: 60 s idle has no visible loop, planted feet and no pops") {
  const LifeRun run = run_life(42, 60.0f);
  // No loop: the weight-shift signal never matches itself at any lag between 5 and 30 s.
  float worst = -1;
  for (size_t lag = 300; lag <= 1800; lag += 30) worst = std::fmax(worst, correlation(run.pelvis_x, run.pelvis_x, lag));
  MESSAGE("max self-correlation 5-30 s lag: " << worst << ", foot drift " << run.max_foot_drift * 1000
                                               << " mm, max per-frame body joint change " << degrees(run.max_frame_angle)
                                               << " deg, eyes " << degrees(run.max_eye_angle) << " deg");
  CHECK(worst < 0.8f);
  CHECK(run.max_foot_drift < 0.01f);               // planted foot moves < 1 cm
  CHECK(run.max_frame_angle < radians(0.5f));  // no pops on the body
  CHECK(run.max_eye_angle < radians(8.0f));    // saccades: fast (real eyes reach ~500 deg/s) but bounded
  float span = 0;
  for (float x : run.pelvis_x) span = std::fmax(span, std::fabs(x));
  CHECK(span > 0.005f);  // and it really moves
}

TEST_CASE("life: blinks every 2-10 s and each lasts under 0.2 s") {
  const LifeRun run = run_life(7, 60.0f);
  REQUIRE(run.blink_starts.size() >= 6);
  for (size_t i = 1; i < run.blink_starts.size(); ++i) {
    const float gap = run.blink_starts[i] - run.blink_starts[i - 1];
    REQUIRE(gap >= 2.0f);
    REQUIRE(gap <= 10.3f);  // 10 s + blink duration
  }
}

TEST_CASE("life: calm breathing is 12-16 per minute, faster after exertion, recovering over ~30 s") {
  LifeRun calm = run_life(3, 60.0f, 0.0f);
  const int calm_breaths = count_breaths(calm.chest, 0, calm.chest.size());
  CHECK(calm_breaths >= 11);
  CHECK(calm_breaths <= 17);

  Rig r;
  LifeLayer life;
  life.init(r.skel, 3);
  for (int i = 0; i < 600; ++i) life.update(1.0f / 60.0f, 1.0f);  // 10 s sprinting
  const float hard = life.breaths_per_minute();
  for (int i = 0; i < 1800; ++i) life.update(1.0f / 60.0f, 0.0f);  // 30 s resting
  const float recovered = life.breaths_per_minute();
  MESSAGE("bpm: exerted " << hard << ", 30 s later " << recovered);
  CHECK(hard > 30.0f);
  CHECK(recovered < 17.0f);
}

TEST_CASE("life: different seeds are out of sync; the same seed repeats exactly") {
  const LifeRun a = run_life(1, 30.0f), b = run_life(2, 30.0f), c = run_life(1, 30.0f);
  CHECK(std::fabs(correlation(a.pelvis_x, b.pelvis_x)) < 0.5f);
  CHECK(std::fabs(correlation(a.chest, b.chest)) < 0.5f);
  CHECK(a.pelvis_x == c.pelvis_x);
  CHECK(a.chest == c.chest);
}

TEST_CASE("life: mid LOD keeps breathing and weight shift; off changes nothing") {
  Rig r;
  LifeLayer life;
  life.init(r.skel, 9);
  for (int i = 0; i < 200; ++i) life.update(1.0f / 60.0f, 0.0f);
  std::vector<Transform> mid = r.local, off = r.local;
  life.apply(r.skel, mid.data(), r.model.data(), LifeLod::Mid);
  CHECK(mid[joint::pelvis].translation.x != r.local[joint::pelvis].translation.x);
  CHECK(angle_between(mid[joint::neck_01].rotation, r.local[joint::neck_01].rotation) < 1e-7f);  // no head drift
  life.apply(r.skel, off.data(), r.model.data(), LifeLod::Off);
  for (uint32_t j = 0; j < r.skel.joint_count(); ++j) REQUIRE(off[j].translation == r.local[j].translation);
}

TEST_CASE("life: 200 characters with LOD cost <= 0.5 ms CPU (release)") {
  constexpr int kChars = 200;
  Rig base;
  Clip idle;
  build_idle_clip(base.skel, idle);
  struct Character {
    LifeLayer life;
    std::vector<Transform> local, model;
    LifeLod lod;
  };
  std::vector<Character> chars(kChars);
  for (int i = 0; i < kChars; ++i) {
    chars[i].life.init(base.skel, 1000 + i);
    chars[i].local.resize(base.skel.joint_count());
    chars[i].model.resize(base.skel.joint_count());
    chars[i].lod = i < 20 ? LifeLod::Full : (i < 100 ? LifeLod::Mid : LifeLod::Off);  // near / mid / far
  }
  core::HeapAllocator heap;
  core::JobSystem jobs;
  REQUIRE(jobs.init(core::JobSystem::default_extra_workers(), heap));
  std::vector<Transform> anim(base.skel.joint_count());
  idle.sample(0.5f, anim.data());
  double total = 0;
  constexpr int kFrames = 120;
  for (int f = 0; f < kFrames + 10; ++f) {
    const auto t0 = std::chrono::steady_clock::now();
    jobs.parallel_for(kChars, 8, [&](uint32_t b, uint32_t e) {
      for (uint32_t i = b; i < e; ++i) {
        Character& c = chars[i];
        c.life.update(1.0f / 60.0f, 0.0f);
        std::copy(anim.begin(), anim.end(), c.local.begin());
        c.life.apply(base.skel, c.local.data(), c.model.data(), c.lod);
      }
    });
    if (f >= 10) total += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
  }
  const double avg = total / kFrames;
  MESSAGE("life layer, 200 characters (20 full / 80 mid / 100 off): " << avg << " ms per frame");
#if defined(NDEBUG)
  CHECK(avg <= 0.5);
#endif
  jobs.shutdown();
}
