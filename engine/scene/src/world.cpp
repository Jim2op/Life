#include <kiln/scene/world.h>

#include <tracy/Tracy.hpp>

#include <cstring>

namespace kiln::scene {

World::World(core::Allocator& allocator)
    : alloc_(&allocator), type_ids_(allocator), archetypes_(allocator), by_signature_(allocator), records_(allocator),
      free_(allocator) {
  archetype_for(0);  // archetype 0: entities with no components
}

World::World(World&& o) noexcept
    : alloc_(o.alloc_), component_count_(o.component_count_), type_ids_(static_cast<core::HashMap<uintptr_t, ComponentId>&&>(o.type_ids_)),
      archetypes_(static_cast<core::Array<Archetype*>&&>(o.archetypes_)),
      by_signature_(static_cast<core::HashMap<Signature, uint32_t>&&>(o.by_signature_)),
      records_(static_cast<core::Array<Record>&&>(o.records_)), free_(static_cast<core::Array<uint32_t>&&>(o.free_)),
      live_(o.live_) {
  for (uint32_t i = 0; i < kMaxComponents; ++i) infos_[i] = o.infos_[i];
  o.component_count_ = 0;
  o.live_ = 0;
}

World::~World() {
  for (Archetype* a : archetypes_) {
    for (Column& c : a->columns) {
      const ComponentInfo& info = infos_[c.id];
      for (size_t r = 0; r < a->entities.size(); ++r) info.destroy(c.data + r * info.size);
      if (c.data) alloc_->deallocate(c.data, a->capacity * info.size);
    }
    a->~Archetype();
    alloc_->deallocate(a, sizeof(Archetype));
  }
}

ComponentId World::register_info(const ComponentInfo& info, const void* key) {
  const uintptr_t k = reinterpret_cast<uintptr_t>(key);
  if (key != nullptr) {
    if (const ComponentId* existing = type_ids_.find(k)) return *existing;
  }
  KILN_ASSERT_MSG(component_count_ < kMaxComponents, "too many component types (max %u)", kMaxComponents);
  const ComponentId id = component_count_++;
  infos_[id] = info;
  if (key != nullptr) type_ids_.insert(k, id);
  return id;
}

ComponentId World::register_resource(const char* name) {
  ComponentInfo info;
  info.name = name;
  return register_info(info, nullptr);
}

uint32_t World::archetype_for(Signature sig) {
  if (const uint32_t* found = by_signature_.find(sig)) return *found;
  auto* a = new (alloc_->allocate(sizeof(Archetype), alignof(Archetype))) Archetype(*alloc_);
  a->sig = sig;
  for (ComponentId c = 0; c < kMaxComponents; ++c) {  // ascending id order: deterministic layout
    if (!(sig & bit(c))) continue;
    a->column_of[c] = static_cast<int16_t>(a->columns.size());
    a->columns.push_back({c, nullptr});
  }
  const uint32_t index = static_cast<uint32_t>(archetypes_.size());
  archetypes_.push_back(a);
  by_signature_.insert(sig, index);
  return index;
}

void World::reserve_row(Archetype& a) {
  if (a.entities.size() < a.capacity) return;
  const size_t cap = a.capacity == 0 ? 64 : a.capacity * 2;
  for (Column& c : a.columns) {
    const ComponentInfo& info = infos_[c.id];
    auto* fresh = static_cast<unsigned char*>(alloc_->allocate(cap * info.size, info.align < 16 ? 16 : info.align));
    for (size_t r = 0; r < a.entities.size(); ++r) info.move_construct(fresh + r * info.size, c.data + r * info.size);
    if (c.data) alloc_->deallocate(c.data, a.capacity * info.size);
    c.data = fresh;
  }
  a.capacity = cap;
}

Entity World::create() {
  KILN_ASSERT_MSG(iterating_ == 0, "create() during iteration: use Commands");
  uint32_t index;
  if (!free_.empty()) {
    index = free_.back();
    free_.pop_back();
  } else {
    index = static_cast<uint32_t>(records_.size());
    records_.push_back({});
  }
  Record& r = records_[index];
  Archetype& empty = *archetypes_[0];
  reserve_row(empty);
  r.archetype = 0;
  r.row = static_cast<uint32_t>(empty.entities.size());
  r.alive = true;
  empty.entities.push_back({index, r.generation});
  ++live_;
  return {index, r.generation};
}

bool World::alive(Entity e) const {
  return e.index < records_.size() && records_[e.index].alive && records_[e.index].generation == e.generation;
}

void World::swap_remove(Archetype& a, uint32_t row) {
  const uint32_t last = static_cast<uint32_t>(a.entities.size() - 1);
  if (row != last) {
    for (Column& c : a.columns) {
      const ComponentInfo& info = infos_[c.id];
      info.move_construct(c.data + row * info.size, c.data + last * info.size);
    }
    a.entities[row] = a.entities[last];
    records_[a.entities[row].index].row = row;
  }
  a.entities.pop_back();
}

void World::destroy(Entity e) {
  KILN_ASSERT_MSG(iterating_ == 0, "destroy() during iteration: use Commands");
  if (!alive(e)) return;
  Record& r = records_[e.index];
  Archetype& a = *archetypes_[r.archetype];
  for (Column& c : a.columns) {
    const ComponentInfo& info = infos_[c.id];
    info.destroy(c.data + r.row * info.size);
  }
  // swap_remove would move-construct into the destroyed slot, which is what we want.
  const uint32_t last = static_cast<uint32_t>(a.entities.size() - 1);
  if (r.row != last) {
    for (Column& c : a.columns) {
      const ComponentInfo& info = infos_[c.id];
      info.move_construct(c.data + r.row * info.size, c.data + last * info.size);
    }
    a.entities[r.row] = a.entities[last];
    records_[a.entities[r.row].index].row = r.row;
  }
  a.entities.pop_back();
  r.alive = false;
  if (++r.generation == 0) r.generation = 1;
  free_.push_back(e.index);
  --live_;
}

void World::move_to(uint32_t index, uint32_t to) {
  Record& r = records_[index];
  Archetype& src = *archetypes_[r.archetype];
  Archetype& dst = *archetypes_[to];
  reserve_row(dst);
  const uint32_t new_row = static_cast<uint32_t>(dst.entities.size());
  for (Column& c : src.columns) {
    const ComponentInfo& info = infos_[c.id];
    void* from = c.data + r.row * info.size;
    const int16_t dc = dst.column_of[c.id];
    if (dc >= 0) {
      info.move_construct(dst.columns[static_cast<size_t>(dc)].data + new_row * info.size, from);
    } else {
      info.destroy(from);
    }
  }
  dst.entities.push_back(src.entities[r.row]);
  // Close the hole in src: move the last row in (its components are live; the hole's are moved-out).
  const uint32_t last = static_cast<uint32_t>(src.entities.size() - 1);
  if (r.row != last) {
    for (Column& c : src.columns) {
      const ComponentInfo& info = infos_[c.id];
      info.move_construct(c.data + r.row * info.size, c.data + last * info.size);
    }
    src.entities[r.row] = src.entities[last];
    records_[src.entities[r.row].index].row = r.row;
  }
  src.entities.pop_back();
  r.archetype = to;
  r.row = new_row;
}

void* World::add_raw(Entity e, ComponentId c) {
  KILN_ASSERT_MSG(iterating_ == 0, "add() during iteration: use Commands");
  if (!alive(e) || infos_[c].size == 0) return nullptr;
  Record& r = records_[e.index];
  Archetype* a = archetypes_[r.archetype];
  if (a->sig & bit(c)) return nullptr;  // already present
  int32_t to = a->add_edge[c];
  if (to < 0) {
    to = static_cast<int32_t>(archetype_for(a->sig | bit(c)));
    archetypes_[r.archetype]->add_edge[c] = to;  // `a` may have moved if archetypes_ grew
  }
  move_to(e.index, static_cast<uint32_t>(to));
  Archetype& dst = *archetypes_[static_cast<uint32_t>(to)];
  const ComponentInfo& info = infos_[c];
  return dst.columns[static_cast<size_t>(dst.column_of[c])].data + r.row * info.size;
}

void World::remove_raw(Entity e, ComponentId c) {
  KILN_ASSERT_MSG(iterating_ == 0, "remove() during iteration: use Commands");
  if (!alive(e)) return;
  Record& r = records_[e.index];
  Archetype* a = archetypes_[r.archetype];
  if (!(a->sig & bit(c))) return;
  int32_t to = a->remove_edge[c];
  if (to < 0) {
    to = static_cast<int32_t>(archetype_for(a->sig & ~bit(c)));
    archetypes_[r.archetype]->remove_edge[c] = to;
  }
  move_to(e.index, static_cast<uint32_t>(to));
}

void* World::get_raw(Entity e, ComponentId c) {
  if (!alive(e)) return nullptr;
  const Record& r = records_[e.index];
  Archetype& a = *archetypes_[r.archetype];
  const int16_t col = a.column_of[c];
  if (col < 0) return nullptr;
  return a.columns[static_cast<size_t>(col)].data + r.row * infos_[c].size;
}

// ---- Commands ----------------------------------------------------------------------------------

Commands::Commands(World& world, core::Allocator& allocator)
    : world_(world), alloc_(&allocator), ops_(allocator), blocks_(allocator) {}

Commands::~Commands() {
  for (Op& op : ops_) {
    if (op.drop) op.drop(op.payload);
  }
  release_blocks();
}

void Commands::release_blocks() {
  for (unsigned char* b : blocks_) alloc_->deallocate(b, kBlockSize);
  blocks_.clear();
  block_used_ = 0;
}

void* Commands::alloc_payload(size_t size, size_t align) {
  KILN_ASSERT_MSG(size <= kBlockSize / 2, "component too large for deferred commands");
  size_t offset = core::align_up(block_used_, align);
  if (blocks_.empty() || offset + size > kBlockSize) {
    blocks_.push_back(static_cast<unsigned char*>(alloc_->allocate(kBlockSize, 64)));
    offset = 0;
  }
  block_used_ = offset + size;
  return blocks_.back() + offset;
}

void Commands::push(Entity e, void* payload, void (*apply)(World&, Entity, void*), void (*drop)(void*)) {
  ops_.push_back({e, payload, apply, drop});
}

void Commands::apply() {
  ZoneScoped;
  for (Op& op : ops_) {
    op.apply(world_, op.entity, op.payload);
    op.drop = nullptr;
  }
  ops_.clear();
  // Keep one block for the next frame; free the rest.
  while (blocks_.size() > 1) {
    alloc_->deallocate(blocks_.back(), kBlockSize);
    blocks_.pop_back();
  }
  block_used_ = 0;
}

}  // namespace kiln::scene
