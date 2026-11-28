#include <doctest/doctest.h>
#include <kiln/core/jobs.h>
#include <kiln/scene/world.h>

#include <atomic>
#include <set>
#include <vector>

using namespace kiln;
using scene::Entity;
using scene::World;

namespace {
struct Position {
  float x = 0, y = 0, z = 0;
};
struct Velocity {
  float x = 0, y = 0, z = 0;
};
struct Health {
  int value = 100;
};
struct Tracked {  // non-trivial component: counts live instances
  static inline int live = 0;
  int v = 0;
  Tracked(int x = 0) : v(x) { ++live; }
  Tracked(Tracked&& o) noexcept : v(o.v) { ++live; }
  Tracked& operator=(Tracked&& o) noexcept { v = o.v; return *this; }
  ~Tracked() { --live; }
};

World make_world() {
  World w;
  w.register_component<Position>("Position");
  w.register_component<Velocity>("Velocity");
  w.register_component<Health>("Health");
  w.register_component<Tracked>("Tracked");
  return w;
}
}  // namespace

TEST_CASE("ecs: create, alive, destroy, generations") {
  World w = make_world();
  const Entity a = w.create();
  CHECK(w.alive(a));
  CHECK(w.count() == 1);
  w.destroy(a);
  CHECK_FALSE(w.alive(a));
  const Entity b = w.create();
  CHECK(b.index == a.index);  // slot reused
  CHECK(b.generation != a.generation);
  CHECK_FALSE(w.alive(a));
  CHECK(w.alive(b));
}

TEST_CASE("ecs: add, get, has, remove components") {
  World w = make_world();
  const Entity e = w.create();
  w.add(e, Position{1, 2, 3});
  CHECK(w.has<Position>(e));
  CHECK_FALSE(w.has<Velocity>(e));
  w.add(e, Velocity{4, 5, 6});
  REQUIRE(w.get<Position>(e) != nullptr);
  CHECK(w.get<Position>(e)->y == 2);  // survived the archetype move
  CHECK(w.get<Velocity>(e)->z == 6);
  w.remove<Position>(e);
  CHECK_FALSE(w.has<Position>(e));
  CHECK(w.get<Velocity>(e)->x == 4);
  CHECK(w.get<Health>(e) == nullptr);
}

TEST_CASE("ecs: create with components in one call") {
  World w = make_world();
  const Entity e = w.create(Position{1, 1, 1}, Health{50});
  CHECK(w.get<Health>(e)->value == 50);
  CHECK(w.has<Position>(e));
}

TEST_CASE("ecs: entities with the same components share an archetype") {
  World w = make_world();
  for (int i = 0; i < 10; ++i) w.create(Position{}, Velocity{});
  const size_t archetypes = w.archetype_count();
  for (int i = 0; i < 10; ++i) w.create(Position{}, Velocity{});
  CHECK(w.archetype_count() == archetypes);
  w.create(Health{});  // a combination not seen yet ({Position} already exists as a step towards {Position, Velocity})
  CHECK(w.archetype_count() == archetypes + 1);
}

TEST_CASE("ecs: swap-remove keeps other entities' data intact") {
  World w = make_world();
  std::vector<Entity> es;
  for (int i = 0; i < 100; ++i) es.push_back(w.create(Position{float(i), 0, 0}));
  for (int i = 0; i < 100; i += 3) w.destroy(es[i]);
  for (int i = 0; i < 100; ++i) {
    if (i % 3 == 0) REQUIRE_FALSE(w.alive(es[i]));
    else REQUIRE(w.get<Position>(es[i])->x == float(i));
  }
}

TEST_CASE("ecs: queries visit exactly the matching entities") {
  World w = make_world();
  for (int i = 0; i < 30; ++i) w.create(Position{float(i), 0, 0}, Velocity{1, 0, 0});
  for (int i = 0; i < 20; ++i) w.create(Position{}, Health{});
  for (int i = 0; i < 10; ++i) w.create(Velocity{});
  int both = 0, positions = 0;
  w.each<Position, Velocity>([&](Entity, Position& p, Velocity& v) {
    p.x += v.x;
    ++both;
  });
  w.each<Position>([&](Entity, Position&) { ++positions; });
  CHECK(both == 30);
  CHECK(positions == 50);
}

TEST_CASE("ecs: parallel queries cover every entity once") {
  World w = make_world();
  core::JobSystem jobs;
  core::HeapAllocator heap;
  REQUIRE(jobs.init(4, heap));
  for (int i = 0; i < 50000; ++i) w.create(Position{float(i), 0, 0}, Velocity{1, 2, 3});
  for (int i = 0; i < 1000; ++i) w.create(Position{float(i), 0, 0}, Velocity{1, 2, 3}, Health{});
  std::atomic<int> visits{0};
  w.each_parallel<Position, Velocity>(jobs, 1024, [&](Entity, Position& p, Velocity& v) {
    p.y += v.y;
    visits.fetch_add(1, std::memory_order_relaxed);
  });
  CHECK(visits == 51000);
  int wrong = 0;
  w.each<Position>([&](Entity, Position& p) { wrong += p.y != 2.0f; });
  CHECK(wrong == 0);
  jobs.shutdown();
}

TEST_CASE("ecs: non-trivial components are constructed and destroyed correctly") {
  Tracked::live = 0;
  {
    World w = make_world();
    std::vector<Entity> es;
    for (int i = 0; i < 50; ++i) es.push_back(w.create(Tracked{i}));
    CHECK(Tracked::live == 50);
    for (int i = 0; i < 50; i += 2) w.add(es[i], Position{});  // moves between archetypes
    CHECK(Tracked::live == 50);
    CHECK(w.get<Tracked>(es[10])->v == 10);
    for (int i = 0; i < 10; ++i) w.destroy(es[i]);
    CHECK(Tracked::live == 40);
    w.remove<Tracked>(es[20]);
    CHECK(Tracked::live == 39);
  }
  CHECK(Tracked::live == 0);
}

TEST_CASE("ecs: deferred commands apply after iteration") {
  World w = make_world();
  for (int i = 0; i < 10; ++i) w.create(Health{i});
  scene::Commands cmds(w);
  w.each<Health>([&](Entity e, Health& h) {
    if (h.value % 2 == 0) cmds.destroy(e);
    else cmds.add(e, Position{float(h.value), 0, 0});
  });
  CHECK(w.count() == 10);  // nothing changed yet
  cmds.apply();
  CHECK(w.count() == 5);
  int with_pos = 0;
  w.each<Health, Position>([&](Entity, Health& h, Position& p) { with_pos += p.x == float(h.value); });
  CHECK(with_pos == 5);
}

TEST_CASE("ecs: iteration order is deterministic for the same operations") {
  auto run = [] {
    World w = make_world();
    std::vector<Entity> es;
    for (int i = 0; i < 200; ++i) es.push_back(w.create(Position{float(i), 0, 0}));
    for (int i = 0; i < 200; i += 7) w.destroy(es[i]);
    for (int i = 1; i < 200; i += 5) {
      if (w.alive(es[i])) w.add(es[i], Velocity{});
    }
    std::vector<float> order;
    w.each<Position>([&](Entity, Position& p) { order.push_back(p.x); });
    return order;
  };
  CHECK(run() == run());
}

TEST_CASE("ecs: stale entities are ignored safely") {
  World w = make_world();
  const Entity e = w.create(Position{});
  w.destroy(e);
  CHECK(w.get<Position>(e) == nullptr);
  CHECK_FALSE(w.has<Position>(e));
  w.destroy(e);  // double destroy is a no-op
  CHECK(w.count() == 0);
}
