#include <kiln/core/assert.h>
#include <kiln/core/hash.h>
#include <kiln/physics/world.h>

#include "world_internal.h"

#include <tracy/Tracy.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <new>

namespace kiln::physics {

using namespace math;

namespace {
struct PhaseTimer {
  std::chrono::steady_clock::time_point t0 = std::chrono::steady_clock::now();
  float lap() {
    const auto now = std::chrono::steady_clock::now();
    const float ms = std::chrono::duration<float, std::milli>(now - t0).count();
    t0 = now;
    return ms;
  }
};
// Islands per job: about 4 jobs per thread, so many tiny islands don't drown in job overhead.
// Results don't depend on the batch size (islands are independent).
uint32_t island_batch(uint32_t islands, const core::JobSystem* jobs) {
  const uint32_t per = islands / (jobs->worker_count() * 4);
  return per < 1 ? 1 : per;
}
uint64_t pair_key(uint32_t a, uint32_t b, uint32_t tri) { return core::hash_combine(core::hash_combine(a, b), tri); }
}  // namespace

PhysicsWorld::PhysicsWorld(core::Allocator& a)
    : alloc_(&a), free_bodies_(a), hulls_(a), tree_(a), cache_index_(a), island_bodies_(a), island_contacts_(a),
      free_joints_(a), island_joints_(a), no_collide_(a), union_parent_(a), island_of_root_(a) {
  joints_ = new_array<Joint>(a);
  bodies_ = new_array<Body>(a);
  pairs_ = new_array<Pair>(a);
  contacts_ = new_array<Contact>(a);
  previous_contacts_ = new_array<Contact>(a);
  islands_ = new_array<Island>(a);
}

PhysicsWorld::~PhysicsWorld() {
  for (core::Array<Vec3>* h : hulls_) delete_array(*alloc_, h);
  delete_array(*alloc_, bodies_);
  delete_array(*alloc_, pairs_);
  delete_array(*alloc_, contacts_);
  delete_array(*alloc_, previous_contacts_);
  delete_array(*alloc_, islands_);
  delete_array(*alloc_, joints_);
}

// ---- bodies ------------------------------------------------------------------------------------

BodyId PhysicsWorld::create_body(const BodyDesc& d) {
  uint32_t index;
  if (!free_bodies_.empty()) {
    index = free_bodies_.back();
    free_bodies_.pop_back();
  } else {
    index = static_cast<uint32_t>(bodies_->size());
    bodies_->push_back(Body{});
  }
  Body& b = (*bodies_)[index];
  const uint32_t gen = b.generation;
  b = Body{};
  b.generation = gen;
  b.alive = true;
  b.motion = d.shape.type == ShapeType::TriangleMesh ? MotionType::Static : d.motion;
  b.shape = d.shape.type;
  b.radius = d.shape.radius;
  b.half_height = d.shape.half_height;
  b.half_extents = d.shape.half_extents;
  b.mesh = d.shape.mesh;
  if (d.shape.type == ShapeType::ConvexHull) {
    core::Array<Vec3>* pts = new_array<Vec3>(*alloc_);
    for (uint32_t i = 0; i < d.shape.hull_count; ++i) pts->push_back(d.shape.hull_points[i]);
    b.hull = static_cast<int32_t>(hulls_.size());
    hulls_.push_back(pts);
  }
  b.pose = {d.position, normalize(d.rotation)};
  b.friction = d.friction;
  b.restitution = d.restitution;
  b.lin_damp = d.linear_damping;
  b.ang_damp = d.angular_damping;
  b.layer = d.layer;
  b.mask = d.mask;
  b.ccd = d.ccd;
  b.allow_sleep = d.allow_sleep;
  b.user = d.user_data;
  if (b.motion != MotionType::Static) {
    b.v = d.linear_velocity;
    b.w = d.angular_velocity;
  }
  if (b.motion == MotionType::Dynamic) {
    b.mass = d.mass;
    b.inv_mass = 1.0f / d.mass;
    switch (b.shape) {
      case ShapeType::Sphere: b.inertia_local = inertia_sphere(d.mass, b.radius); break;
      case ShapeType::Capsule: b.inertia_local = inertia_capsule(d.mass, b.half_height, b.radius); break;
      case ShapeType::Box: b.inertia_local = inertia_box(d.mass, b.half_extents); break;
      default: {  // hull: inertia of its bounding box (fine for props)
        AABB box = AABB::empty();
        for (const Vec3& p : *hulls_[static_cast<size_t>(b.hull)]) box.expand(p);
        b.inertia_local = inertia_box(d.mass, box.extents());
      }
    }
    b.inv_inertia_local = {1.0f / b.inertia_local.x, 1.0f / b.inertia_local.y, 1.0f / b.inertia_local.z};
    b.inv_inertia_world = world_inv_inertia(b.pose.rotation, b.inv_inertia_local);
  }
  b.proxy = tree_.create(body_aabb(b), index);
  return {index, b.generation};
}

void PhysicsWorld::destroy_body(BodyId id) {
  if (!alive(id)) return;
  Body& b = (*bodies_)[id.index];
  tree_.destroy(b.proxy);
  b.alive = false;
  if (++b.generation == 0) b.generation = 1;
  free_bodies_.push_back(id.index);
}

bool PhysicsWorld::alive(BodyId id) const {
  return id.index < bodies_->size() && (*bodies_)[id.index].alive && (*bodies_)[id.index].generation == id.generation;
}

Pose PhysicsWorld::pose(BodyId id) const { return (*bodies_)[id.index].pose; }
Vec3 PhysicsWorld::linear_velocity(BodyId id) const { return (*bodies_)[id.index].v; }
Vec3 PhysicsWorld::angular_velocity(BodyId id) const { return (*bodies_)[id.index].w; }
bool PhysicsWorld::awake(BodyId id) const { return (*bodies_)[id.index].awake; }
float PhysicsWorld::mass(BodyId id) const { return (*bodies_)[id.index].mass; }

void PhysicsWorld::set_pose(BodyId id, const Pose& p) {
  Body& b = (*bodies_)[id.index];
  b.pose = p;
  if (b.dynamic()) b.inv_inertia_world = world_inv_inertia(p.rotation, b.inv_inertia_local);
  tree_.move(b.proxy, body_aabb(b), 0.05f, Vec3{0, 0, 0});
  wake(id);
}

void PhysicsWorld::set_velocity(BodyId id, Vec3 lin, Vec3 ang) {
  Body& b = (*bodies_)[id.index];
  b.v = lin;
  b.w = ang;
  wake(id);
}

void PhysicsWorld::apply_impulse(BodyId id, Vec3 impulse, Vec3 point) {
  Body& b = (*bodies_)[id.index];
  if (!b.dynamic()) return;
  b.v += impulse * b.inv_mass;
  b.w += b.inv_inertia_world * cross(point - b.pose.position, impulse);
  wake(id);
}

void PhysicsWorld::wake(BodyId id) { wake_island_of(id.index); }

void PhysicsWorld::set_drive(BodyId id, const BodyDrive& drive) {
  Body& b = (*bodies_)[id.index];
  if (!b.dynamic()) return;
  b.driven = true;
  b.drive = drive;
  wake(id);
}

void PhysicsWorld::clear_drive(BodyId id) { (*bodies_)[id.index].driven = false; }
bool PhysicsWorld::driven(BodyId id) const { return (*bodies_)[id.index].driven; }

void PhysicsWorld::wake_island_of(uint32_t body) {
  (*bodies_)[body].awake = true;
  (*bodies_)[body].sleep_timer = 0;
}

ConvexRef PhysicsWorld::convex(const Body& b) const {
  ConvexRef c;
  c.type = b.shape;
  c.pose = b.pose;
  switch (b.shape) {
    case ShapeType::Sphere: c.radius = b.radius; break;
    case ShapeType::Capsule:
      c.radius = b.radius;
      c.half_height = b.half_height;
      break;
    case ShapeType::Box: c.half_extents = b.half_extents; break;
    case ShapeType::ConvexHull:
      c.points = hulls_[static_cast<size_t>(b.hull)]->data();
      c.point_count = static_cast<uint32_t>(hulls_[static_cast<size_t>(b.hull)]->size());
      break;
    case ShapeType::TriangleMesh: break;  // one triangle at a time, see collide_pair
  }
  return c;
}

AABB PhysicsWorld::body_aabb(const Body& b) const {
  switch (b.shape) {
    case ShapeType::Sphere: return {b.pose.position - Vec3::splat(b.radius), b.pose.position + Vec3::splat(b.radius)};
    case ShapeType::Capsule: {
      const Vec3 e = abs(b.pose.dir_to_world(Vec3::unit_y())) * b.half_height + Vec3::splat(b.radius);
      return {b.pose.position - e, b.pose.position + e};
    }
    case ShapeType::Box: {
      const AABB r = transform(AABB{-b.half_extents, b.half_extents}, Mat4::rotation(b.pose.rotation));
      return {r.min + b.pose.position, r.max + b.pose.position};
    }
    case ShapeType::ConvexHull: {
      AABB box = AABB::empty();
      for (const Vec3& p : *hulls_[static_cast<size_t>(b.hull)]) box.expand(b.pose.to_world(p));
      return box;
    }
    case ShapeType::TriangleMesh:
      return transform(b.mesh->bounds(), Mat4::translation(b.pose.position) * Mat4::rotation(b.pose.rotation));
  }
  return {b.pose.position, b.pose.position};
}

bool PhysicsWorld::should_collide(const Body& a, const Body& b) const {
  if (!a.dynamic() && !b.dynamic()) return false;
  return (a.mask & (1u << b.layer)) && (b.mask & (1u << a.layer));
}

// ---- step --------------------------------------------------------------------------------------

void PhysicsWorld::step(float dt, core::JobSystem* jobs) {
  ZoneScoped;
  stats_.ccd_clamps = 0;
  stats_.ms_pairs = stats_.ms_narrowphase = stats_.ms_islands = stats_.ms_velocity = stats_.ms_position = stats_.ms_other = 0;
  const uint32_t n = settings_.substeps == 0 ? 1 : settings_.substeps;
  const float h = dt / static_cast<float>(n);
  // Pairs once per step: fat boxes already include a margin plus each body's predicted motion, so
  // the pair list holds for the whole step. Narrowphase still runs every substep (fresh contacts).
  PhaseTimer timer;
  find_pairs();
  stats_.ms_pairs += timer.lap();
  for (uint32_t i = 0; i < n; ++i) substep(h, jobs);
  timer.lap();
  update_sleep(dt);
  for (uint32_t i = 0; i < bodies_->size(); ++i) {  // refresh the broadphase for moved bodies
    Body& b = (*bodies_)[i];
    if (!b.alive || b.motion == MotionType::Static || !b.awake) continue;
    tree_.move(b.proxy, body_aabb(b), 0.05f, b.v * dt);
  }
  stats_.ms_other += timer.lap();
  stats_.bodies = 0;
  stats_.awake = 0;
  for (const Body& b : *bodies_) {
    if (!b.alive) continue;
    ++stats_.bodies;
    stats_.awake += (b.dynamic() && b.awake) ? 1u : 0u;
  }
}

void PhysicsWorld::substep(float dt, core::JobSystem* jobs) {
  PhaseTimer timer;
  narrowphase(jobs);
  stats_.ms_narrowphase += timer.lap();
  build_islands();
  stats_.ms_islands += timer.lap();
  integrate_velocities(dt);
  const uint32_t islands = static_cast<uint32_t>(islands_->size());
  {
    ZoneScopedN("Solve velocities");
    auto solve = [&](uint32_t begin, uint32_t end) {
      for (uint32_t i = begin; i < end; ++i) solve_island((*islands_)[i], dt);
    };
    if (jobs && islands > 1) jobs->parallel_for(islands, island_batch(islands, jobs), solve);
    else solve(0, islands);
  }
  stats_.ms_velocity += timer.lap();
  continuous(dt);
  integrate_positions(dt);
  {
    ZoneScopedN("Solve positions");
    auto solve = [&](uint32_t begin, uint32_t end) {
      for (uint32_t i = begin; i < end; ++i) solve_positions((*islands_)[i]);
    };
    if (jobs && islands > 1) jobs->parallel_for(islands, island_batch(islands, jobs), solve);
    else solve(0, islands);
  }
  for (Body& b : *bodies_) {
    if (b.alive && b.dynamic() && b.awake) b.inv_inertia_world = world_inv_inertia(b.pose.rotation, b.inv_inertia_local);
  }
  stats_.ms_position += timer.lap();
}

void PhysicsWorld::find_pairs() {
  ZoneScoped;
  pairs_->clear();
  for (uint32_t i = 0; i < bodies_->size(); ++i) {
    const Body& bi = (*bodies_)[i];
    if (!bi.alive || !bi.dynamic() || !bi.awake) continue;
    tree_.query(tree_.fat_box(bi.proxy), [&](uint32_t proxy) {
      const uint32_t j = tree_.user(proxy);
      if (j == i) return true;
      const Body& bj = (*bodies_)[j];
      if (bj.dynamic() && bj.awake && j < i) return true;  // the other body creates this pair
      if (!should_collide(bi, bj) || ignored_pair(i, j)) return true;
      const uint32_t a = i < j ? i : j, b = i < j ? j : i;
      const Body& A = (*bodies_)[a];
      const Body& B = (*bodies_)[b];
      const bool mesh_a = A.shape == ShapeType::TriangleMesh;
      if (mesh_a || B.shape == ShapeType::TriangleMesh) {
        const Body& mesh = mesh_a ? A : B;
        const Body& other = mesh_a ? B : A;
        const Mat4 to_mesh = inverse_affine(Mat4::translation(mesh.pose.position) * Mat4::rotation(mesh.pose.rotation));
        AABB local = transform(body_aabb(other), to_mesh);
        local.min -= Vec3::splat(settings_.contact_margin);
        local.max += Vec3::splat(settings_.contact_margin);
        mesh.mesh->query(local, [&](uint32_t t) {
          Pair p{};
          p.a = a;
          p.b = b;
          p.triangle = t;
          p.key = pair_key(a, b, t);
          mesh.mesh->triangle(t, p.tri);
          pairs_->push_back(p);
        });
      } else {
        Pair p{};
        p.a = a;
        p.b = b;
        p.triangle = ~0u;
        p.key = pair_key(a, b, ~0u);
        pairs_->push_back(p);
      }
      return true;
    });
  }
  std::sort(pairs_->begin(), pairs_->end(), [](const Pair& x, const Pair& y) {
    if (x.a != y.a) return x.a < y.a;
    if (x.b != y.b) return x.b < y.b;
    return x.triangle < y.triangle;
  });
  stats_.pairs = static_cast<uint32_t>(pairs_->size());
}

void PhysicsWorld::collide_pair(Pair& p) {
  const Body& A = (*bodies_)[p.a];
  const Body& B = (*bodies_)[p.b];
  ConvexRef ca = convex(A), cb = convex(B);
  if (A.shape == ShapeType::TriangleMesh) {
    ca.points = p.tri;
    ca.point_count = 3;
  }
  if (B.shape == ShapeType::TriangleMesh) {
    cb.points = p.tri;
    cb.point_count = 3;
  }
  const bool ra = A.shape == ShapeType::Sphere || A.shape == ShapeType::Capsule;
  const bool rb = B.shape == ShapeType::Sphere || B.shape == ShapeType::Capsule;
  p.accumulate = !(ra && rb) && !(A.shape == ShapeType::Box && B.shape == ShapeType::Box);
  if (!collide(ca, cb, settings_.contact_margin, p.manifold)) p.manifold.count = 0;
}

void PhysicsWorld::narrowphase(core::JobSystem* jobs) {
  ZoneScoped;
  auto run = [&](uint32_t begin, uint32_t end) {
    for (uint32_t i = begin; i < end; ++i) collide_pair((*pairs_)[i]);
  };
  if (jobs && pairs_->size() > 64) jobs->parallel_for(static_cast<uint32_t>(pairs_->size()), 32, run);
  else run(0, static_cast<uint32_t>(pairs_->size()));

  // Flatten into contacts (serially, in pair order: deterministic). Match last step's points for
  // warm starting; single-point manifolds also keep still-valid old points (persistence).
  core::Array<Contact>* swap = previous_contacts_;
  previous_contacts_ = contacts_;
  contacts_ = swap;
  contacts_->clear();
  cache_index_.clear();
  for (uint32_t i = 0; i < previous_contacts_->size(); ++i) {
    const uint64_t key = (*previous_contacts_)[i].key;
    if (!cache_index_.contains(key)) cache_index_.insert(key, i);
  }
  for (uint32_t pi = 0; pi < pairs_->size(); ++pi) {
    Pair& p = (*pairs_)[pi];
    p.first_contact = static_cast<uint32_t>(contacts_->size());
    p.contact_count = 0;
    const Body& A = (*bodies_)[p.a];
    const Body& B = (*bodies_)[p.b];
    Manifold& m = p.manifold;
    const uint32_t* prev_start = cache_index_.find(p.key);
    if (p.accumulate && m.count > 0 && prev_start != nullptr) {
      for (uint32_t k = *prev_start; k < previous_contacts_->size() && (*previous_contacts_)[k].key == p.key && m.count < 4; ++k) {
        const Contact& old = (*previous_contacts_)[k];
        const Vec3 pa = A.pose.to_world(old.la), pb = B.pose.to_world(old.lb);
        const float sep = dot(pb - pa, m.normal);
        const Vec3 drift = (pb - pa) - m.normal * sep;
        if (sep > settings_.contact_margin * 2 || length_sq(drift) > 0.02f * 0.02f) continue;
        bool dup = false;
        for (uint32_t q = 0; q < m.count; ++q) dup = dup || length_sq(m.points[q].position_b - pb) < 0.01f * 0.01f;
        if (!dup) m.points[m.count++] = {pa, pb, sep, old.feature + 1000u};
      }
    }
    for (uint32_t k = 0; k < m.count; ++k) {
      const ContactPoint& cp = m.points[k];
      Contact c{};
      c.key = p.key;
      c.a = p.a;
      c.b = p.b;
      c.feature = cp.feature;
      c.normal = m.normal;
      c.la = A.pose.to_local(cp.position_a);
      c.lb = B.pose.to_local(cp.position_b);
      c.separation = cp.separation;
      c.friction = std::sqrt(A.friction * B.friction);
      if (prev_start != nullptr) {
        // Warm start from the old point at the same place on both bodies (within 2 cm). Matching by
        // position, not by clip-feature ids, avoids re-applying an impulse at the wrong corner.
        float best = 0.02f * 0.02f;
        for (uint32_t q = *prev_start; q < previous_contacts_->size() && (*previous_contacts_)[q].key == p.key; ++q) {
          const Contact& old = (*previous_contacts_)[q];
          const float dd = length_sq(old.lb - c.lb) + length_sq(old.la - c.la);
          if (dd < best) {
            c.normal_impulse = old.normal_impulse;
            c.tangent_impulse[0] = old.tangent_impulse[0];
            c.tangent_impulse[1] = old.tangent_impulse[1];
            best = dd;
          }
        }
      }
      contacts_->push_back(c);
      ++p.contact_count;
    }
  }
  stats_.contacts = static_cast<uint32_t>(contacts_->size());
}

void PhysicsWorld::build_islands() {
  ZoneScoped;
  const uint32_t n = static_cast<uint32_t>(bodies_->size());
  core::Array<uint32_t>& parent = union_parent_;
  parent.resize(n);
  for (uint32_t i = 0; i < n; ++i) parent[i] = i;
  auto find = [&](uint32_t x) {
    while (parent[x] != x) x = parent[x] = parent[parent[x]];
    return x;
  };
  for (const Contact& c : *contacts_) {
    // Every contact between two dynamic bodies joins their islands, however far apart the points
    // are: a contact solved in one island must never touch a body owned by another island, or
    // two threads would write the same body (a data race that breaks determinism).
    Body& A = (*bodies_)[c.a];
    Body& B = (*bodies_)[c.b];
    if (!A.dynamic() || !B.dynamic()) continue;  // static/kinematic bodies don't join islands
    if (A.awake && !B.awake) wake_island_of(c.b);
    if (B.awake && !A.awake) wake_island_of(c.a);
    const uint32_t ra = find(c.a), rb = find(c.b);
    if (ra != rb) parent[ra > rb ? ra : rb] = ra < rb ? ra : rb;  // smaller index is the root
  }
  for (Joint& j : *joints_) {
    if (!j.alive) continue;
    Body& A = (*bodies_)[j.a];
    Body& B = (*bodies_)[j.b];
    // Motor-driven joints keep their bodies awake (an active ragdoll never falls asleep mid-pose).
    if (j.desc.motor != MotorMode::Off) {
      if (A.dynamic()) wake_island_of(j.a);
      if (B.dynamic()) wake_island_of(j.b);
    }
    if (!A.dynamic() || !B.dynamic()) continue;
    if (A.awake && !B.awake) wake_island_of(j.b);
    if (B.awake && !A.awake) wake_island_of(j.a);
    const uint32_t ra = find(j.a), rb = find(j.b);
    if (ra != rb) parent[ra > rb ? ra : rb] = ra < rb ? ra : rb;
  }
  // Islands numbered by their smallest body; bodies and contacts grouped by counting sort.
  core::Array<uint32_t>& island_of_root = island_of_root_;
  island_of_root.resize(n);
  for (uint32_t i = 0; i < n; ++i) island_of_root[i] = ~0u;
  islands_->clear();
  for (uint32_t i = 0; i < n; ++i) {
    Body& b = (*bodies_)[i];
    b.island = ~0u;
    if (!b.alive || !b.dynamic() || !b.awake) continue;
    const uint32_t r = find(i);
    if (island_of_root[r] == ~0u) {
      island_of_root[r] = static_cast<uint32_t>(islands_->size());
      islands_->push_back({0, 0, 0, 0, 0, 0});
    }
    b.island = island_of_root[r];
    ++(*islands_)[b.island].body_count;
  }
  uint32_t offset = 0;
  for (Island& is : *islands_) {
    is.first_body = offset;
    offset += is.body_count;
    is.body_count = 0;
  }
  island_bodies_.resize(offset);
  for (uint32_t i = 0; i < n; ++i) {
    const Body& b = (*bodies_)[i];
    if (b.island == ~0u) continue;
    Island& is = (*islands_)[b.island];
    island_bodies_[is.first_body + is.body_count++] = i;
  }
  auto island_of = [&](const Contact& c) {
    const uint32_t ia = (*bodies_)[c.a].island;
    return ia != ~0u ? ia : (*bodies_)[c.b].island;
  };
  for (const Contact& c : *contacts_) {
    const uint32_t isl = island_of(c);
    if (isl != ~0u) ++(*islands_)[isl].contact_count;
  }
  offset = 0;
  for (Island& is : *islands_) {
    is.first_contact = offset;
    offset += is.contact_count;
    is.contact_count = 0;
  }
  island_contacts_.resize(offset);
  for (uint32_t ci = 0; ci < contacts_->size(); ++ci) {
    const uint32_t isl = island_of((*contacts_)[ci]);
    if (isl == ~0u) continue;
    Island& is = (*islands_)[isl];
    island_contacts_[is.first_contact + is.contact_count++] = ci;
  }
  // Joints grouped per island the same way.
  auto joint_island = [&](const Joint& j) {
    const uint32_t ia = (*bodies_)[j.a].island;
    return ia != ~0u ? ia : (*bodies_)[j.b].island;
  };
  for (const Joint& j : *joints_) {
    if (!j.alive) continue;
    const uint32_t isl = joint_island(j);
    if (isl != ~0u) ++(*islands_)[isl].joint_count;
  }
  offset = 0;
  for (Island& is : *islands_) {
    is.first_joint = offset;
    offset += is.joint_count;
    is.joint_count = 0;
  }
  island_joints_.resize(offset);
  for (uint32_t ji = 0; ji < joints_->size(); ++ji) {
    const Joint& j = (*joints_)[ji];
    if (!j.alive) continue;
    const uint32_t isl = joint_island(j);
    if (isl == ~0u) continue;
    Island& is = (*islands_)[isl];
    island_joints_[is.first_joint + is.joint_count++] = ji;
  }
  stats_.islands = static_cast<uint32_t>(islands_->size());
}

void PhysicsWorld::integrate_velocities(float dt) {
  for (Body& b : *bodies_) {
    if (!b.alive || !b.dynamic() || !b.awake) continue;
    b.v += settings_.gravity * dt;
    b.v *= 1.0f / (1.0f + dt * b.lin_damp);
    b.w *= 1.0f / (1.0f + dt * b.ang_damp);
    b.ccd_fraction = 1.0f;
  }
}

void PhysicsWorld::solve_island(const Island& is, float dt) {
  const float inv_dt = 1.0f / dt;
  for (uint32_t k = 0; k < is.joint_count; ++k) prepare_joint((*joints_)[island_joints_[is.first_joint + k]], dt);
  for (uint32_t k = 0; k < is.contact_count; ++k) {  // prepare + warm start
    Contact& c = (*contacts_)[island_contacts_[is.first_contact + k]];
    Body& A = (*bodies_)[c.a];
    Body& B = (*bodies_)[c.b];
    const Vec3 pa = A.pose.to_world(c.la), pb = B.pose.to_world(c.lb);
    c.separation = dot(pb - pa, c.normal);  // re-measured every substep
    const Vec3 mid = (pa + pb) * 0.5f;
    c.ra = mid - A.pose.position;
    c.rb = mid - B.pose.position;
    c.t1 = any_orthogonal(c.normal);
    c.t2 = cross(c.normal, c.t1);
    auto eff_mass = [&](Vec3 dir) {
      const Vec3 ca = cross(c.ra, dir), cb = cross(c.rb, dir);
      const float k_ = A.inv_mass + B.inv_mass + dot(ca, A.inv_inertia_world * ca) + dot(cb, B.inv_inertia_world * cb);
      return k_ > 0 ? 1.0f / k_ : 0.0f;
    };
    c.normal_mass = eff_mass(c.normal);
    c.tangent_mass[0] = eff_mass(c.t1);
    c.tangent_mass[1] = eff_mass(c.t2);
    const Vec3 dv = B.v + cross(B.w, c.rb) - A.v - cross(A.w, c.ra);
    const float vn = dot(dv, c.normal);
    const float e = max(A.restitution, B.restitution);
    c.restitution_bias = vn < -settings_.restitution_threshold ? -e * vn : 0.0f;
    const Vec3 P = c.normal * c.normal_impulse + c.t1 * c.tangent_impulse[0] + c.t2 * c.tangent_impulse[1];
    A.v -= P * A.inv_mass;
    A.w -= A.inv_inertia_world * cross(c.ra, P);
    B.v += P * B.inv_mass;
    B.w += B.inv_inertia_world * cross(c.rb, P);
  }
  // Body drives: target velocities from the pose error, effective masses per world axis.
  bool any_drive = false;
  for (uint32_t k = 0; k < is.body_count; ++k) {
    Body& b = (*bodies_)[island_bodies_[is.first_body + k]];
    if (!b.driven) continue;
    any_drive = true;
    const BodyDrive& d = b.drive;
    b.drive_v = d.target_velocity + (d.target.position - b.pose.position) * d.linear_stiffness;
    b.drive_w = shortest_rotation_vector(normalize(d.target.rotation * conjugate(b.pose.rotation))) * d.angular_stiffness;
    b.drive_lin_impulse = b.drive_ang_impulse = {0, 0, 0};
    for (int a = 0; a < 3; ++a) {
      Vec3 e{0, 0, 0};
      e[a] = 1.0f;
      const float k_ = dot(e, b.inv_inertia_world * e);
      b.drive_ang_mass[a] = k_ > 0 ? 1.0f / k_ : 0.0f;
    }
  }
  for (uint32_t it = 0; it < settings_.velocity_iterations; ++it) {
    for (uint32_t k = 0; k < is.contact_count; ++k) {
      Contact& c = (*contacts_)[island_contacts_[is.first_contact + k]];
      Body& A = (*bodies_)[c.a];
      Body& B = (*bodies_)[c.b];
      auto apply = [&](Vec3 P) {
        A.v -= P * A.inv_mass;
        A.w -= A.inv_inertia_world * cross(c.ra, P);
        B.v += P * B.inv_mass;
        B.w += B.inv_inertia_world * cross(c.rb, P);
      };
      const float limit = c.friction * c.normal_impulse;  // friction first, bounded by the normal impulse
      for (int t = 0; t < 2; ++t) {
        const Vec3 dir = t == 0 ? c.t1 : c.t2;
        const Vec3 dv = B.v + cross(B.w, c.rb) - A.v - cross(A.w, c.ra);
        float lambda = -dot(dv, dir) * c.tangent_mass[t];
        const float old = c.tangent_impulse[t];
        c.tangent_impulse[t] = clamp(old + lambda, -limit, limit);
        lambda = c.tangent_impulse[t] - old;
        apply(dir * lambda);
      }
      const Vec3 dv = B.v + cross(B.w, c.rb) - A.v - cross(A.w, c.ra);
      const float vn = dot(dv, c.normal);
      // Speculative contacts: a gap only stops approach that would close it within this step.
      // Penetration is fixed by solve_positions (no Baumgarte velocity bias, so no energy gain).
      const float target = c.separation > 0 ? -c.separation * inv_dt : 0.0f;
      float lambda = -(vn - max(target, c.restitution_bias)) * c.normal_mass;
      const float old = c.normal_impulse;
      c.normal_impulse = max(old + lambda, 0.0f);
      lambda = c.normal_impulse - old;
      apply(c.normal * lambda);
    }
    // Joints last in each iteration: they get the final say, so limbs stay attached on impacts.
    for (uint32_t k = 0; k < is.joint_count; ++k) solve_joint_velocity((*joints_)[island_joints_[is.first_joint + k]]);
    // Drives after the joints: within their force budget they are the "hand of god" and get the
    // last word on the driven body (joints still pull the rest of the body along next iteration).
    if (any_drive) solve_drives(is, dt);
  }
}

// Body drives: last in each iteration (see solve_island).
void PhysicsWorld::solve_drives(const Island& is, float dt) {
  for (uint32_t k = 0; k < is.body_count; ++k) {
    Body& b = (*bodies_)[island_bodies_[is.first_body + k]];
    if (!b.driven) continue;
    const float max_lin = b.drive.max_force * dt, max_ang = b.drive.max_torque * dt;
    if (b.drive.linear_stiffness > 0.0f || length_sq(b.drive.target_velocity) > 0.0f) {
      for (int a = 0; a < 3; ++a) {
        const float old = b.drive_lin_impulse[a];
        b.drive_lin_impulse[a] = clamp(old + (b.drive_v[a] - b.v[a]) * b.mass, -max_lin, max_lin);
        b.v[a] += (b.drive_lin_impulse[a] - old) * b.inv_mass;
      }
    }
    if (b.drive.angular_stiffness > 0.0f) {
      for (int a = 0; a < 3; ++a) {
        const float old = b.drive_ang_impulse[a];
        b.drive_ang_impulse[a] = clamp(old + (b.drive_w[a] - b.w[a]) * b.drive_ang_mass[a], -max_ang, max_ang);
        Vec3 e{0, 0, 0};
        e[a] = b.drive_ang_impulse[a] - old;
        b.w += b.inv_inertia_world * e;
      }
    }
  }
}

void PhysicsWorld::continuous(float dt) {
  ZoneScoped;
  for (uint32_t i = 0; i < bodies_->size(); ++i) {
    Body& b = (*bodies_)[i];
    if (!b.alive || !b.dynamic() || !b.awake || !b.ccd) continue;
    const Vec3 motion = b.v * dt;
    const float size = b.shape == ShapeType::Box ? min(min(b.half_extents.x, b.half_extents.y), b.half_extents.z) : b.radius;
    if (length(motion) < size * 0.5f) continue;
    AABB swept = body_aabb(b);
    swept = merge(swept, AABB{swept.min + motion, swept.max + motion});
    const ConvexRef self = convex(b);
    float best = 1.0f;
    tree_.query(swept, [&](uint32_t proxy) {
      const uint32_t j = tree_.user(proxy);
      const Body& o = (*bodies_)[j];
      if (j == i || o.dynamic() || !should_collide(b, o)) return true;
      float toi;
      if (o.shape == ShapeType::TriangleMesh) {
        const Mat4 to_mesh = inverse_affine(Mat4::translation(o.pose.position) * Mat4::rotation(o.pose.rotation));
        o.mesh->query(transform(swept, to_mesh), [&](uint32_t t) {
          Vec3 tri[3];
          o.mesh->triangle(t, tri);
          ConvexRef ct;
          ct.type = ShapeType::TriangleMesh;
          ct.pose = o.pose;
          ct.points = tri;
          ct.point_count = 3;
          if (time_of_impact(self, motion, ct, settings_.contact_margin * 0.5f, toi) && toi < best) best = toi;
        });
      } else if (time_of_impact(self, motion, convex(o), settings_.contact_margin * 0.5f, toi) && toi < best) {
        best = toi;
      }
      return true;
    });
    if (best < 1.0f) {
      b.ccd_fraction = best;  // stop at the impact; next substep's contact handles the collision
      ++stats_.ccd_clamps;
    }
  }
}

void PhysicsWorld::integrate_positions(float dt) {
  for (Body& b : *bodies_) {
    if (!b.alive || b.motion == MotionType::Static || !b.awake) continue;
    b.pose.position += b.v * (dt * b.ccd_fraction);
    add_rotation(b.pose, b.w * dt);
    if (b.dynamic()) b.inv_inertia_world = world_inv_inertia(b.pose.rotation, b.inv_inertia_local);
  }
}

void PhysicsWorld::solve_positions(const Island& is) {
  for (uint32_t it = 0; it < settings_.position_iterations; ++it) {
    for (uint32_t k = 0; k < is.contact_count; ++k) {
      Contact& c = (*contacts_)[island_contacts_[is.first_contact + k]];
      Body& A = (*bodies_)[c.a];
      Body& B = (*bodies_)[c.b];
      const Vec3 pa = A.pose.to_world(c.la), pb = B.pose.to_world(c.lb);
      const float C = dot(pb - pa, c.normal);
      if (C >= -settings_.penetration_slop) continue;
      const Vec3 mid = (pa + pb) * 0.5f;
      const Vec3 ra = mid - A.pose.position, rb = mid - B.pose.position;
      const Vec3 ca = cross(ra, c.normal), cb = cross(rb, c.normal);
      const float K = A.inv_mass + B.inv_mass + dot(ca, A.inv_inertia_world * ca) + dot(cb, B.inv_inertia_world * cb);
      if (K <= 0) continue;
      const float correction =
          clamp(settings_.position_correction * (C + settings_.penetration_slop), -settings_.max_correction, 0.0f);
      const Vec3 P = c.normal * (-correction / K);
      if (A.dynamic()) {
        A.pose.position -= P * A.inv_mass;
        add_rotation(A.pose, -(A.inv_inertia_world * cross(ra, P)));
      }
      if (B.dynamic()) {
        B.pose.position += P * B.inv_mass;
        add_rotation(B.pose, B.inv_inertia_world * cross(rb, P));
      }
    }
    for (uint32_t k = 0; k < is.joint_count; ++k) solve_joint_position((*joints_)[island_joints_[is.first_joint + k]]);
  }
}

void PhysicsWorld::update_sleep(float dt) {
  for (Body& b : *bodies_) {
    if (!b.alive || !b.dynamic() || !b.awake) continue;
    const bool slow = length_sq(b.v) < settings_.sleep_linear * settings_.sleep_linear &&
                      length_sq(b.w) < settings_.sleep_angular * settings_.sleep_angular;
    b.sleep_timer = slow && b.allow_sleep ? b.sleep_timer + dt : 0.0f;
  }
  for (const Island& is : *islands_) {
    float min_timer = 1e30f;
    for (uint32_t k = 0; k < is.body_count; ++k) min_timer = min(min_timer, (*bodies_)[island_bodies_[is.first_body + k]].sleep_timer);
    if (min_timer < settings_.sleep_time) continue;
    for (uint32_t k = 0; k < is.body_count; ++k) {
      Body& b = (*bodies_)[island_bodies_[is.first_body + k]];
      b.awake = false;
      b.v = b.w = Vec3{0, 0, 0};
    }
  }
}

// ---- queries -----------------------------------------------------------------------------------

bool PhysicsWorld::raycast(Vec3 origin, Vec3 dir, float max_distance, uint32_t layer_mask, RayHit& hit) const {
  bool found = false;
  tree_.raycast(origin, dir, max_distance, [&](uint32_t proxy, float max_t) {
    const uint32_t bi = tree_.user(proxy);
    const Body& b = (*bodies_)[bi];
    if (!(layer_mask & (1u << b.layer))) return max_t;
    float t = max_t;
    Vec3 n{0, 1, 0};
    bool ok = false;
    if (b.shape == ShapeType::TriangleMesh) {
      const Vec3 lo = b.pose.to_local(origin), ld = b.pose.dir_to_local(dir);
      AABB ray_box = AABB::empty();
      ray_box.expand(lo);
      ray_box.expand(lo + ld * max_t);
      b.mesh->query(ray_box, [&](uint32_t tri_index) {
        Vec3 tri[3];
        b.mesh->triangle(tri_index, tri);
        ConvexRef ct;
        ct.type = ShapeType::TriangleMesh;
        ct.pose = b.pose;
        ct.points = tri;
        ct.point_count = 3;
        float tt;
        Vec3 nn;
        if (physics::raycast(ct, origin, dir, t, tt, nn)) {
          t = tt;
          n = nn;
          ok = true;
        }
      });
    } else {
      ok = physics::raycast(convex(b), origin, dir, max_t, t, n);
    }
    if (!ok || t > max_t) return max_t;
    found = true;
    hit = {{bi, b.generation}, origin + dir * t, n, t};
    return t;
  });
  return found;
}

bool PhysicsWorld::overlap_sphere_test(uint32_t bi, const ConvexRef& s, uint32_t layer_mask, BodyId& out) const {
  const Body& b = (*bodies_)[bi];
  if (!(layer_mask & (1u << b.layer))) return false;
  out = {bi, b.generation};
  if (b.shape == ShapeType::TriangleMesh) {
    bool hit = false;
    const Vec3 c = b.pose.to_local(s.pose.position);
    b.mesh->query(AABB{c - Vec3::splat(s.radius), c + Vec3::splat(s.radius)}, [&](uint32_t t) {
      Vec3 tri[3];
      b.mesh->triangle(t, tri);
      ConvexRef ct;
      ct.type = ShapeType::TriangleMesh;
      ct.pose = b.pose;
      ct.points = tri;
      ct.point_count = 3;
      Vec3 pa, pb;
      float d;
      if (!gjk_distance(s, ct, pa, pb, d) || d <= s.radius) hit = true;
    });
    return hit;
  }
  const ConvexRef c = convex(b);
  Vec3 pa, pb;
  float d;
  return !gjk_distance(s, c, pa, pb, d) || d <= s.radius + c.radius;
}

bool PhysicsWorld::sweep_sphere(Vec3 from, Vec3 to, float radius, uint32_t layer_mask, RayHit& hit) const {
  ConvexRef s;
  s.type = ShapeType::Sphere;
  s.radius = radius;
  s.pose.position = from;
  const Vec3 delta = to - from;
  const AABB box{min(from, to) - Vec3::splat(radius), max(from, to) + Vec3::splat(radius)};
  float best = 1.0f;
  bool found = false;
  tree_.query(box, [&](uint32_t proxy) {
    const uint32_t bi = tree_.user(proxy);
    const Body& b = (*bodies_)[bi];
    if (!(layer_mask & (1u << b.layer)) || b.shape == ShapeType::TriangleMesh) return true;
    const ConvexRef c = convex(b);
    float t;
    if (time_of_impact(s, delta, c, 1e-4f, t) && t < best) {
      best = t;
      found = true;
      ConvexRef at = s;
      at.pose.position = from + delta * t;
      Vec3 pa, pb;
      float d;
      Vec3 n = -normalize_or(delta, Vec3::unit_y());
      if (gjk_distance(at, c, pa, pb, d)) n = (pa - pb) / d;
      hit = {{bi, b.generation}, at.pose.position - n * radius, n, length(delta) * t};
    }
    return true;
  });
  return found;
}

// ---- debug / energy ----------------------------------------------------------------------------

void PhysicsWorld::debug_draw(core::Array<DebugLine>& out) const {
  for (const Body& b : *bodies_) {
    if (!b.alive) continue;
    const AABB box = body_aabb(b);
    const uint32_t color = !b.dynamic() ? 0x808080u : (b.awake ? 0x40FF40u : 0x406040u);
    for (int e = 0; e < 12; ++e) {
      const int axis = e / 4, k = e % 4, a1 = (axis + 1) % 3, a2 = (axis + 2) % 3;
      Vec3 p0 = box.min;
      p0[a1] = (k & 1) ? box.max[a1] : box.min[a1];
      p0[a2] = (k & 2) ? box.max[a2] : box.min[a2];
      Vec3 p1 = p0;
      p1[axis] = box.max[axis];
      out.push_back({p0, p1, color});
    }
  }
  for (const Contact& c : *contacts_) {
    const Vec3 p = (*bodies_)[c.b].pose.to_world(c.lb);
    out.push_back({p, p + c.normal * 0.1f, 0xFF4040u});
  }
}

float PhysicsWorld::kinetic_energy() const {
  float e = 0;
  for (const Body& b : *bodies_) {
    if (!b.alive || !b.dynamic()) continue;
    const Vec3 wl = b.pose.dir_to_local(b.w);
    e += 0.5f * b.mass * length_sq(b.v) + 0.5f * dot(wl, b.inertia_local * wl);
  }
  return e;
}

float PhysicsWorld::potential_energy() const {
  float e = 0;
  for (const Body& b : *bodies_) {
    if (b.alive && b.dynamic()) e -= b.mass * dot(settings_.gravity, b.pose.position);
  }
  return e;
}

}  // namespace kiln::physics
