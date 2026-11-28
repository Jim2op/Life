#pragma once

#include <kiln/core/allocator.h>
#include <kiln/core/assert.h>
#include <kiln/core/hash.h>

#include <cstdint>
#include <cstring>
#include <new>
#include <type_traits>
#include <utility>

namespace kiln::core {

// Open-addressing hash map: linear probing, power-of-two capacity, max load 3/4, backward-shift
// erase (no tombstones). Allocates only from its Allocator.
//
// Iteration order depends only on the sequence of operations (no randomized seeds), so it is
// reproducible. Still, never let simulation results depend on it: iterate a sorted list instead.
template <typename K, typename V, typename H = Hash<K>>
class HashMap {
  static_assert(std::is_nothrow_move_constructible_v<K> && std::is_nothrow_move_constructible_v<V>,
                "HashMap keys and values must be nothrow-movable");

 public:
  struct Entry {
    K key;
    V value;
  };

  HashMap() : HashMap(default_allocator()) {}
  explicit HashMap(Allocator& allocator) : alloc_(&allocator) {}
  ~HashMap() {
    clear();
    release();
  }
  HashMap(const HashMap&) = delete;
  HashMap& operator=(const HashMap&) = delete;
  HashMap(HashMap&& other) noexcept { steal(other); }
  HashMap& operator=(HashMap&& other) noexcept {
    if (this != &other) {
      clear();
      release();
      steal(other);
    }
    return *this;
  }

  size_t size() const { return size_; }
  size_t capacity() const { return capacity_; }
  bool empty() const { return size_ == 0; }

  // Inserts if `key` is absent. Returns true if inserted, false if the key already existed.
  bool insert(K key, V value) {
    const uint32_t tag = tag_of(key);
    if (find_index(key, tag) != kNotFound) return false;
    insert_new(std::move(key), std::move(value), tag);
    return true;
  }

  // Inserts or overwrites. Returns a reference to the stored value.
  V& insert_or_assign(K key, V value) {
    const uint32_t tag = tag_of(key);
    const size_t i = find_index(key, tag);
    if (i != kNotFound) {
      slots_[i].value = std::move(value);
      return slots_[i].value;
    }
    return insert_new(std::move(key), std::move(value), tag);
  }

  // Finds or default-constructs the value for `key`.
  V& operator[](const K& key) {
    const uint32_t tag = tag_of(key);
    const size_t i = find_index(key, tag);
    if (i != kNotFound) return slots_[i].value;
    return insert_new(K(key), V(), tag);
  }

  V* find(const K& key) {
    const size_t i = find_index(key, tag_of(key));
    return i == kNotFound ? nullptr : &slots_[i].value;
  }
  const V* find(const K& key) const { return const_cast<HashMap*>(this)->find(key); }
  bool contains(const K& key) const { return find(key) != nullptr; }

  bool erase(const K& key) {
    size_t hole = find_index(key, tag_of(key));
    if (hole == kNotFound) return false;
    slots_[hole].~Entry();
    tags_[hole] = 0;
    --size_;
    // Backward shift: pull later entries of the probe run into the hole.
    size_t j = (hole + 1) & mask();
    while (tags_[j] != 0) {
      const size_t home = tags_[j] & mask();
      const bool can_move = (hole <= j) ? (home <= hole || home > j) : (home <= hole && home > j);
      if (can_move) {
        new (&slots_[hole]) Entry(std::move(slots_[j]));
        slots_[j].~Entry();
        tags_[hole] = tags_[j];
        tags_[j] = 0;
        hole = j;
      }
      j = (j + 1) & mask();
    }
    return true;
  }

  void clear() {
    for (size_t i = 0; i < capacity_; ++i) {
      if (tags_[i] != 0) {
        slots_[i].~Entry();
        tags_[i] = 0;
      }
    }
    size_ = 0;
  }

  // Ensures `count` entries fit without rehashing.
  void reserve(size_t count) {
    size_t needed = 16;
    while (needed * 3 / 4 < count) needed *= 2;
    if (needed > capacity_) rehash(needed);
  }

  // ---- iteration ----
  template <bool Const>
  class Iter {
   public:
    using MapPtr = std::conditional_t<Const, const HashMap*, HashMap*>;
    using Ref = std::conditional_t<Const, const Entry&, Entry&>;
    Iter(MapPtr map, size_t i) : map_(map), i_(i) { skip(); }
    Ref operator*() const { return map_->slots_[i_]; }
    Iter& operator++() {
      ++i_;
      skip();
      return *this;
    }
    bool operator==(const Iter& o) const { return i_ == o.i_; }
    bool operator!=(const Iter& o) const { return i_ != o.i_; }

   private:
    void skip() {
      while (i_ < map_->capacity_ && map_->tags_[i_] == 0) ++i_;
    }
    MapPtr map_;
    size_t i_;
  };
  using iterator = Iter<false>;
  using const_iterator = Iter<true>;
  iterator begin() { return iterator(this, 0); }
  iterator end() { return iterator(this, capacity_); }
  const_iterator begin() const { return const_iterator(this, 0); }
  const_iterator end() const { return const_iterator(this, capacity_); }

 private:
  static constexpr size_t kNotFound = ~size_t{0};

  size_t mask() const { return capacity_ - 1; }

  // Low 31 bits of the hash, top bit set so a tag is never 0 (0 marks an empty slot).
  // The home slot is tag & mask, valid while capacity <= 2^31.
  static uint32_t tag_of(const K& key) { return static_cast<uint32_t>(H{}(key)) | 0x80000000u; }

  size_t find_index(const K& key, uint32_t tag) const {
    if (capacity_ == 0) return kNotFound;
    size_t i = tag & mask();
    while (tags_[i] != 0) {
      if (tags_[i] == tag && slots_[i].key == key) return i;
      i = (i + 1) & mask();
    }
    return kNotFound;
  }

  V& insert_new(K key, V value, uint32_t tag) {
    if ((size_ + 1) * 4 > capacity_ * 3) rehash(capacity_ == 0 ? 16 : capacity_ * 2);
    size_t i = tag & mask();
    while (tags_[i] != 0) i = (i + 1) & mask();
    new (&slots_[i]) Entry{std::move(key), std::move(value)};
    tags_[i] = tag;
    ++size_;
    return slots_[i].value;
  }

  void rehash(size_t new_capacity) {
    KILN_ASSERT(is_pow2(new_capacity) && new_capacity <= (size_t{1} << 31));
    Entry* old_slots = slots_;
    uint32_t* old_tags = tags_;
    const size_t old_capacity = capacity_;

    slots_ = static_cast<Entry*>(alloc_->allocate(new_capacity * sizeof(Entry), alignof(Entry)));
    tags_ = static_cast<uint32_t*>(alloc_->allocate(new_capacity * sizeof(uint32_t), alignof(uint32_t)));
    KILN_ASSERT_MSG(slots_ != nullptr && tags_ != nullptr, "HashMap rehash allocation failed");
    std::memset(tags_, 0, new_capacity * sizeof(uint32_t));
    capacity_ = new_capacity;

    for (size_t i = 0; i < old_capacity; ++i) {
      if (old_tags[i] == 0) continue;
      size_t j = old_tags[i] & mask();
      while (tags_[j] != 0) j = (j + 1) & mask();
      new (&slots_[j]) Entry(std::move(old_slots[i]));
      old_slots[i].~Entry();
      tags_[j] = old_tags[i];
    }
    if (old_capacity != 0) {
      alloc_->deallocate(old_slots, old_capacity * sizeof(Entry));
      alloc_->deallocate(old_tags, old_capacity * sizeof(uint32_t));
    }
  }

  void release() {
    if (capacity_ != 0) {
      alloc_->deallocate(slots_, capacity_ * sizeof(Entry));
      alloc_->deallocate(tags_, capacity_ * sizeof(uint32_t));
    }
    slots_ = nullptr;
    tags_ = nullptr;
    capacity_ = 0;
  }

  void steal(HashMap& other) {
    alloc_ = other.alloc_;
    slots_ = other.slots_;
    tags_ = other.tags_;
    capacity_ = other.capacity_;
    size_ = other.size_;
    other.slots_ = nullptr;
    other.tags_ = nullptr;
    other.capacity_ = 0;
    other.size_ = 0;
  }

  Allocator* alloc_ = nullptr;
  Entry* slots_ = nullptr;
  uint32_t* tags_ = nullptr;
  size_t capacity_ = 0;
  size_t size_ = 0;
};

}  // namespace kiln::core
