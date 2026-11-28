#pragma once

#include <kiln/core/array.h>

#include <cstdint>
#include <new>
#include <utility>

namespace kiln::core {

// Typed, generation-checked reference used across systems instead of raw pointers.
// generation 0 is never issued, so a default Handle is always invalid.
template <typename T>
struct Handle {
  uint32_t index = 0;
  uint32_t generation = 0;

  constexpr bool valid() const { return generation != 0; }
  friend constexpr bool operator==(Handle a, Handle b) { return a.index == b.index && a.generation == b.generation; }
  friend constexpr bool operator!=(Handle a, Handle b) { return !(a == b); }
};

// Slot map that owns T values and hands out Handle<T>. Destroyed slots are reused; their
// generation is bumped so old handles stop resolving. Pointers from get() are invalidated by
// create() (the slot array may grow); handles are not. Not thread-safe.
template <typename T>
class HandlePool {
 public:
  HandlePool() : HandlePool(default_allocator()) {}
  explicit HandlePool(Allocator& allocator) : slots_(allocator) {}

  template <typename... Args>
  Handle<T> create(Args&&... args) {
    uint32_t index;
    if (free_head_ != kNone) {
      index = free_head_;
      free_head_ = slots_[index].next_free;
    } else {
      index = static_cast<uint32_t>(slots_.size());
      slots_.emplace_back();
    }
    Slot& slot = slots_[index];
    new (slot.storage) T(std::forward<Args>(args)...);
    slot.alive = true;
    ++live_;
    return Handle<T>{index, slot.generation};
  }

  bool destroy(Handle<T> h) {
    Slot* slot = lookup(h);
    if (slot == nullptr) return false;
    slot->value()->~T();
    slot->alive = false;
    if (++slot->generation == 0) slot->generation = 1;  // skip 0 on wrap
    slot->next_free = free_head_;
    free_head_ = h.index;
    --live_;
    return true;
  }

  T* get(Handle<T> h) {
    Slot* slot = lookup(h);
    return slot != nullptr ? slot->value() : nullptr;
  }
  const T* get(Handle<T> h) const { return const_cast<HandlePool*>(this)->get(h); }
  bool valid(Handle<T> h) const { return get(h) != nullptr; }
  size_t size() const { return live_; }

  // fn(Handle<T>, T&) for every live value, in slot order.
  template <typename Fn>
  void for_each(Fn&& fn) {
    for (size_t i = 0; i < slots_.size(); ++i) {
      Slot& slot = slots_[i];
      if (slot.alive) fn(Handle<T>{static_cast<uint32_t>(i), slot.generation}, *slot.value());
    }
  }

 private:
  static constexpr uint32_t kNone = ~uint32_t{0};

  struct Slot {
    uint32_t generation = 1;
    uint32_t next_free = kNone;
    bool alive = false;
    alignas(T) unsigned char storage[sizeof(T)];

    Slot() = default;
    Slot(const Slot&) = delete;
    Slot& operator=(const Slot&) = delete;
    Slot& operator=(Slot&&) = delete;
    Slot(Slot&& other) noexcept : generation(other.generation), next_free(other.next_free), alive(other.alive) {
      if (alive) {
        new (storage) T(std::move(*other.value()));
        other.value()->~T();
        other.alive = false;
      }
    }
    ~Slot() {
      if (alive) value()->~T();
    }
    T* value() { return std::launder(reinterpret_cast<T*>(storage)); }
  };

  Slot* lookup(Handle<T> h) {
    if (h.index >= slots_.size()) return nullptr;
    Slot& slot = slots_[h.index];
    return (slot.alive && slot.generation == h.generation) ? &slot : nullptr;
  }

  Array<Slot> slots_;
  uint32_t free_head_ = kNone;
  size_t live_ = 0;
};

}  // namespace kiln::core
