#include <doctest/doctest.h>
#include <kiln/anim/procedural.h>
#include <kiln/character/jiggle.h>
#include <kiln/core/jobs.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <string>
#include <vector>

using namespace kiln;
using namespace kiln::math;
using namespace kiln::character;
namespace J = kiln::anim::joint;

namespace {

struct BodyPreset {
  const char* name;
  float height;
  JiggleBody body;
};
const BodyPreset kBodies[] = {
    {"default", 1.0f, {0.2f, 0.5f, 0.5f, 0.5f, 0.3f, 30.0f, 1.0f}},
    {"tallest", 1.15f, {0.25f, 0.5f, 0.5f, 0.5f, 0.3f, 30.0f, 1.15f}},
    {"shortest", 0.85f, {0.2f, 0.5f, 0.4f, 0.4f, 0.3f, 30.0f, 0.85f}},
    {"heaviest", 1.0f, {0.85f, 0.3f, 0.8f, 0.8f, 0.8f, 45.0f, 1.0f}},
    {"slimmest", 1.0f, {0.03f, 0.6f, 0.15f, 0.2f, 0.05f, 25.0f, 1.0f}},
};

enum class Motion { Walk, Run, Drop };

struct Track {
  float early_peak[11] = {};  // first 10 s
  float late_peak[11] = {};   // last 10 s
  float peak[11] = {};
  float limit[11] = {};
  bool within_limits = true;
};

// Drives one character through `seconds` of motion at 60 fps and records region offsets.
Track run(const BodyPreset& p, Motion m, float seconds, JiggleSupport support = {}) {
  anim::Skeleton skel;
  anim::build_test_humanoid(skel, p.height);
  anim::Clip clip;
  if (m == Motion::Drop) anim::build_idle_clip(skel, clip);
  else anim::build_walk_clip(skel, clip, m == Motion::Run ? 3.5f : 1.4f);
  const uint32_t n = skel.joint_count();
  std::vector<Transform> local(n), model(n);
  clip.sample(0, local.data());
  anim::local_to_model(skel, local.data(), model.data());
  JiggleSystem js;
  const JiggleHandle h = js.add(skel, p.body, support, model.data());
  Track t;
  for (int r = 0; r < 11; ++r) t.limit[r] = js.limit(h, static_cast<JiggleRegion>(r));
  float y = 1.0f, vy = 0;  // drop: falls 1 m, then lands hard
  const int frames = static_cast<int>(seconds * 60.0f);
  for (int f = 0; f < frames; ++f) {
    const float time = f / 60.0f;
    clip.sample(m == Motion::Run ? time * 1.6f : time, local.data());
    anim::strip_root_motion(local.data(), J::root, skel.rest(J::root));  // the entity carries root motion, not the bones
    if (m == Motion::Drop) {
      if (y > 0) {
        vy -= 9.81f / 60.0f;
        y = std::max(0.0f, y + vy / 60.0f);
      }
      local[J::root].translation.y += y;
    }
    anim::local_to_model(skel, local.data(), model.data());
    js.set_pose(h, model.data());
    js.update(1.0f / 60.0f);
    for (int r = 0; r < 11; ++r) {
      const float o = length(js.offset(h, static_cast<JiggleRegion>(r)));
      t.peak[r] = std::max(t.peak[r], o);
      if (time < 10.0f) t.early_peak[r] = std::max(t.early_peak[r], o);
      if (time >= seconds - 10.0f) t.late_peak[r] = std::max(t.late_peak[r], o);
      t.within_limits = t.within_limits && o <= t.limit[r] + 1e-5f;
    }
  }
  return t;
}

constexpr int kChest = static_cast<int>(JiggleRegion::ChestL);
constexpr int kBelly = static_cast<int>(JiggleRegion::Belly);
constexpr int kGlute = static_cast<int>(JiggleRegion::GluteL);

}  // namespace

TEST_CASE("M7b: walk, run and drop give visible, bounded, non-growing jiggle on every preset") {
  for (const BodyPreset& p : kBodies) {
    for (Motion m : {Motion::Walk, Motion::Run, Motion::Drop}) {
      const Track t = run(p, m, m == Motion::Drop ? 5.0f : 60.0f);
      const char* motion = m == Motion::Walk ? "walk" : m == Motion::Run ? "run" : "drop";
      MESSAGE(std::string(p.name) << " " << std::string(motion) << ": chest peak " << t.peak[kChest] * 1000 << " mm (limit "
                                  << t.limit[kChest] * 1000 << "), belly " << t.peak[kBelly] * 1000 << " mm, glute "
                                  << t.peak[kGlute] * 1000 << " mm");
      CHECK(t.within_limits);
      CHECK(t.peak[kBelly] > 0.0015f);  // visible
      if (m != Motion::Drop) {
        for (int r = 0; r < 11; ++r) CHECK(t.late_peak[r] <= t.early_peak[r] * 1.15f + 1e-4f);  // never grows
      }
    }
  }
}

TEST_CASE("M7b: the heaviest body moves noticeably more than the slimmest") {
  const Track heavy = run(kBodies[3], Motion::Drop, 3.0f), slim = run(kBodies[4], Motion::Drop, 3.0f);
  MESSAGE("drop: belly heaviest " << heavy.peak[kBelly] * 1000 << " mm vs slimmest " << slim.peak[kBelly] * 1000
                                  << " mm; chest " << heavy.peak[kChest] * 1000 << " vs " << slim.peak[kChest] * 1000);
  CHECK(heavy.peak[kBelly] > slim.peak[kBelly] * 2.0f);
  CHECK(heavy.peak[kChest] > slim.peak[kChest] * 1.5f);
}

TEST_CASE("M7b: a sports top damps chest motion") {
  JiggleSupport top;
  top.region[kChest] = top.region[kChest + 1] = 1.0f;
  const Track bare = run(kBodies[3], Motion::Run, 10.0f), supported = run(kBodies[3], Motion::Run, 10.0f, top);
  MESSAGE("run chest peak: no support " << bare.peak[kChest] * 1000 << " mm, sports top " << supported.peak[kChest] * 1000 << " mm");
  CHECK(supported.peak[kChest] < bare.peak[kChest] * 0.6f);
}

TEST_CASE("M7b: LOD mid is vertical-only; off fades out without a pop") {
  anim::Skeleton skel;
  anim::build_test_humanoid(skel);
  anim::Clip walk;
  anim::build_walk_clip(skel, walk);
  std::vector<Transform> local(skel.joint_count()), model(skel.joint_count());
  walk.sample(0, local.data());
  anim::local_to_model(skel, local.data(), model.data());
  JiggleSystem js;
  const JiggleHandle h = js.add(skel, kBodies[3].body, {}, model.data());
  auto frame = [&](int f) {
    walk.sample(f / 60.0f, local.data());
    anim::strip_root_motion(local.data(), J::root, skel.rest(J::root));
    anim::local_to_model(skel, local.data(), model.data());
    js.set_pose(h, model.data());
    js.update(1.0f / 60.0f);
  };
  for (int f = 0; f < 120; ++f) frame(f);
  js.set_lod(h, JiggleLod::Mid);
  for (int f = 120; f < 240; ++f) frame(f);
  const Vec3 mid = js.offset(h, JiggleRegion::Belly);
  CHECK(std::fabs(mid.x) < 1e-3f);
  CHECK(std::fabs(mid.z) < 1e-3f);
  js.set_lod(h, JiggleLod::Off);
  float prev = length(js.offset(h, JiggleRegion::Belly)), worst_jump = 0;
  for (int f = 240; f < 330; ++f) {  // 1.5 s: the fade has a ~0.2 s time constant
    frame(f);
    const float o = length(js.offset(h, JiggleRegion::Belly));
    worst_jump = std::max(worst_jump, std::fabs(o - prev));
    prev = o;
  }
  CHECK(prev < 1e-4f);
  CHECK(worst_jump < 0.002f);
}

TEST_CASE("M7b: same inputs give bit-identical offsets") {
  const Track a = run(kBodies[0], Motion::Run, 5.0f), b = run(kBodies[0], Motion::Run, 5.0f);
  CHECK(std::memcmp(a.peak, b.peak, sizeof(a.peak)) == 0);
}

TEST_CASE("M7b: 200 characters with jiggle LOD cost <= 0.3 ms CPU (release)") {
  anim::Skeleton skel;
  anim::build_test_humanoid(skel);
  anim::Clip walk;
  anim::build_walk_clip(skel, walk);
  const uint32_t n = skel.joint_count();
  std::vector<Transform> local(n), model(n);
  walk.sample(0, local.data());
  anim::local_to_model(skel, local.data(), model.data());
  JiggleSystem js;
  for (int i = 0; i < 200; ++i) {
    const JiggleHandle h = js.add(skel, kBodies[i % 5].body, {}, model.data());
    js.set_lod(h, i < 20 ? JiggleLod::Full : (i < 100 ? JiggleLod::Mid : JiggleLod::Off));
  }
  double total = 0;
  for (int f = 0; f < 130; ++f) {
    walk.sample(f / 60.0f, local.data());
    anim::local_to_model(skel, local.data(), model.data());
    const auto t0 = std::chrono::steady_clock::now();
    for (uint32_t c = 0; c < 200; ++c) js.set_pose(c, model.data());
    js.update(1.0f / 60.0f);
    if (f >= 10) total += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
  }
  const double avg = total / 120;
  MESSAGE("jiggle, 200 characters (20 full / 80 mid / 100 off, 11 regions each): " << avg << " ms per frame");
#if defined(NDEBUG)
  CHECK(avg <= 0.3);
#endif
}
