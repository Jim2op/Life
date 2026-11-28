#pragma once

#include <kiln/core/allocator.h>
#include <kiln/core/array.h>
#include <kiln/core/assert.h>
#include <kiln/core/hash_map.h>
#include <kiln/core/jobs.h>

#include <cstdint>
#include <new>
#include <tuple>
#include <type_traits>
#include <utility>

namespace kiln::scene {

struct Entity {
  uint32_t index = 0;
  uint32_t generation = 0;  // 0 = never valid
  constexpr bool valid() const { return generation != 0; }
  friend constexpr bool operator==(Entity a, Entity b) { return a.index == b.index && a.generation == b.generation; }
  friend constexpr bool operator!=(Entity a, Entity b) { return !(a == b); }
};

using ComponentId = uint32_t;
inline constexpr uint32_t kMaxComponents = 64;
using Signature = uint64_t;  // one bit per ComponentId
constexpr Signature bit(ComponentId id) { return Signature{1} << id; }

struct ComponentInfo {
  const char* name = nullptr;
  uint32_t size = 0;
  uint32_t align = 0;
  void (*move_construct)(void* dst, void* src) = nullptr;  // also destroys src
  void (*destroy)(void* p) = nullptr;
};

namespace detail {
template <typename T>
const void* type_key() {
  static const char key = 0;  // one address per type: a type id without RTTI
  return &key;
}
template <typename T>
ComponentInfo make_info(const char* name) {
  static_assert(std::is_nothrow_move_constructible_v<T>, "components must be nothrow-movable");
  ComponentInfo info;
  info.name = name;
  info.size = sizeof(T);
  info.align = alignof(T);
  info.move_construct = [](void* dst, void* src) {
    new (dst) T(std::move(*static_cast<T*>(src)));
    static_cast<T*>(src)->~T();
  };
  info.destroy = [](void* p) { static_cast<T*>(p)->~T(); };
  return info;
}
}  // namespace detail

// Archetype ECS. Entities with the same set of components live in one archetype, each component in
// its own tightly packed column, so queries are linear walks over arrays.
//
// Rules: structural changes (create/destroy/add/remove) are not allowed inside each()/each_parallel();
// record them in Commands and apply afterwards. Iteration order depends only on the sequence of
// operations, so simulations stay deterministic.
class World {
 public:
  explicit World(core::Allocator& allocator = core::default_allocator());
  ~World();
  World(World&& other) noexcept;
  World& operator=(World&&) = delete;
  World(const World&) = delete;
  World& operator=(const World&) = delete;

  template <typename T>
  ComponentId register_component(const char* name) {
    const ComponentId id = register_info(detail::make_info<T>(name), detail::type_key<T>());
    return id;
  }
  // An id with no storage: lets systems declare access to a resource (e.g. the transform hierarchy).
  ComponentId register_resource(const char* name);

  template <typename T>
  ComponentId id() const {
    const ComponentId* found = type_ids_.find(reinterpret_cast<uintptr_t>(detail::type_key<T>()));
    KILN_ASSERT_MSG(found != nullptr, "component type not registered");
    return found ? *found : 0;
  }
  const ComponentInfo& info(ComponentId id) const { return infos_[id]; }

  Entity create();
  template <typename... Ts>
  Entity create(Ts&&... components) {
    const Entity e = create();
    (add(e, std::forward<Ts>(components)), ...);
    return e;
  }
  void destroy(Entity e);
  bool alive(Entity e) const;

  template <typename T>
  T& add(Entity e, T&& value) {
    using U = std::remove_cvref_t<T>;
    const ComponentId c = id<U>();
    if (void* existing = get_raw(e, c)) return *static_cast<U*>(existing) = std::forward<T>(value);
    void* slot = add_raw(e, c);
    KILN_ASSERT(slot != nullptr);
    return *new (slot) U(std::forward<T>(value));
  }
  template <typename T>
  void remove(Entity e) {
    remove_raw(e, id<T>());
  }
  template <typename T>
  T* get(Entity e) {
    return static_cast<T*>(get_raw(e, id<T>()));
  }
  template <typename T>
  bool has(Entity e) const {
    return const_cast<World*>(this)->get_raw(e, id<T>()) != nullptr;
  }

  // f(Entity, Ts&...) for every entity that has all of Ts.
  template <typename... Ts, typename F>
  void each(F&& f) {
    const ComponentId ids[] = {id<Ts>()...};
    const Signature req = signature_of(ids, sizeof...(Ts));
    ++iterating_;
    for (Archetype* a : archetypes_) {
      if ((a->sig & req) != req || a->entities.empty()) continue;
      run_rows<Ts...>(*a, ids, f, 0, a->entities.size(), std::index_sequence_for<Ts...>{});
    }
    --iterating_;
  }

  // Like each(), split into batches of `batch` rows run as parallel jobs. f must only touch the
  // components it is given (and other per-entity data), never shared state without atomics.
  template <typename... Ts, typename F>
  void each_parallel(core::JobSystem& jobs, uint32_t batch, F&& f) {
    const ComponentId ids[] = {id<Ts>()...};
    const Signature req = signature_of(ids, sizeof...(Ts));
    ++iterating_;
    for (Archetype* a : archetypes_) {
      if ((a->sig & req) != req || a->entities.empty()) continue;
      auto rows = [&](uint32_t begin, uint32_t end) {
        run_rows<Ts...>(*a, ids, f, begin, end, std::index_sequence_for<Ts...>{});
      };
      jobs.parallel_for(static_cast<uint32_t>(a->entities.size()), batch, rows);
    }
    --iterating_;
  }

  size_t count() const { return live_; }
  size_t archetype_count() const { return archetypes_.size(); }
  uint32_t component_count() const { return component_count_; }

  // Type-erased access (Commands, tools).
  void* add_raw(Entity e, ComponentId c);  // returns uninitialised storage for the new component
  void remove_raw(Entity e, ComponentId c);
  void* get_raw(Entity e, ComponentId c);

 private:
  struct Column {
    ComponentId id;
    unsigned char* data;
  };
  struct Archetype {
    Signature sig = 0;
    core::Array<Column> columns;
    core::Array<Entity> entities;
    size_t capacity = 0;
    int16_t column_of[kMaxComponents];
    int32_t add_edge[kMaxComponents];
    int32_t remove_edge[kMaxComponents];
    explicit Archetype(core::Allocator& a) : columns(a), entities(a) {
      for (uint32_t i = 0; i < kMaxComponents; ++i) column_of[i] = -1, add_edge[i] = -1, remove_edge[i] = -1;
    }
  };
  struct Record {
    uint32_t archetype = 0;
    uint32_t row = 0;
    uint32_t generation = 1;
    bool alive = false;
  };

  template <typename... Ts, typename F, size_t... I>
  static void run_rows(Archetype& a, const ComponentId* ids, F& f, size_t begin, size_t end, std::index_sequence<I...>) {
    std::tuple<Ts*...> cols{reinterpret_cast<Ts*>(a.columns[static_cast<size_t>(a.column_of[ids[I]])].data)...};
    for (size_t r = begin; r < end; ++r) f(a.entities[r], std::get<I>(cols)[r]...);
  }
  static Signature signature_of(const ComponentId* ids, size_t n) {
    Signature s = 0;
    for (size_t i = 0; i < n; ++i) s |= bit(ids[i]);
    return s;
  }

  ComponentId register_info(const ComponentInfo& info, const void* key);
  uint32_t archetype_for(Signature sig);
  void reserve_row(Archetype& a);
  // Moves entity `index` from its archetype into `to`; components not in `to` are destroyed.
  void move_to(uint32_t index, uint32_t to);
  void swap_remove(Archetype& a, uint32_t row);

  core::Allocator* alloc_;
  ComponentInfo infos_[kMaxComponents];
  uint32_t component_count_ = 0;
  core::HashMap<uintptr_t, ComponentId> type_ids_;
  core::Array<Archetype*> archetypes_;
  core::HashMap<Signature, uint32_t> by_signature_;
  core::Array<Record> records_;
  core::Array<uint32_t> free_;
  size_t live_ = 0;
  int iterating_ = 0;
};

// Deferred structural changes, for use while iterating. apply() runs them in recording order.
class Commands {
 public:
  explicit Commands(World& world, core::Allocator& allocator = core::default_allocator());
  ~Commands();
  Commands(const Commands&) = delete;
  Commands& operator=(const Commands&) = delete;

  void destroy(Entity e) { push(e, nullptr, &apply_destroy, nullptr); }
  template <typename T>
  void add(Entity e, T value) {
    using U = std::remove_cvref_t<T>;
    void* payload = alloc_payload(sizeof(U), alignof(U));
    new (payload) U(std::move(value));
    push(e, payload, &apply_add<U>, &drop<U>);
  }
  template <typename T>
  void remove(Entity e) {
    push(e, reinterpret_cast<void*>(static_cast<uintptr_t>(world_.id<T>())), &apply_remove, nullptr);
  }
  void apply();
  size_t size() const { return ops_.size(); }

 private:
  struct Op {
    Entity entity;
    void* payload;
    void (*apply)(World&, Entity, void*);
    void (*drop)(void*);  // destroys an unapplied payload
  };
  static void apply_destroy(World& w, Entity e, void*) { w.destroy(e); }
  static void apply_remove(World& w, Entity e, void* id) {
    if (w.alive(e)) w.remove_raw(e, static_cast<ComponentId>(reinterpret_cast<uintptr_t>(id)));
  }
  template <typename U>
  static void apply_add(World& w, Entity e, void* p) {
    U* value = static_cast<U*>(p);
    if (w.alive(e)) w.add(e, std::move(*value));
    value->~U();
  }
  template <typename U>
  static void drop(void* p) {
    static_cast<U*>(p)->~U();
  }
  void push(Entity e, void* payload, void (*apply)(World&, Entity, void*), void (*drop)(void*));
  void* alloc_payload(size_t size, size_t align);
  void release_blocks();

  World& world_;
  core::Allocator* alloc_;
  core::Array<Op> ops_;
  core::Array<unsigned char*> blocks_;
  size_t block_used_ = 0;
  static constexpr size_t kBlockSize = 16 * 1024;
};

}  // namespace kiln::scene
