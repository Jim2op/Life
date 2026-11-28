#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>

namespace kiln::core {

constexpr bool is_pow2(size_t v) { return v != 0 && (v & (v - 1)) == 0; }
constexpr size_t align_up(size_t v, size_t align) { return (v + align - 1) & ~(align - 1); }

inline constexpr size_t kDefaultAlign = alignof(std::max_align_t);

// Allocator interface. Containers and systems take an Allocator& so memory sources are explicit.
// allocate() returns nullptr on failure (no exceptions). `size` is passed back to deallocate()
// so pools and arenas don't need per-block headers.
class Allocator {
 public:
  virtual ~Allocator() = default;
  virtual void* allocate(size_t size, size_t align = kDefaultAlign) = 0;
  virtual void deallocate(void* ptr, size_t size) = 0;
};

// General-purpose allocator over the OS heap, with counters. total_allocations() only grows; the
// per-frame check (master plan §3.3) compares it across a frame to prove zero heap traffic. Thread-safe.
class HeapAllocator final : public Allocator {
 public:
  void* allocate(size_t size, size_t align = kDefaultAlign) override;
  void deallocate(void* ptr, size_t size) override;

  uint64_t total_allocations() const { return total_.load(std::memory_order_relaxed); }
  uint64_t live_allocations() const { return live_count_.load(std::memory_order_relaxed); }
  uint64_t live_bytes() const { return live_bytes_.load(std::memory_order_relaxed); }

 private:
  std::atomic<uint64_t> total_{0};
  std::atomic<uint64_t> live_count_{0};
  std::atomic<uint64_t> live_bytes_{0};
};

// Process-wide heap allocator used when nothing more specific is given.
HeapAllocator& default_allocator();

// Bump allocator over one buffer. Individual frees are no-ops; free everything with reset() or
// rewind(marker). Not thread-safe.
class LinearAllocator final : public Allocator {
 public:
  using Marker = size_t;

  LinearAllocator(void* buffer, size_t capacity);         // non-owning
  LinearAllocator(size_t capacity, Allocator& backing);   // owns its buffer
  ~LinearAllocator() override;
  LinearAllocator(const LinearAllocator&) = delete;
  LinearAllocator& operator=(const LinearAllocator&) = delete;

  void* allocate(size_t size, size_t align = kDefaultAlign) override;
  void deallocate(void*, size_t) override {}

  void reset() { offset_ = 0; }
  Marker marker() const { return offset_; }
  void rewind(Marker m);

  size_t used() const { return offset_; }
  size_t capacity() const { return capacity_; }

 private:
  unsigned char* buffer_;
  size_t capacity_;
  size_t offset_ = 0;
  Allocator* backing_ = nullptr;  // non-null when owning
};

// Two linear buffers that alternate each frame. Memory from frame N stays valid during frame N+1
// (so the render thread can read the game's snapshot) and is recycled at the start of frame N+2.
class FrameArena final : public Allocator {
 public:
  FrameArena(size_t capacity_per_frame, Allocator& backing);

  void begin_frame();
  void* allocate(size_t size, size_t align = kDefaultAlign) override;
  void deallocate(void*, size_t) override {}

  uint64_t frame_index() const { return frame_; }
  size_t used() const { return current().used(); }
  size_t high_water() const { return high_water_; }

 private:
  LinearAllocator& current() { return frame_ % 2 == 0 ? a_ : b_; }
  const LinearAllocator& current() const { return frame_ % 2 == 0 ? a_ : b_; }

  LinearAllocator a_;
  LinearAllocator b_;
  uint64_t frame_ = 0;
  size_t high_water_ = 0;
};

// Fixed-size block pool with an intrusive free list. O(1) allocate/free. Not thread-safe.
class PoolAllocator final : public Allocator {
 public:
  PoolAllocator(size_t block_size, size_t block_align, size_t block_count, Allocator& backing);
  ~PoolAllocator() override;
  PoolAllocator(const PoolAllocator&) = delete;
  PoolAllocator& operator=(const PoolAllocator&) = delete;

  void* allocate(size_t size, size_t align = kDefaultAlign) override;
  void deallocate(void* ptr, size_t size) override;

  bool owns(const void* ptr) const;
  size_t block_size() const { return block_size_; }
  size_t block_count() const { return block_count_; }
  size_t free_count() const { return free_count_; }

 private:
  struct FreeBlock {
    FreeBlock* next;
  };

  unsigned char* memory_;
  size_t block_size_;
  size_t block_align_;
  size_t block_count_;
  size_t free_count_;
  FreeBlock* free_list_ = nullptr;
  Allocator& backing_;
};

}  // namespace kiln::core
