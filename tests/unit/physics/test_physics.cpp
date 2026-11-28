#include <doctest/doctest.h>
#include <kiln/core/hash.h>
#include <kiln/core/jobs.h>
#include <kiln/physics/world.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <vector>

using namespace kiln;
using namespace kiln::math;
using namespace kiln::physics;

namespace {

ConvexRef sphere(Vec3 p, float r) {
  ConvexRef c;
  c.type = ShapeType::Sphere;
  c.pose.position = p;
  c.radius = r;
  return c;
}
ConvexRef box(Vec3 p, Vec3 h, Quat q = Quat::identity()) {
  ConvexRef c;
  c.type = ShapeType::Box;
  c.pose = {p, q};
  c.half_extents = h;
  return c;
}
ConvexRef capsule(Vec3 p, float hh, float r, Quat q = Quat::identity()) {
  ConvexRef c;
  c.type = ShapeType::Capsule;
  c.pose = {p, q};
  c.half_height = hh;
  c.radius = r;
  return c;
}

BodyDesc ground_desc() {
  BodyDesc d;
  d.motion = MotionType::Static;
  d.shape.type = ShapeType::Box;
  d.shape.half_extents = {50, 0.5f, 50};
  d.position = {0, -0.5f, 0};
  return d;
}

BodyDesc box_desc(Vec3 p, Vec3 h = {0.5f, 0.5f, 0.5f}) {
  BodyDesc d;
  d.shape.type = ShapeType::Box;
  d.shape.half_extents = h;
  d.position = p;
  d.mass = 8.0f * h.x * h.y * h.z * 100.0f;
  return d;
}

}  // namespace

// ---- narrowphase -------------------------------------------------------------------------------

TEST_CASE("gjk: distance between separated shapes") {
  Vec3 a, b;
  float d;
  REQUIRE(gjk_distance(box({0, 0, 0}, {1, 1, 1}), box({3, 0, 0}, {0.5f, 0.5f, 0.5f}), a, b, d));
  CHECK(d == doctest::Approx(1.5f).epsilon(1e-4));
  CHECK(a.x == doctest::Approx(1.0f).epsilon(1e-4));
  CHECK(b.x == doctest::Approx(2.5f).epsilon(1e-4));
  CHECK_FALSE(gjk_distance(box({0, 0, 0}, {1, 1, 1}), box({1.5f, 0, 0}, {1, 1, 1}), a, b, d));
}

TEST_CASE("epa: penetration depth and normal for overlapping boxes") {
  Vec3 n, pa, pb;
  float depth;
  REQUIRE(epa_penetration(box({0, 0, 0}, {1, 1, 1}), box({0, 1.8f, 0}, {1, 1, 1}), n, depth, pa, pb));
  CHECK(depth == doctest::Approx(0.2f).epsilon(1e-3));
  CHECK(n.y == doctest::Approx(1.0f).epsilon(1e-3));
}

TEST_CASE("collide: sphere-sphere and capsule-capsule") {
  Manifold m;
  REQUIRE(collide(sphere({0, 0, 0}, 1), sphere({1.5f, 0, 0}, 1), 0.02f, m));
  CHECK(m.count == 1);
  CHECK(m.points[0].separation == doctest::Approx(-0.5f));
  CHECK(m.normal.x == doctest::Approx(1.0f));
  const Quat lying = Quat::from_axis_angle(Vec3::unit_z(), kHalfPi);  // capsules along X
  REQUIRE(collide(capsule({0, 0, 0}, 1, 0.3f, lying), capsule({0.2f, 0.55f, 0}, 1, 0.3f, lying), 0.02f, m));
  CHECK(m.count == 2);  // side by side: two points
  CHECK(m.normal.y == doctest::Approx(1.0f).epsilon(1e-3));
}

TEST_CASE("collide: box resting on box gives a 4-point manifold") {
  Manifold m;
  REQUIRE(collide(box({0, -0.5f, 0}, {5, 0.5f, 5}), box({0.1f, 0.49f, -0.2f}, {0.5f, 0.5f, 0.5f}), 0.02f, m));
  CHECK(m.count == 4);
  CHECK(m.normal.y == doctest::Approx(1.0f).epsilon(1e-4));
  for (uint32_t i = 0; i < m.count; ++i) CHECK(m.points[i].separation == doctest::Approx(-0.01f).epsilon(1e-3));
}

TEST_CASE("collide: rotated box edge on box") {
  Manifold m;
  const Quat q = Quat::from_axis_angle(Vec3::unit_z(), kPi / 4);
  REQUIRE(collide(box({0, -0.5f, 0}, {5, 0.5f, 5}), box({0, 0.70f, 0}, {0.5f, 0.5f, 0.5f}, q), 0.02f, m));
  CHECK(m.count >= 2);  // the edge touches along its length
  for (uint32_t i = 0; i < m.count; ++i) CHECK(m.points[i].separation < 0.0f);
}

TEST_CASE("collide: capsule lying on a box gets two contacts") {
  Manifold m;
  const Quat lying = Quat::from_axis_angle(Vec3::unit_z(), kHalfPi);
  REQUIRE(collide(capsule({0, 0.29f, 0}, 0.5f, 0.3f, lying), box({0, -0.5f, 0}, {5, 0.5f, 5}), 0.02f, m));
  CHECK(m.count >= 2);
  CHECK(m.normal.y == doctest::Approx(-1.0f).epsilon(1e-3));  // from the capsule (A) down to the box (B)
}

TEST_CASE("toi: a fast sphere is caught before a thin wall") {
  float t = -1;
  REQUIRE(time_of_impact(sphere({0, 0, 0}, 0.1f), {10, 0, 0}, box({5, 0, 0}, {0.005f, 2, 2}), 0.001f, t));
  CHECK(t * 10.0f == doctest::Approx(4.895f).epsilon(1e-2));
  CHECK_FALSE(time_of_impact(sphere({0, 0, 0}, 0.1f), {-10, 0, 0}, box({5, 0, 0}, {0.005f, 2, 2}), 0.001f, t));
}

TEST_CASE("raycast: sphere, box, capsule") {
  float t;
  Vec3 n;
  REQUIRE(raycast(sphere({0, 0, 5}, 1), {0, 0, 0}, {0, 0, 1}, 100, t, n));
  CHECK(t == doctest::Approx(4.0f));
  REQUIRE(raycast(box({0, 0, 5}, {1, 1, 1}), {0, 0, 0}, {0, 0, 1}, 100, t, n));
  CHECK(t == doctest::Approx(4.0f));
  CHECK(n.z == doctest::Approx(-1.0f));
  REQUIRE(raycast(capsule({0, 0, 5}, 1, 0.5f), {0, 0, 0}, {0, 0, 1}, 100, t, n));
  CHECK(t == doctest::Approx(4.5f));
}

TEST_CASE("broadphase: tree stays balanced and queries find overlaps") {
  DynamicTree tree;
  std::vector<uint32_t> proxies;
  for (int i = 0; i < 1000; ++i) {
    const Vec3 p{float(i % 10) * 3, float(i / 100) * 3, float((i / 10) % 10) * 3};
    proxies.push_back(tree.create({p, p + Vec3{1, 1, 1}}, static_cast<uint32_t>(i)));
  }
  CHECK(tree.height() < 25);  // log2(1000) ~ 10; AVL keeps it small
  int hits = 0;
  tree.query({{-0.5f, -0.5f, -0.5f}, {3.5f, 0.5f, 0.5f}}, [&](uint32_t) { return ++hits, true; });
  CHECK(hits == 2);
  for (int i = 0; i < 500; ++i) tree.destroy(proxies[static_cast<size_t>(i)]);
  CHECK(tree.proxy_count() == 500);
}

// ---- world -------------------------------------------------------------------------------------

TEST_CASE("world: a dropped sphere lands, settles and sleeps") {
  PhysicsWorld w;
  w.create_body(ground_desc());
  BodyDesc d;
  d.shape.type = ShapeType::Sphere;
  d.shape.radius = 0.5f;
  d.position = {0, 3, 0};
  const BodyId ball = w.create_body(d);
  for (int i = 0; i < 300; ++i) w.step(1.0f / 60.0f);
  CHECK(w.pose(ball).position.y == doctest::Approx(0.5f).epsilon(1e-2));
  CHECK_FALSE(w.awake(ball));
}

TEST_CASE("world: restitution bounces, friction stops a sliding box") {
  PhysicsWorld w;
  w.create_body(ground_desc());
  BodyDesc d;
  d.shape.type = ShapeType::Sphere;
  d.shape.radius = 0.25f;
  d.position = {0, 2, 0};
  d.restitution = 0.8f;
  const BodyId ball = w.create_body(d);
  float peak_after_bounce = 0;
  bool bounced = false;
  for (int i = 0; i < 180; ++i) {
    w.step(1.0f / 60.0f);
    if (w.linear_velocity(ball).y > 0.5f) bounced = true;
    if (bounced) peak_after_bounce = max(peak_after_bounce, w.pose(ball).position.y);
  }
  CHECK(bounced);
  CHECK(peak_after_bounce > 1.0f);
  BodyDesc slide = box_desc({5, 0.5f, 0});
  slide.linear_velocity = {4, 0, 0};
  slide.friction = 0.8f;
  const BodyId b = w.create_body(slide);
  for (int i = 0; i < 120; ++i) w.step(1.0f / 60.0f);
  CHECK(std::fabs(w.linear_velocity(b).x) < 0.05f);
  CHECK(w.pose(b).position.x < 5.0f + 4.0f * 4.0f / (2 * 0.8f * 9.81f) + 0.2f);  // v^2 / (2 mu g)
}

TEST_CASE("world: raycast, sweep and overlap queries") {
  PhysicsWorld w;
  w.create_body(ground_desc());
  const BodyId b = w.create_body(box_desc({0, 0.5f, 3}));
  RayHit hit;
  REQUIRE(w.raycast({0, 0.5f, 0}, {0, 0, 1}, 50, ~0u, hit));
  CHECK(hit.body == b);
  CHECK(hit.distance == doctest::Approx(2.5f).epsilon(1e-3));
  REQUIRE(w.sweep_sphere({0, 0.5f, 0}, {0, 0.5f, 10}, 0.2f, ~0u, hit));
  CHECK(hit.distance == doctest::Approx(2.3f).epsilon(1e-2));
  int overlaps = 0;
  w.overlap_sphere({0, 0.5f, 2.6f}, 0.2f, ~0u, [&](BodyId) { ++overlaps; });
  CHECK(overlaps == 1);
  CHECK_FALSE(w.raycast({0, 0.5f, 0}, {0, 0, -1}, 50, 1u << 3, hit));  // layer filtered
}

TEST_CASE("world: collision layers filter pairs") {
  PhysicsWorld w;
  BodyDesc g = ground_desc();
  g.layer = 1;
  w.create_body(g);
  BodyDesc ghost = box_desc({0, 2, 0});
  ghost.mask = ~(1u << 1);  // ignores the ground's layer
  const BodyId b = w.create_body(ghost);
  for (int i = 0; i < 120; ++i) w.step(1.0f / 60.0f);
  CHECK(w.pose(b).position.y < -1.0f);  // fell through
}

TEST_CASE("world: static triangle mesh supports spheres and capsules") {
  const Vec3 verts[4] = {{-10, 0, -10}, {10, 0, -10}, {10, 0, 10}, {-10, 0, 10}};
  const uint32_t idx[6] = {0, 2, 1, 0, 3, 2};
  TriangleMesh mesh;
  mesh.build(verts, 4, idx, 6);
  PhysicsWorld w;
  BodyDesc g;
  g.shape.type = ShapeType::TriangleMesh;
  g.shape.mesh = &mesh;
  w.create_body(g);
  BodyDesc s;
  s.shape.type = ShapeType::Sphere;
  s.shape.radius = 0.3f;
  s.position = {1, 2, 1};
  const BodyId ball = w.create_body(s);
  BodyDesc c;
  c.shape.type = ShapeType::Capsule;
  c.shape.half_height = 0.5f;
  c.shape.radius = 0.2f;
  c.position = {-2, 2, 0};
  c.rotation = Quat::from_axis_angle(Vec3::unit_z(), kHalfPi);
  const BodyId cap = w.create_body(c);
  for (int i = 0; i < 240; ++i) w.step(1.0f / 60.0f);
  CHECK(w.pose(ball).position.y == doctest::Approx(0.3f).epsilon(2e-2));
  CHECK(w.pose(cap).position.y == doctest::Approx(0.2f).epsilon(3e-2));
}

// ---- M6 done-when ------------------------------------------------------------------------------

TEST_CASE("M6: a 20-box stack stays stable for 10 s") {
  PhysicsWorld w;
  w.create_body(ground_desc());
  std::vector<BodyId> stack;
  for (int i = 0; i < 20; ++i) stack.push_back(w.create_body(box_desc({0, 0.5f + float(i) * 1.0f, 0})));
  float max_drift = 0;
  for (int f = 0; f < 600; ++f) {
    w.step(1.0f / 60.0f);
    for (int i = 0; i < 20; ++i) {
      const Vec3 p = w.pose(stack[static_cast<size_t>(i)]).position;
      max_drift = max(max_drift, std::sqrt(p.x * p.x + p.z * p.z));
    }
  }
  const float top = w.pose(stack.back()).position.y;
  MESSAGE("20-box stack after 10 s: top y " << top << " (rest 19.5), max horizontal drift " << max_drift * 1000
                                           << " mm, awake " << w.stats().awake);
  CHECK(top > 19.4f);  // no collapse or sinking
  CHECK(max_drift < 0.05f);
}

TEST_CASE("M6: a capsule at 50 m/s doesn't tunnel through a 1 cm wall") {
  PhysicsWorld w;
  w.settings().gravity = {0, 0, 0};
  BodyDesc wall;
  wall.motion = MotionType::Static;
  wall.shape.type = ShapeType::Box;
  wall.shape.half_extents = {0.005f, 2, 2};  // 1 cm thick
  wall.position = {3, 0, 0};
  w.create_body(wall);
  BodyDesc c;
  c.shape.type = ShapeType::Capsule;
  c.shape.half_height = 0.3f;
  c.shape.radius = 0.1f;
  c.position = {0, 0, 0};
  c.linear_velocity = {50, 0, 0};
  c.ccd = true;
  const BodyId cap = w.create_body(c);
  float max_x = -1e9f;
  for (int i = 0; i < 60; ++i) {
    w.step(1.0f / 60.0f);
    max_x = max(max_x, w.pose(cap).position.x);
  }
  MESSAGE("capsule max x " << max_x << " (wall face at 2.995), ccd clamps last step " << w.stats().ccd_clamps);
  CHECK(max_x < 2.995f - 0.1f + 0.02f);  // never past the wall's near face (minus its radius)
  CHECK(w.linear_velocity(cap).x <= 0.0f + 1e-3f);  // stopped or bounced back
}

TEST_CASE("M6: energy doesn't explode over 60 s") {
  PhysicsWorld w;
  w.create_body(ground_desc());
  for (int side = 0; side < 4; ++side) {  // walls
    BodyDesc wd;
    wd.motion = MotionType::Static;
    wd.shape.type = ShapeType::Box;
    wd.shape.half_extents = side < 2 ? Vec3{0.5f, 5, 6} : Vec3{6, 5, 0.5f};
    wd.position = side == 0 ? Vec3{-6, 5, 0} : side == 1 ? Vec3{6, 5, 0} : side == 2 ? Vec3{0, 5, -6} : Vec3{0, 5, 6};
    w.create_body(wd);
  }
  uint32_t seed = 99;
  auto rnd = [&] { return (seed = seed * 1664525u + 1013904223u) / 4294967296.0f; };
  for (int i = 0; i < 40; ++i) {
    BodyDesc d = i % 2 ? box_desc({rnd() * 8 - 4, 2 + float(i) * 0.6f, rnd() * 8 - 4}, {0.3f, 0.3f, 0.3f}) : BodyDesc{};
    if (i % 2 == 0) {
      d.shape.type = ShapeType::Sphere;
      d.shape.radius = 0.3f;
      d.position = {rnd() * 8 - 4, 2 + float(i) * 0.6f, rnd() * 8 - 4};
    }
    d.restitution = 0.5f;
    d.linear_velocity = {rnd() * 6 - 3, rnd() * 4, rnd() * 6 - 3};
    w.create_body(d);
  }
  const float initial = w.kinetic_energy() + w.potential_energy();
  float peak = initial;
  for (int f = 0; f < 3600; ++f) {
    w.step(1.0f / 60.0f);
    peak = max(peak, w.kinetic_energy() + w.potential_energy());
  }
  const float final_e = w.kinetic_energy() + w.potential_energy();
  MESSAGE("energy: initial " << initial << " J, peak " << peak << " J, final " << final_e << " J, awake " << w.stats().awake);
  CHECK(peak <= initial * 1.01f + 1.0f);  // never gains energy
  CHECK(final_e < initial);
}

namespace {
uint64_t run_pile(uint32_t workers, int frames) {
  core::HeapAllocator heap;
  core::JobSystem jobs;
  REQUIRE(jobs.init(workers, heap));
  PhysicsWorld w;
  w.create_body(ground_desc());
  std::vector<BodyId> ids;
  for (int i = 0; i < 300; ++i) {
    BodyDesc d = box_desc({float(i % 10) * 1.1f - 5, 1 + float(i / 10) * 1.1f, float((i * 7) % 10) * 0.3f}, {0.4f, 0.4f, 0.4f});
    d.rotation = Quat::from_axis_angle(normalize(Vec3{1, float(i % 3), 0.5f}), float(i) * 0.37f);
    if (i % 3 == 0) {
      d.shape.type = ShapeType::Sphere;
      d.shape.radius = 0.4f;
    }
    ids.push_back(w.create_body(d));
  }
  for (int f = 0; f < frames; ++f) w.step(1.0f / 60.0f, &jobs);
  uint64_t h = 0;
  for (BodyId id : ids) {
    const Pose p = w.pose(id);
    const Vec3 v = w.linear_velocity(id);
    h = core::hash_combine(h, core::xxh64(&p, sizeof(p), 0));
    h = core::hash_combine(h, core::xxh64(&v, sizeof(v), 0));
  }
  jobs.shutdown();
  return h;
}
}  // namespace

TEST_CASE("M6: same inputs give bit-identical results (any thread count)") {
  const uint64_t a = run_pile(1, 300), b = run_pile(1, 300), c = run_pile(7, 300);
  MESSAGE("state hash after 300 steps: " << a << " / " << b << " / " << c << " (1, 1, 7 workers)");
  CHECK(a == b);
  CHECK(a == c);
}

TEST_CASE("M6: 1000 bodies step in < 4 ms (release)") {
  core::HeapAllocator heap;
  core::JobSystem jobs;
  REQUIRE(jobs.init(core::JobSystem::default_extra_workers(), heap));
  PhysicsWorld w;
  w.create_body(ground_desc());
  for (int i = 0; i < 1000; ++i) {
    BodyDesc d = box_desc({float(i % 25) * 1.2f - 15, 0.5f + float(i / 625) * 1.2f + float((i / 25) % 3) * 0.02f,
                           float((i / 25) % 25) * 1.2f - 15},
                          {0.4f, 0.4f, 0.4f});
    if (i % 4 == 0) {
      d.shape.type = ShapeType::Sphere;
      d.shape.radius = 0.4f;
    }
    d.position.y += float(i / 625) * 2.0f + 0.5f;  // second layer drops onto the first
    w.create_body(d);
  }
  double total = 0, worst = 0;
  int measured = 0;
  float phase[6] = {};
  for (int f = 0; f < 240; ++f) {
    const auto t0 = std::chrono::steady_clock::now();
    w.step(1.0f / 60.0f, &jobs);
    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    if (f >= 10 && f < 130) {  // the active part: falling, landing, settling
      const WorldStats st = w.stats();
      phase[0] += st.ms_pairs, phase[1] += st.ms_narrowphase, phase[2] += st.ms_islands;
      phase[3] += st.ms_velocity, phase[4] += st.ms_position, phase[5] += st.ms_other;
      total += ms;
      worst = std::max(worst, ms);
      ++measured;
    }
  }
  const double avg = total / measured;
  MESSAGE("phases (avg ms): pairs " << phase[0] / measured << ", narrowphase " << phase[1] / measured << ", islands "
                                    << phase[2] / measured << ", velocity " << phase[3] / measured << ", position "
                                    << phase[4] / measured << ", other " << phase[5] / measured);
  MESSAGE("1000 bodies: avg " << avg << " ms, worst " << worst << " ms per step (4 substeps), contacts "
                              << w.stats().contacts << ", awake " << w.stats().awake);
#if defined(NDEBUG)
  CHECK(avg < 4.0);
#endif
  jobs.shutdown();
}

TEST_CASE("M6 probe: drift by stack height" * doctest::skip(true)) {
  for (int n : {1, 2, 5, 10}) {
    PhysicsWorld w;
    w.create_body(ground_desc());
    std::vector<BodyId> stack;
    for (int i = 0; i < n; ++i) stack.push_back(w.create_body(box_desc({0, 0.5f + float(i), 0})));
    float drift = 0;
    Vec3 worst_v{0, 0, 0};
    for (int f = 0; f < 600; ++f) {
      w.step(1.0f / 60.0f);
      for (BodyId id : stack) {
        const Vec3 p = w.pose(id).position;
        drift = max(drift, std::sqrt(p.x * p.x + p.z * p.z));
      }
      if (f == 5) worst_v = w.linear_velocity(stack[0]);
    }
    const Vec3 p0 = w.pose(stack[0]).position;
    MESSAGE(n << " boxes: drift " << drift * 1000 << " mm, bottom at (" << p0.x << ", " << p0.y << ", " << p0.z
              << "), bottom v at frame 5 (" << worst_v.x << ", " << worst_v.y << ", " << worst_v.z << ")");
  }
}

TEST_CASE("M6 probe: 20-stack drift by solver settings" * doctest::skip(true)) {
  struct Cfg {
    uint32_t sub, vel, pos;
  };
  for (Cfg c : {Cfg{2, 8, 3}, Cfg{4, 8, 3}, Cfg{2, 20, 3}, Cfg{2, 8, 10}, Cfg{4, 10, 4}, Cfg{8, 6, 2}}) {
    PhysicsWorld w;
    w.settings().substeps = c.sub;
    w.settings().velocity_iterations = c.vel;
    w.settings().position_iterations = c.pos;
    w.create_body(ground_desc());
    std::vector<BodyId> stack;
    for (int i = 0; i < 20; ++i) stack.push_back(w.create_body(box_desc({0, 0.5f + float(i), 0})));
    float drift = 0;
    for (int f = 0; f < 600; ++f) {
      w.step(1.0f / 60.0f);
      for (BodyId id : stack) {
        const Vec3 p = w.pose(id).position;
        drift = max(drift, std::sqrt(p.x * p.x + p.z * p.z));
      }
    }
    MESSAGE("substeps " << c.sub << " vel " << c.vel << " pos " << c.pos << ": drift " << drift * 1000 << " mm, top y "
                        << w.pose(stack.back()).position.y << ", awake " << w.stats().awake);
  }
}

TEST_CASE("M6 probe: 1000-body step time by worker count" * doctest::skip(true)) {
  for (uint32_t workers : {0u, 3u, 5u, 7u, 12u}) {
    for (int rep = 0; rep < 2; ++rep) {
      core::HeapAllocator heap;
      core::JobSystem jobs;
      REQUIRE(jobs.init(workers, heap));
      PhysicsWorld w;
      w.create_body(ground_desc());
      for (int i = 0; i < 1000; ++i) {
        BodyDesc d = box_desc({float(i % 25) * 1.2f - 15, 0.5f + float(i / 625) * 3.2f + float((i / 25) % 3) * 0.02f + 0.5f * float(i / 625),
                               float((i / 25) % 25) * 1.2f - 15},
                              {0.4f, 0.4f, 0.4f});
        if (i % 4 == 0) {
          d.shape.type = ShapeType::Sphere;
          d.shape.radius = 0.4f;
        }
        w.create_body(d);
      }
      double total = 0;
      for (int f = 0; f < 130; ++f) {
        const auto t0 = std::chrono::steady_clock::now();
        w.step(1.0f / 60.0f, workers ? &jobs : nullptr);
        if (f >= 10) total += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
      }
      MESSAGE((workers + 1) << " threads (rep " << rep << "): avg " << total / 120 << " ms");
      jobs.shutdown();
    }
  }
}
