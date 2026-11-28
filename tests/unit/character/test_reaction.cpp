#include <doctest/doctest.h>
#include <kiln/anim/procedural.h>
#include <kiln/character/reaction.h>
#include <kiln/core/hash.h>
#include <kiln/core/jobs.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <memory>
#include <string>
#include <vector>

using namespace kiln;
using namespace kiln::math;
using namespace kiln::character;
namespace J = kiln::anim::joint;

namespace {

struct Body {
  const char* name;
  float height, mass, thickness, strength;
};
const Body kDefault{"default", 1.0f, 75.0f, 1.0f, 0.5f};
const Body kHeavy{"heaviest", 1.0f, 130.0f, 1.35f, 0.7f};
const Body kSlim{"slimmest", 1.0f, 50.0f, 0.75f, 0.4f};
const Body kTall{"tallest", 1.15f, 90.0f, 1.0f, 0.5f};
const Body kShort{"shortest", 0.85f, 55.0f, 0.95f, 0.5f};

struct Actor {
  anim::Skeleton skel;
  RagdollProxy proxy;
  Ragdoll ragdoll;
  ReactionController ctl;
  std::vector<Transform> stand_local, stand_model;
};

struct Stage {
  physics::PhysicsWorld world;
  std::vector<std::unique_ptr<Actor>> actors;
  Stage() {
    physics::BodyDesc g;
    g.motion = physics::MotionType::Static;
    g.shape.type = physics::ShapeType::Box;
    g.shape.half_extents = {50, 0.5f, 50};
    g.position = {0, -0.5f, 0};
    world.create_body(g);
  }
  Actor& add(const Body& b, uint64_t seed, float x = 0.0f) {
    auto a = std::make_unique<Actor>();
    anim::build_test_humanoid(a->skel, b.height);
    build_test_proxy(a->skel, b.mass, b.thickness, a->proxy);
    anim::Clip idle;
    anim::build_idle_clip(a->skel, idle);
    a->stand_local.resize(a->skel.joint_count());
    a->stand_model.resize(a->skel.joint_count());
    idle.sample(0, a->stand_local.data());
    a->stand_local[J::root].translation.x += x;
    anim::local_to_model(a->skel, a->stand_local.data(), a->stand_model.data());
    a->ragdoll.create(world, a->skel, a->proxy, a->stand_model.data(), {0, 0, 0});
    Physicality p;
    p.mass = b.mass;
    p.height_scale = b.height;
    p.strength = b.strength;
    a->ctl.init(a->ragdoll, world, a->skel, a->stand_model.data(), p, seed);
    actors.push_back(std::move(a));
    return *actors.back();
  }
  void step(int frames, core::JobSystem* jobs = nullptr) {
    for (int f = 0; f < frames; ++f) {
      for (auto& a : actors) a->ctl.update(1.0f / 60.0f);
      world.step(1.0f / 60.0f, jobs);
    }
  }
};

Vec3 chest_point(const Actor& a, const Stage& s) { return s.world.pose(a.ragdoll.body(2)).position; }

}  // namespace

TEST_CASE("M7c: light shove absorbed, medium shove recovered in 1-3 steps, heavy shove falls with an arm brace") {
  struct Case {
    const char* name;
    float impulse;  // N*s, horizontal into the chest from behind (+Z)
  };
  for (const Case c : {Case{"light", 20.0f}, Case{"medium", 60.0f}, Case{"heavy", 190.0f}}) {
    Stage s;
    Actor& a = s.add(kDefault, 7);
    s.step(30);
    a.ctl.impact(chest_point(a, s) - Vec3{0, 0, 0.1f}, {0, 0, c.impulse});
    s.step(240);
    const ReactionStats& st = a.ctl.stats();
    MESSAGE(std::string(c.name) << " shove: steps " << st.steps << ", step distance " << st.step_distance << " m, fell "
                                << st.fell << ", braced " << st.braced);
    if (std::string(c.name) == "light") {
      CHECK(st.steps == 0);
      CHECK_FALSE(st.fell);
    } else if (std::string(c.name) == "medium") {
      CHECK(st.steps >= 1);
      CHECK(st.steps <= 3);
      CHECK_FALSE(st.fell);
    } else {
      CHECK(st.fell);
      CHECK(st.braced);
    }
  }
}

TEST_CASE("M7c: a hit to the leg drops the character to a knee, torso upright, from any side") {
  // Regression: a kick from behind used to fold the body onto its back (found in the sandbox demo);
  // the old test only checked pelvis height, which a collapsed body also passes.
  for (int d = 0; d < 4; ++d) {
    Stage s;
    Actor& a = s.add(kDefault, 3u + static_cast<uint64_t>(d));
    s.step(30);
    const float ang = kTwoPi * static_cast<float>(d) / 4.0f;
    const Vec3 dir{std::sin(ang), 0, std::cos(ang)};
    const Vec3 shin = s.world.pose(a.ragdoll.body(11)).position;  // calf_l
    a.ctl.impact(shin - dir * 0.05f, dir * 30.0f);
    float lowest_head = 9;
    for (int f = 0; f < 120; ++f) {
      s.step(1);
      lowest_head = std::min(lowest_head, s.world.pose(a.ragdoll.body(3)).position.y);
    }
    const float pelvis_y = s.world.pose(a.ragdoll.body(0)).position.y;
    const float head_y = s.world.pose(a.ragdoll.body(3)).position.y;
    MESSAGE("knee drop from " << int(ang * 57.3f) << " deg: state " << int(a.ctl.state()) << ", pelvis y " << pelvis_y << ", head y "
                              << head_y << " (lowest " << lowest_head << ")");
    CHECK(a.ctl.state() == ReactionState::Kneeling);
    CHECK(pelvis_y < 0.95f * 0.75f);       // dropped by a quarter or more
    CHECK(head_y > pelvis_y + 0.45f);      // torso upright
    CHECK(lowest_head > 0.9f);             // never folded over on the way down
    CHECK_FALSE(a.ctl.stats().fell);
  }
}

TEST_CASE("M7c: the same push makes a slim body step further than a heavy one") {
  float dist[2];
  bool fell[2];
  const Body bodies[2] = {kSlim, kHeavy};
  for (int i = 0; i < 2; ++i) {
    Stage s;
    Actor& a = s.add(bodies[i], 11);
    s.step(30);
    a.ctl.impact(chest_point(a, s) - Vec3{0, 0, 0.1f}, {0, 0, 70});
    s.step(240);
    dist[i] = a.ctl.stats().step_distance;
    fell[i] = a.ctl.stats().fell;
    MESSAGE(std::string(bodies[i].name) << ": " << a.ctl.stats().steps << " steps, " << dist[i] << " m, fell " << fell[i]);
  }
  CHECK((dist[0] > dist[1] * 1.5f || (fell[0] && !fell[1])));
}

TEST_CASE("M7c: every extreme preset reacts stably to light, medium and heavy shoves") {
  for (const Body& b : {kDefault, kTall, kShort, kHeavy, kSlim}) {
    for (float strength : {20.0f, 70.0f, 190.0f}) {
      Stage s;
      Actor& a = s.add(b, 21);
      s.step(30);
      a.ctl.impact(chest_point(a, s) - Vec3{0, 0, 0.1f}, Vec3{0, 0, strength} * (b.mass / 75.0f));
      float max_speed = 0, lowest = 1e9f;
      for (int f = 0; f < 300; ++f) {
        s.step(1);
        for (uint32_t i = 0; i < a.ragdoll.part_count(); ++i) {
          max_speed = std::max(max_speed, length(s.world.linear_velocity(a.ragdoll.body(i))));
          lowest = std::min(lowest, s.world.pose(a.ragdoll.body(i)).position.y);
        }
      }
      MESSAGE(std::string(b.name) << " shove " << strength << ": steps " << a.ctl.stats().steps << ", fell " << a.ctl.stats().fell
                                  << ", max part speed " << max_speed << " m/s, lowest part y " << lowest
                                  << ", pose error at 5 s " << a.ragdoll.max_pose_error() << " rad (worst part " << [&] {
                                       uint32_t w = 0;
                                       for (uint32_t i = 1; i < a.ragdoll.part_count(); ++i)
                                         if (a.ragdoll.pose_error(i) > a.ragdoll.pose_error(w)) w = i;
                                       return w;
                                     }() << ")");
      CHECK(max_speed < 12.0f);  // no explosion
      CHECK(lowest > -0.02f);    // nothing sinks through the floor
      if (!a.ctl.stats().fell) CHECK(a.ragdoll.max_pose_error() < 0.35f);  // back near the standing pose
      if (strength < 30.0f) CHECK_FALSE(a.ctl.stats().fell);
      if (strength > 150.0f) CHECK(a.ctl.stats().fell);
    }
  }
}

TEST_CASE("M7c: heavy falls in every direction land plausibly and come to rest") {
  // Regression: a backward fall used to pivot over the head (feet in the air) and the braced arms
  // kept the body twitching so it never reached Down (found in the sandbox character demo).
  for (int d = 0; d < 8; ++d) {
    Stage s;
    Actor& a = s.add(kDefault, 600u + static_cast<uint64_t>(d));
    s.step(30);
    const float ang = kTwoPi * static_cast<float>(d) / 8.0f;
    const Vec3 dir{std::sin(ang), 0, std::cos(ang)};
    a.ctl.impact(chest_point(a, s) - dir * 0.1f, dir * 190.0f);
    float highest_foot = 0;
    int down_frame = -1;
    for (int f = 0; f < 330; ++f) {
      s.step(1);
      if (a.ctl.stats().fell)
        for (uint32_t foot : {12u, 15u}) highest_foot = std::max(highest_foot, s.world.pose(a.ragdoll.body(foot)).position.y);
      if (down_frame < 0 && a.ctl.state() == ReactionState::Down) down_frame = f;
    }
    MESSAGE("fall towards " << int(ang * 57.3f) << " deg: down after " << down_frame / 60.0f << " s, highest foot " << highest_foot
                            << " m, face " << int(a.ragdoll.facing()));
    CHECK(a.ctl.stats().fell);
    CHECK(down_frame >= 0);
    CHECK(highest_foot < 0.7f);
  }
}

TEST_CASE("M7c: 200 hits at random points and strengths all move differently") {
  constexpr int kHits = 200;
  constexpr int kSamples = 9;  // joint angles sampled over the first 1.5 s
  std::vector<std::vector<float>> traj(kHits);
  uint32_t hit_part[kHits];
  float hit_strength[kHits];
  uint32_t seed = 4242;
  auto rnd = [&] { return (seed = seed * 1664525u + 1013904223u) / 4294967296.0f; };
  for (int h = 0; h < kHits; ++h) {
    Stage s;
    Actor& a = s.add(kDefault, 1000u + static_cast<uint64_t>(h));
    s.step(20);
    const uint32_t part = static_cast<uint32_t>(rnd() * 16.0f) % 16;
    hit_part[h] = part;
    const Vec3 p = s.world.pose(a.ragdoll.body(part)).position + Vec3{rnd() * 0.1f - 0.05f, rnd() * 0.1f - 0.05f, -0.05f};
    const float ang = rnd() * kTwoPi;
    hit_strength[h] = 10.0f + rnd() * 80.0f;
    a.ctl.impact(p, Vec3{std::sin(ang), 0.1f, std::cos(ang)} * hit_strength[h]);
    for (int k = 0; k < kSamples; ++k) {
      s.step(10);
      for (uint32_t i = 1; i < a.ragdoll.part_count(); ++i) {
        const Quat q = s.world.joint_relative_rotation(a.ragdoll.joint(i));
        traj[static_cast<size_t>(h)].push_back(q.x), traj[static_cast<size_t>(h)].push_back(q.y), traj[static_cast<size_t>(h)].push_back(q.z);
      }
    }
  }
  float closest = 1e9f;
  int pair_i = -1, pair_j = -1;
  for (int i = 0; i < kHits; ++i)
    for (int j = i + 1; j < kHits; ++j) {
      float d = 0;
      for (size_t k = 0; k < traj[static_cast<size_t>(i)].size(); ++k) {
        const float e = traj[static_cast<size_t>(i)][k] - traj[static_cast<size_t>(j)][k];
        d += e * e;
      }
      const float rms = std::sqrt(d / static_cast<float>(traj[0].size()));
      if (rms < closest) closest = rms, pair_i = i, pair_j = j;
    }
  MESSAGE("200 hits: closest pair RMS joint-quaternion distance " << closest << " (~" << degrees(2.0f * closest) << " deg), hits " << pair_i << " and " << pair_j << ", parts " << hit_part[pair_i] << "/" << hit_part[pair_j]
                          << ", strengths " << hit_strength[pair_i] << "/" << hit_strength[pair_j]);
  CHECK(closest > 1e-3f);
}

TEST_CASE("M7c: the same seed and hit replay bit-identically") {
  uint64_t hashes[2];
  for (int run = 0; run < 2; ++run) {
    Stage s;
    Actor& a = s.add(kDefault, 99);
    s.step(20);
    a.ctl.impact(chest_point(a, s), {30, 0, 60});
    s.step(120);
    uint64_t h = 0;
    for (uint32_t i = 0; i < a.ragdoll.part_count(); ++i) {
      const physics::Pose p = s.world.pose(a.ragdoll.body(i));
      h = core::hash_combine(h, core::xxh64(&p, sizeof(p), 0));
    }
    hashes[run] = h;
  }
  CHECK(hashes[0] == hashes[1]);
}

TEST_CASE("M7c: get up from 20 random falls without popping") {
  uint32_t seed = 77;
  auto rnd = [&] { return (seed = seed * 1664525u + 1013904223u) / 4294967296.0f; };
  float worst = 0;
  int faces[3] = {0, 0, 0};
  for (int i = 0; i < 20; ++i) {
    Stage s;
    Actor& a = s.add(kDefault, 500u + static_cast<uint64_t>(i));
    s.step(20);
    const float ang = rnd() * kTwoPi;
    a.ctl.impact(chest_point(a, s), Vec3{std::sin(ang), 0, std::cos(ang)} * 220.0f);
    s.step(300);
    REQUIRE(a.ctl.stats().fell);
    ++faces[static_cast<int>(a.ragdoll.facing())];
    const uint32_t n = a.skel.joint_count();
    std::vector<Transform> from(n), model(n), out(n), prev;
    a.ragdoll.read_pose(a.stand_local.data(), nullptr, from.data(), model.data());
    for (int f = 0; f <= 48; ++f) {  // 0.8 s get-up blend
      get_up_blend(from.data(), a.stand_local.data(), n, f / 60.0f, 0.8f, out.data());
      if (!prev.empty())
        for (uint32_t j = 0; j < n; ++j) worst = std::max(worst, angle_between(out[j].rotation, prev[j].rotation));
      prev = out;
    }
  }
  MESSAGE("20 falls: face up " << faces[0] << ", face down " << faces[1] << ", side " << faces[2]
                               << "; largest per-frame joint change while getting up " << degrees(worst) << " deg");
  CHECK(worst < radians(15.0f));
}

TEST_CASE("M7c: 8 characters reacting at once cost <= 1.0 ms CPU (release)") {
  core::HeapAllocator heap;
  core::JobSystem jobs;
  REQUIRE(jobs.init(core::JobSystem::default_extra_workers(), heap));
  Stage s;
  for (int i = 0; i < 8; ++i) s.add(i % 2 ? kSlim : kDefault, 300u + static_cast<uint64_t>(i), float(i) * 2.0f);
  s.step(20, &jobs);
  double total = 0;
  for (int f = 0; f < 140; ++f) {
    if (f % 30 == 0)
      for (auto& a : s.actors) a->ctl.impact(chest_point(*a, s), {0, 0, 50});
    const auto t0 = std::chrono::steady_clock::now();
    s.step(1, &jobs);
    if (f >= 20) total += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
  }
  const double avg = total / 120;
  MESSAGE("8 reacting characters (controllers + 128 bodies + 120 motorised joints): " << avg << " ms per frame");
#if defined(NDEBUG)
  CHECK(avg <= 1.0);
#endif
  jobs.shutdown();
}
