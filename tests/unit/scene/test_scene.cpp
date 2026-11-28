#include <doctest/doctest.h>
#include <kiln/core/hash.h>
#include <kiln/core/jobs.h>
#include <kiln/scene/hierarchy.h>
#include <kiln/scene/scheduler.h>
#include <kiln/scene/snapshot.h>
#include <kiln/scene/world.h>

#include <atomic>
#include <chrono>
#include <cstring>
#include <thread>
#include <algorithm>
#include <vector>

using namespace kiln;
using namespace kiln::math;
using scene::NodeId;
using scene::TransformHierarchy;

namespace {
bool near_t(const Transform& a, const Transform& b, float eps = 1e-4f) {
  return length(a.translation - b.translation) < eps && angle_between(a.rotation, b.rotation) < eps &&
         length(a.scale - b.scale) < eps;
}
Transform tr(float x, float y = 0, float z = 0, float yaw = 0) {
  return {{x, y, z}, Quat::from_axis_angle(Vec3::unit_y(), yaw), {1, 1, 1}};
}
}  // namespace

// ---- Hierarchy ---------------------------------------------------------------------------------

TEST_CASE("hierarchy: child world = parent world * child local") {
  TransformHierarchy h;
  const NodeId root = h.create(tr(10, 0, 0, kHalfPi));
  const NodeId child = h.create(tr(0, 0, -2), root);
  h.update();
  CHECK(near_t(h.world(root), tr(10, 0, 0, kHalfPi)));
  // Root yawed 90 degrees left: the child's -Z offset points along -X.
  CHECK(length(h.world(child).translation - Vec3{8, 0, 0}) < 1e-4f);
  CHECK(h.levels() == 2);
}

TEST_CASE("hierarchy: only dirty subtrees are recomputed") {
  TransformHierarchy h;
  const NodeId a = h.create(tr(0));
  const NodeId b = h.create(tr(5));
  for (int i = 0; i < 10; ++i) h.create(tr(float(i)), a);
  for (int i = 0; i < 10; ++i) h.create(tr(float(i)), b);
  h.update();
  CHECK(h.last_recomputed() == 22);
  h.update();
  CHECK(h.last_recomputed() == 0);  // nothing changed
  h.set_local(a, tr(1));
  h.update();
  CHECK(h.last_recomputed() == 11);  // a and its 10 children
}

TEST_CASE("hierarchy: deep chains accumulate correctly") {
  TransformHierarchy h;
  NodeId prev = h.create(tr(0));
  for (int i = 0; i < 100; ++i) prev = h.create(tr(1), prev);
  h.update();
  CHECK(h.world(prev).translation.x == doctest::Approx(100.0f));
  CHECK(h.levels() == 101);
}

TEST_CASE("hierarchy: reparenting keeps locals and recomputes worlds") {
  TransformHierarchy h;
  const NodeId a = h.create(tr(10));
  const NodeId b = h.create(tr(-10));
  const NodeId c = h.create(tr(1), a);
  h.update();
  CHECK(h.world(c).translation.x == doctest::Approx(11.0f));
  h.set_local(c, tr(2));
  h.set_parent(c, b);
  h.update();
  CHECK(h.world(c).translation.x == doctest::Approx(-8.0f));
  CHECK(h.parent(c) == b);
  h.set_parent(c, {});
  h.update();
  CHECK(h.world(c).translation.x == doctest::Approx(2.0f));
}

TEST_CASE("hierarchy: destroying a node destroys its subtree") {
  TransformHierarchy h;
  const NodeId root = h.create(tr(0));
  const NodeId keep = h.create(tr(3));
  const NodeId mid = h.create(tr(1), root);
  const NodeId leaf = h.create(tr(1), mid);
  h.update();
  h.destroy(root);
  CHECK_FALSE(h.alive(root));
  CHECK_FALSE(h.alive(mid));
  CHECK_FALSE(h.alive(leaf));
  CHECK(h.alive(keep));
  CHECK(h.size() == 1);
  h.update();
  CHECK(h.world(keep).translation.x == doctest::Approx(3.0f));
  const NodeId again = h.create(tr(7));
  CHECK((again.index == root.index || again.index == mid.index || again.index == leaf.index));  // freed slot reused
  CHECK_FALSE(h.alive(root));  // stale handles stay dead
  CHECK_FALSE(h.alive(leaf));
  CHECK(h.alive(again));
}

TEST_CASE("hierarchy: interpolation between fixed steps") {
  TransformHierarchy h;
  const NodeId n = h.create(tr(0));
  h.update();
  h.begin_step();
  h.set_local(n, tr(10, 0, 0, 1.0f));
  h.update();
  const Transform mid = h.interpolated(n, 0.5f);
  CHECK(mid.translation.x == doctest::Approx(5.0f));
  CHECK(angle_between(mid.rotation, Quat::identity()) == doctest::Approx(0.5f).epsilon(1e-3));
  CHECK(near_t(h.interpolated(n, 1.0f), h.world(n)));
}

TEST_CASE("hierarchy: parallel update gives bit-identical results to serial") {
  core::HeapAllocator heap;
  core::JobSystem jobs;
  REQUIRE(jobs.init(4, heap));
  auto build = [](TransformHierarchy& h) {
    for (int r = 0; r < 1000; ++r) {
      const NodeId root = h.create(tr(float(r), 0, 0, r * 0.01f));
      for (int c = 0; c < 9; ++c) h.create(tr(0, float(c), 1, c * 0.1f), root);
    }
  };
  TransformHierarchy serial, parallel;
  build(serial);
  build(parallel);
  serial.update(nullptr);
  parallel.update(&jobs);
  for (uint32_t i = 0; i < 10000; ++i) {
    const NodeId id{i, 1};
    REQUIRE(std::memcmp(&serial.world(id), &parallel.world(id), sizeof(Transform)) == 0);
  }
  jobs.shutdown();
}

// ---- Scheduler ---------------------------------------------------------------------------------

namespace {
struct A {
  int v = 0;
};
struct B {
  int v = 0;
};
struct C {
  int v = 0;
};
void noop_system(scene::SystemContext&) {}
}  // namespace

TEST_CASE("scheduler: non-conflicting systems share a stage, conflicts are ordered") {
  scene::World w;
  w.register_component<A>("A");
  w.register_component<B>("B");
  w.register_component<C>("C");
  scene::Scheduler s;
  const uint32_t writeA = s.add({"writeA", 0, scene::sig<A>(w), &noop_system});
  const uint32_t writeB = s.add({"writeB", 0, scene::sig<B>(w), &noop_system});
  const uint32_t readA = s.add({"readA", scene::sig<A>(w), scene::sig<C>(w), &noop_system});
  const uint32_t readB = s.add({"readB", scene::sig<B>(w), 0, &noop_system});
  const uint32_t writeAagain = s.add({"writeA2", 0, scene::sig<A>(w), &noop_system});
  s.build();
  CHECK(s.stage_of(writeA) == 0);
  CHECK(s.stage_of(writeB) == 0);       // different components: parallel
  CHECK(s.stage_of(readA) == 1);        // after writeA
  CHECK(s.stage_of(readB) == 1);        // after writeB, parallel with readA
  CHECK(s.stage_of(writeAagain) == 2);  // after readA (write-after-read)
  CHECK(s.stage_count() == 3);
}

TEST_CASE("scheduler: running matches sequential declaration order") {
  scene::World w;
  w.register_component<A>("A");
  w.register_component<B>("B");
  for (int i = 0; i < 1000; ++i) w.create(A{i}, B{0});
  core::HeapAllocator heap;
  core::JobSystem jobs;
  REQUIRE(jobs.init(4, heap));
  scene::Scheduler s;
  s.add({"double A", 0, scene::sig<A>(w), [](scene::SystemContext& c) {
           c.world.each_parallel<A>(c.jobs, 64, [](scene::Entity, A& a) { a.v *= 2; });
         }});
  s.add({"B = A + 1", scene::sig<A>(w), scene::sig<B>(w), [](scene::SystemContext& c) {
           c.world.each<A, B>([](scene::Entity, A& a, B& b) { b.v = a.v + 1; });
         }});
  s.run(w, jobs, 1.0f / 60.0f);
  int wrong = 0, i = 0;
  w.each<A, B>([&](scene::Entity, A& a, B& b) { wrong += (a.v != i * 2 || b.v != i * 2 + 1); ++i; });
  CHECK(wrong == 0);
  jobs.shutdown();
}

// ---- Snapshot + clock --------------------------------------------------------------------------

TEST_CASE("triple buffer: the reader always sees a complete, newest frame") {
  struct Frame {
    uint64_t id = 0;
    uint64_t values[64] = {};
  };
  scene::TripleBuffer<Frame> buf;
  std::atomic<bool> done{false};
  std::atomic<int> torn{0}, backwards{0};
  std::thread reader([&] {
    uint64_t last = 0;
    while (!done.load()) {
      const Frame& f = buf.read_latest();
      for (uint64_t v : f.values) torn += v != f.id;
      backwards += f.id < last;
      last = f.id;
    }
  });
  for (uint64_t frame = 1; frame <= 200000; ++frame) {
    Frame& f = buf.write_buffer();
    f.id = frame;
    for (uint64_t& v : f.values) v = frame;
    buf.publish();
  }
  done = true;
  reader.join();
  CHECK(torn == 0);
  CHECK(backwards == 0);
  CHECK(buf.read_latest().id == 200000);
}

TEST_CASE("fixed step clock: whole steps, alpha remainder, spiral guard") {
  scene::FixedStepClock clock(0.01, 4);
  CHECK(clock.advance(0.025) == 2);
  CHECK(clock.alpha() == doctest::Approx(0.5f));
  CHECK(clock.advance(0.004) == 0);
  CHECK(clock.advance(0.001) == 1);  // 0.005 + 0.005 = one step
  CHECK(clock.alpha() == doctest::Approx(0.0f).epsilon(1e-6));
  CHECK(clock.advance(1.0) == 4);    // capped
  CHECK(clock.dropped_seconds() > 0.9);
  CHECK(clock.alpha() < 1.0f);
  CHECK(clock.total_steps() == 7);
}

// ---- M4 done-when ------------------------------------------------------------------------------

namespace {
struct TransformNode {
  NodeId node;
};
struct Spin {
  float speed = 0;
  float phase = 0;
};

struct Sim {
  scene::World world;
  TransformHierarchy hierarchy;
  explicit Sim(int roots, int children_per_root) {
    world.register_component<TransformNode>("TransformNode");
    world.register_component<Spin>("Spin");
    uint32_t seed = 12345;
    auto rnd = [&] { return (seed = seed * 1664525u + 1013904223u) / 4294967296.0f; };
    for (int r = 0; r < roots; ++r) {
      const NodeId root = hierarchy.create(tr(rnd() * 100, 0, rnd() * 100));
      world.create(TransformNode{root}, Spin{rnd() * 2 - 1, rnd() * 6});
      for (int c = 0; c < children_per_root; ++c) {
        const NodeId child = hierarchy.create(tr(rnd() * 2, rnd(), rnd() * 2), root);
        world.create(TransformNode{child}, Spin{rnd() * 4 - 2, rnd() * 6});
      }
    }
  }
  // One frame: every entity spins and bobs (writes its local transform), then the hierarchy updates.
  void step(core::JobSystem& jobs, float dt) {
    hierarchy.begin_step();
    world.each_parallel<TransformNode, Spin>(jobs, 2048, [&](scene::Entity, TransformNode& n, Spin& s) {
      s.phase += s.speed * dt;
      Transform t = hierarchy.local(n.node);
      t.rotation = Quat::from_axis_angle(Vec3::unit_y(), s.phase);
      t.translation.y = std::sin(s.phase) * 0.1f;
      hierarchy.set_local(n.node, t);
    });
    hierarchy.update(&jobs);
  }
  uint64_t hash() {
    uint64_t h = 0;
    world.each<TransformNode>([&](scene::Entity, TransformNode& n) {
      h = core::hash_combine(h, core::xxh64(&hierarchy.world(n.node), sizeof(Transform), 0));
    });
    return h;
  }
};
}  // namespace

TEST_CASE("M4: 100k transformed entities update in < 2 ms (release)") {
  core::HeapAllocator heap;
  core::JobSystem jobs;
  REQUIRE(jobs.init(core::JobSystem::default_extra_workers(), heap));
  Sim sim(10000, 9);  // 100,000 entities: 10k roots x 9 children
  REQUIRE(sim.world.count() == 100000);
  for (int i = 0; i < 10; ++i) sim.step(jobs, 1.0f / 60.0f);  // warm-up
  constexpr int kFrames = 200;
  double total = 0, worst = 0;
  for (int i = 0; i < kFrames; ++i) {
    const auto t0 = std::chrono::steady_clock::now();
    sim.step(jobs, 1.0f / 60.0f);
    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    total += ms;
    worst = ms > worst ? ms : worst;
  }
  const double avg = total / kFrames;
  MESSAGE("100k entities, " << jobs.worker_count() << " threads: avg " << avg << " ms, worst " << worst << " ms per frame");
  CHECK(sim.hierarchy.last_recomputed() == 100000);
#if defined(NDEBUG)
  CHECK(avg < 2.0);
#endif
  jobs.shutdown();
}

TEST_CASE("M4 perf probe: frame-time percentiles by worker count" * doctest::skip(true)) {
  core::HeapAllocator heap;
  for (uint32_t workers : {15u, 11u, 7u, 3u}) {
    core::JobSystem jobs;
    REQUIRE(jobs.init(workers, heap));
    Sim sim(10000, 9);
    for (int i = 0; i < 20; ++i) sim.step(jobs, 1.0f / 60.0f);
    std::vector<double> t;
    for (int i = 0; i < 1000; ++i) {
      const auto t0 = std::chrono::steady_clock::now();
      sim.step(jobs, 1.0f / 60.0f);
      t.push_back(std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count());
    }
    std::sort(t.begin(), t.end());
    MESSAGE((workers + 1) << " threads: p50 " << t[500] << " p95 " << t[950] << " p99 " << t[990] << " max " << t[999] << " ms");
    jobs.shutdown();
  }
}

TEST_CASE("M4: determinism, same inputs give identical transforms over 1000 frames") {
  core::HeapAllocator heap;
  uint64_t hashes[2];
  const uint32_t workers[2] = {1, 7};  // different thread counts must not change results
  for (int run = 0; run < 2; ++run) {
    core::JobSystem jobs;
    REQUIRE(jobs.init(workers[run], heap));
    Sim sim(500, 9);
    for (int f = 0; f < 1000; ++f) sim.step(jobs, 1.0f / 60.0f);
    hashes[run] = sim.hash();
    jobs.shutdown();
  }
  MESSAGE("transform hash after 1000 frames: " << hashes[0] << " / " << hashes[1]);
  CHECK(hashes[0] == hashes[1]);
}
