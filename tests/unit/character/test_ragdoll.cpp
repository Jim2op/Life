#include <doctest/doctest.h>
#include <kiln/anim/procedural.h>
#include <kiln/character/ragdoll.h>
#include <kiln/character/verlet.h>
#include <kiln/core/hash.h>
#include <kiln/core/jobs.h>

#include <algorithm>
#include <string>
#include <chrono>
#include <cmath>
#include <vector>

using namespace kiln;
using namespace kiln::math;
using namespace kiln::character;
namespace J = kiln::anim::joint;

namespace {

struct Preset {
  const char* name;
  float height;     // height scale (1 = 1.75 m)
  float mass;       // kg
  float thickness;  // radius scale
};
const Preset kPresets[] = {
    {"default", 1.0f, 75.0f, 1.0f},  {"tallest", 1.15f, 95.0f, 1.05f}, {"shortest", 0.85f, 50.0f, 0.9f},
    {"heaviest", 1.0f, 130.0f, 1.35f}, {"slimmest", 1.0f, 50.0f, 0.75f},
};

struct Scene {
  physics::PhysicsWorld world;
  anim::Skeleton skel;
  RagdollProxy proxy;
  Ragdoll ragdoll;
  std::vector<Transform> idle_local, idle_model;
  explicit Scene(const Preset& p) {
    physics::BodyDesc g;
    g.motion = physics::MotionType::Static;
    g.shape.type = physics::ShapeType::Box;
    g.shape.half_extents = {20, 0.5f, 20};
    g.position = {0, -0.5f, 0};
    world.create_body(g);
    anim::build_test_humanoid(skel, p.height);
    build_test_proxy(skel, p.mass, p.thickness, proxy);
    anim::Clip idle;
    anim::build_idle_clip(skel, idle);
    idle_local.resize(skel.joint_count());
    idle_model.resize(skel.joint_count());
    idle.sample(0.0f, idle_local.data());
    anim::local_to_model(skel, idle_local.data(), idle_model.data());
  }
  std::vector<Transform> lifted(float dy) const {
    std::vector<Transform> local = idle_local, model(skel.joint_count());
    local[J::root].translation.y += dy;
    anim::local_to_model(skel, local.data(), model.data());
    return model;
  }
};

uint64_t pose_hash(const physics::PhysicsWorld& w, const Ragdoll& r) {
  uint64_t h = 0;
  for (uint32_t i = 0; i < r.part_count(); ++i) {
    const physics::Pose p = w.pose(r.body(i));
    h = core::hash_combine(h, core::xxh64(&p, sizeof(p), 0));
  }
  return h;
}

}  // namespace

TEST_CASE("ragdoll: test proxy has 16 bodies and the right mass") {
  for (const Preset& p : kPresets) {
    Scene s(p);
    CHECK(s.proxy.parts.size() == 16);
    CHECK(s.proxy.total_mass() == doctest::Approx(p.mass).epsilon(1e-4));
  }
}

TEST_CASE("M7: a limp ragdoll dropped from 2 m settles without jitter or explosions (all presets)") {
  for (const Preset& p : kPresets) {
    Scene s(p);
    const std::vector<Transform> start = s.lifted(2.0f);
    REQUIRE(s.ragdoll.create(s.world, s.skel, s.proxy, start.data(), {0.3f, 0, 0.2f}));
    float max_sep = 0, max_speed = 0, lowest = 1e9f, last_second_motion = 0;
    bool finite = true;
    std::vector<Vec3> prev(s.ragdoll.part_count());
    for (int f = 0; f < 360; ++f) {
      s.world.step(1.0f / 60.0f);
      for (uint32_t i = 0; i < s.ragdoll.part_count(); ++i) {
        const physics::BodyId b = s.ragdoll.body(i);
        const Vec3 pos = s.world.pose(b).position;
        finite = finite && std::isfinite(pos.x) && std::isfinite(pos.y) && std::isfinite(pos.z);
        max_speed = max(max_speed, length(s.world.linear_velocity(b)));
        lowest = min(lowest, pos.y);
        if (f >= 300) last_second_motion = max(last_second_motion, length(pos - prev[i]));
        prev[i] = pos;
        if (s.ragdoll.joint(i).valid() && f > 10) max_sep = max(max_sep, s.world.joint_separation(s.ragdoll.joint(i)));
      }
    }
    MESSAGE(std::string(p.name) << ": max joint gap " << max_sep * 1000 << " mm, max speed " << max_speed << " m/s, lowest body y "
                   << lowest << ", last-second motion " << last_second_motion * 1000 << " mm/frame, facing "
                   << int(s.ragdoll.facing()));
    CHECK(finite);
    CHECK(max_sep < 0.01f);               // no limb explosions
    CHECK(max_speed < 12.0f);             // a 2 m fall is ~6.3 m/s; nothing flung
    CHECK(lowest > 0.0f);                 // nothing sank through the floor
    CHECK(last_second_motion < 0.001f);   // settled, no jitter
  }
}

TEST_CASE("M7: active ragdoll holds a standing pose under a 200 N push and recovers (all presets)") {
  for (const Preset& p : kPresets) {
    Scene s(p);
    REQUIRE(s.ragdoll.create(s.world, s.skel, s.proxy, s.idle_model.data(), {0, 0, 0}));
    s.ragdoll.drive_to(s.idle_model.data());
    s.ragdoll.set_muscle(1.0f);
    s.ragdoll.set_root_drive(30.0f);
    for (int f = 0; f < 60; ++f) {
      s.ragdoll.pre_step(1.0f / 60.0f);
      s.world.step(1.0f / 60.0f);
    }
    const float before = s.ragdoll.max_pose_error();
    uint32_t worst_part = 0;
    for (uint32_t i = 0; i < s.ragdoll.part_count(); ++i)
      if (s.ragdoll.pose_error(i) > s.ragdoll.pose_error(worst_part)) worst_part = i;
    MESSAGE(std::string(p.name) << ": worst joint at rest is part " << worst_part << " ("
                                << anim::test_joint_name(s.ragdoll.part(worst_part).bone) << ")");
    const uint32_t chest = 2;
    float during = 0;
    for (int f = 0; f < 18; ++f) {  // 200 N for 0.3 s, sideways into the chest
      const physics::BodyId b = s.ragdoll.body(chest);
      s.world.apply_impulse(b, Vec3{200.0f / 60.0f, 0, 0}, s.world.pose(b).position);
      s.ragdoll.pre_step(1.0f / 60.0f);
      s.world.step(1.0f / 60.0f);
      during = max(during, s.ragdoll.max_pose_error());
    }
    for (int f = 0; f < 120; ++f) {
      s.ragdoll.pre_step(1.0f / 60.0f);
      s.world.step(1.0f / 60.0f);
    }
    const float after = s.ragdoll.max_pose_error();
    MESSAGE(std::string(p.name) << ": pose error before " << degrees(before) << " deg, during push " << degrees(during)
                   << " deg, 2 s after " << degrees(after) << " deg");
    CHECK(before < radians(3.0f));
    CHECK(during > before);           // the push really moved it
    CHECK(during < radians(30.0f));   // held the pose
    CHECK(after < radians(3.0f));     // recovered
  }
}

TEST_CASE("ragdoll: partial ragdoll keeps animated bones exactly") {
  Scene s(kPresets[0]);
  REQUIRE(s.ragdoll.create(s.world, s.skel, s.proxy, s.idle_model.data(), {0, 0, 0}));
  for (int f = 0; f < 30; ++f) s.world.step(1.0f / 60.0f);  // limp: the body slumps
  std::vector<float> weights(s.skel.joint_count(), 0.0f);
  for (uint32_t b : {J::upperarm_l, J::lowerarm_l, J::hand_l, J::upperarm_r, J::lowerarm_r, J::hand_r}) weights[b] = 1.0f;
  std::vector<Transform> out(s.skel.joint_count()), model(s.skel.joint_count());
  s.ragdoll.read_pose(s.idle_local.data(), weights.data(), out.data(), model.data());
  for (uint32_t b : {J::thigh_l, J::calf_l, J::foot_l, J::spine_02, J::head}) REQUIRE(angle_between(out[b].rotation, s.idle_local[b].rotation) < 1e-6f);
  CHECK(angle_between(out[J::upperarm_l].rotation, s.idle_local[J::upperarm_l].rotation) > radians(1.0f));  // arm is physical
}

TEST_CASE("ragdoll: a hit knocks the head and the motors bring it back") {
  Scene s(kPresets[0]);
  REQUIRE(s.ragdoll.create(s.world, s.skel, s.proxy, s.idle_model.data(), {0, 0, 0}));
  s.ragdoll.drive_to(s.idle_model.data());
  s.ragdoll.set_muscle(1.0f);
  s.ragdoll.set_root_drive(30.0f);
  for (int f = 0; f < 30; ++f) {
    s.ragdoll.pre_step(1.0f / 60.0f);
    s.world.step(1.0f / 60.0f);
  }
  const Vec3 head = s.world.pose(s.ragdoll.body(3)).position;
  CHECK(s.ragdoll.apply_hit(head + Vec3{0, 0, 0.05f}, {0, 0, -25}) == 3);
  float peak = 0;
  for (int f = 0; f < 120; ++f) {
    s.ragdoll.pre_step(1.0f / 60.0f);
    s.world.step(1.0f / 60.0f);
    peak = max(peak, s.ragdoll.max_pose_error());
  }
  MESSAGE("hit: peak pose error " << degrees(peak) << " deg, after 2 s " << degrees(s.ragdoll.max_pose_error()) << " deg");
  CHECK(peak > radians(5.0f));
  CHECK(s.ragdoll.max_pose_error() < radians(3.0f));
}

TEST_CASE("ragdoll: get-up blend starts at the ragdoll pose and ends at the animation without popping") {
  Scene s(kPresets[0]);
  const std::vector<Transform> start = s.lifted(1.0f);
  REQUIRE(s.ragdoll.create(s.world, s.skel, s.proxy, start.data(), {0, 0, 0}));
  for (int f = 0; f < 240; ++f) s.world.step(1.0f / 60.0f);
  REQUIRE(s.ragdoll.settled(0.2f));
  const uint32_t n = s.skel.joint_count();
  std::vector<Transform> captured(n), model(n), out(n), prev;
  s.ragdoll.read_pose(s.idle_local.data(), nullptr, captured.data(), model.data());
  float worst = 0;
  for (int f = 0; f <= 30; ++f) {  // 0.5 s at 60 fps
    get_up_blend(captured.data(), s.idle_local.data(), n, f / 60.0f, 0.5f, out.data());
    if (f == 0)
      for (uint32_t j = 0; j < n; ++j) REQUIRE(angle_between(out[j].rotation, captured[j].rotation) < 1e-6f);
    if (!prev.empty())
      for (uint32_t j = 0; j < n; ++j) worst = max(worst, angle_between(out[j].rotation, prev[j].rotation));
    prev = out;
  }
  for (uint32_t j = 0; j < n; ++j) REQUIRE(angle_between(out[j].rotation, s.idle_local[j].rotation) < 1e-5f);
  MESSAGE("get-up blend: largest per-frame joint change " << degrees(worst) << " deg");
  CHECK(worst < radians(20.0f));
}

TEST_CASE("M7: ragdoll falls are bit-identical with 1 and 7 workers") {
  uint64_t hashes[2];
  const uint32_t workers[2] = {1, 7};
  for (int run = 0; run < 2; ++run) {
    core::HeapAllocator heap;
    core::JobSystem jobs;
    REQUIRE(jobs.init(workers[run], heap));
    Scene s(kPresets[3]);
    const std::vector<Transform> start = s.lifted(2.0f);
    REQUIRE(s.ragdoll.create(s.world, s.skel, s.proxy, start.data(), {1, 0, 0}));
    for (int f = 0; f < 200; ++f) s.world.step(1.0f / 60.0f, &jobs);
    hashes[run] = pose_hash(s.world, s.ragdoll);
    jobs.shutdown();
  }
  CHECK(hashes[0] == hashes[1]);
}

// ---- Verlet chains -----------------------------------------------------------------------------

TEST_CASE("verlet: a ponytail hangs straight and keeps its length") {
  VerletChain chain;
  ChainSettings cs;
  cs.particles = 10;
  cs.segment = 0.04f;
  chain.init(cs, {0, 1.7f, 0}, {1, 0, 0});  // starts horizontal
  for (int f = 0; f < 240; ++f) chain.update(1.0f / 60.0f, {0, 1.7f, 0}, nullptr, 0, 0.0f);
  const Vec3 tip = chain.position(cs.particles - 1);
  CHECK(std::fabs(tip.x) < 0.02f);  // hanging below the root
  CHECK(tip.y < 1.7f - 0.3f);
  CHECK(chain.length() == doctest::Approx(0.36f).epsilon(0.03));
}

TEST_CASE("verlet: the chain never passes through a body capsule") {
  VerletChain chain;
  ChainSettings cs;
  cs.particles = 12;
  cs.segment = 0.04f;
  chain.init(cs, {0, 1.6f, -0.1f}, {0, 0, -1});
  const CapsuleCollider back{{0, 1.0f, -0.12f}, {0, 1.5f, -0.12f}, 0.12f};  // the character's back
  float worst = 0;
  for (int f = 0; f < 300; ++f) {
    const Vec3 root{0.05f * std::sin(f * 0.1f), 1.6f, -0.1f};  // head moving
    chain.update(1.0f / 60.0f, root, &back, 1, 0.0f);
    for (uint32_t i = 1; i < chain.size(); ++i) {
      const Vec3 p = chain.position(i);
      const float t = clamp((p.y - 1.0f) / 0.5f, 0.0f, 1.0f);
      const Vec3 c{0, 1.0f + 0.5f * t, -0.12f};
      worst = max(worst, (back.radius + cs.radius) - distance(p, c));
    }
  }
  MESSAGE("verlet: worst penetration into the back capsule " << worst * 1000 << " mm");
  CHECK(worst < 0.003f);
}

TEST_CASE("verlet: same motion at 30 fps and 144 fps; teleports don't explode it") {
  Vec3 tips[2];
  const float rates[2] = {30.0f, 144.0f};
  for (int r = 0; r < 2; ++r) {
    VerletChain chain;
    ChainSettings cs;
    chain.init(cs, {0, 1.7f, 0}, {1, 0, 0});
    const int frames = static_cast<int>(rates[r] * 1.0f);
    for (int f = 0; f < frames; ++f) chain.update(1.0f / rates[r], {0, 1.7f, 0}, nullptr, 0, 0.0f);
    tips[r] = chain.position(cs.particles - 1);
  }
  MESSAGE("tip after 1 s: 30 fps (" << tips[0].x << ", " << tips[0].y << ") vs 144 fps (" << tips[1].x << ", " << tips[1].y << ")");
  CHECK(distance(tips[0], tips[1]) < 0.02f);
  VerletChain chain;
  ChainSettings cs;
  chain.init(cs, {0, 1.7f, 0}, {0, -1, 0});
  chain.update(1.0f / 60.0f, {500, 1.7f, 300}, nullptr, 0, 0.0f);  // respawn far away
  for (int f = 0; f < 10; ++f) chain.update(1.0f / 60.0f, {500, 1.7f, 300}, nullptr, 0, 0.0f);
  CHECK(chain.length() == doctest::Approx(float(cs.particles - 1) * cs.segment).epsilon(0.05));
  CHECK(distance(chain.position(cs.particles - 1), Vec3{500, 1.7f, 300}) < 0.5f);
}

TEST_CASE("M7: one active ragdoll + chains cost <= 0.5 ms CPU (release)") {
  Scene s(kPresets[0]);
  REQUIRE(s.ragdoll.create(s.world, s.skel, s.proxy, s.idle_model.data(), {0, 0, 0}));
  s.ragdoll.drive_to(s.idle_model.data());
  s.ragdoll.set_muscle(1.0f);
  s.ragdoll.set_root_drive(30.0f);
  VerletChain chains[2];
  ChainSettings cs;
  cs.particles = 12;
  chains[0].init(cs, {0, 1.7f, -0.1f}, {0, -1, 0});
  chains[1].init(cs, {0, 1.0f, -0.15f}, {0, -1, 0});
  double total = 0;
  for (int f = 0; f < 140; ++f) {
    const auto t0 = std::chrono::steady_clock::now();
    if (f % 20 == 0) s.world.apply_impulse(s.ragdoll.body(2), {20, 0, 0}, s.world.pose(s.ragdoll.body(2)).position);
    s.ragdoll.pre_step(1.0f / 60.0f);
    s.world.step(1.0f / 60.0f);
    const Vec3 head = s.world.pose(s.ragdoll.body(3)).position;
    for (VerletChain& c : chains) c.update(1.0f / 60.0f, head, nullptr, 0, 0.0f);
    if (f >= 20) total += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
  }
  const double avg = total / 120;
  MESSAGE("1 active ragdoll (16 bodies, 15 motorised joints, 4 substeps) + 2 chains: " << avg << " ms per frame");
#if defined(NDEBUG)
  CHECK(avg <= 0.5);
#endif
}
