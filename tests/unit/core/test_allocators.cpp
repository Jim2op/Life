#include <doctest/doctest.h>
#include <kiln/core/allocator.h>

#include <cstdint>
#include <cstring>

using namespace kiln::core;

namespace {
bool aligned(const void* p, size_t a) { return (reinterpret_cast<uintptr_t>(p) & (a - 1)) == 0; }
}  // namespace

TEST_CASE("align_up and is_pow2") {
  CHECK(align_up(0, 16) == 0);
  CHECK(align_up(1, 16) == 16);
  CHECK(align_up(16, 16) == 16);
  CHECK(align_up(17, 8) == 24);
  CHECK(is_pow2(1));
  CHECK(is_pow2(64));
  CHECK_FALSE(is_pow2(0));
  CHECK_FALSE(is_pow2(48));
}

TEST_CASE("heap allocator: aligned allocations and live stats") {
  HeapAllocator heap;
  void* a = heap.allocate(100, 64);
  void* b = heap.allocate(8, 8);
  REQUIRE(a != nullptr);
  REQUIRE(b != nullptr);
  CHECK(aligned(a, 64));
  CHECK(heap.live_allocations() == 2);
  CHECK(heap.live_bytes() == 108);
  CHECK(heap.total_allocations() == 2);
  heap.deallocate(a, 100);
  heap.deallocate(b, 8);
  CHECK(heap.live_allocations() == 0);
  CHECK(heap.live_bytes() == 0);
  CHECK(heap.total_allocations() == 2);  // monotonic: used by the per-frame allocation check
}

TEST_CASE("heap allocator: deallocate(nullptr) is a no-op") {
  HeapAllocator heap;
  heap.deallocate(nullptr, 0);
  CHECK(heap.live_allocations() == 0);
}

TEST_CASE("default allocator is a process-wide heap allocator") {
  Allocator& a = default_allocator();
  void* p = a.allocate(32);
  CHECK(p != nullptr);
  a.deallocate(p, 32);
  CHECK(&default_allocator() == &a);
}

TEST_CASE("linear allocator: bumps, aligns, and fails cleanly when full") {
  alignas(64) unsigned char buffer[256];
  LinearAllocator arena(buffer, sizeof(buffer));
  void* a = arena.allocate(10, 1);
  void* b = arena.allocate(16, 16);
  CHECK(a == buffer);
  CHECK(aligned(b, 16));
  CHECK(static_cast<unsigned char*>(b) >= buffer + 10);
  CHECK(arena.used() == 32);
  CHECK(arena.allocate(1000, 1) == nullptr);
  CHECK(arena.used() == 32);  // a failed allocation changes nothing
}

TEST_CASE("linear allocator: reset reuses the buffer") {
  unsigned char buffer[64];
  LinearAllocator arena(buffer, sizeof(buffer));
  void* first = arena.allocate(40, 1);
  arena.reset();
  CHECK(arena.used() == 0);
  CHECK(arena.allocate(40, 1) == first);
}

TEST_CASE("linear allocator: marker and rewind") {
  unsigned char buffer[128];
  LinearAllocator arena(buffer, sizeof(buffer));
  arena.allocate(16, 1);
  const LinearAllocator::Marker m = arena.marker();
  void* temp = arena.allocate(32, 1);
  arena.rewind(m);
  CHECK(arena.used() == 16);
  CHECK(arena.allocate(32, 1) == temp);
}

TEST_CASE("linear allocator: owning constructor takes memory from a backing allocator") {
  HeapAllocator heap;
  {
    LinearAllocator arena(1024, heap);
    CHECK(heap.live_allocations() == 1);
    CHECK(arena.capacity() == 1024);
    CHECK(arena.allocate(1024, 1) != nullptr);
    CHECK(arena.allocate(1, 1) == nullptr);
  }
  CHECK(heap.live_allocations() == 0);
}

TEST_CASE("linear allocator: zero-size allocation returns a valid pointer") {
  unsigned char buffer[16];
  LinearAllocator arena(buffer, sizeof(buffer));
  CHECK(arena.allocate(0, 1) != nullptr);
}

TEST_CASE("frame arena: previous frame stays valid for one frame") {
  HeapAllocator heap;
  FrameArena frames(256, heap);
  auto* f0 = static_cast<int*>(frames.allocate(sizeof(int), alignof(int)));
  *f0 = 1234;
  frames.begin_frame();  // frame 1
  auto* f1 = static_cast<int*>(frames.allocate(sizeof(int), alignof(int)));
  *f1 = 5678;
  CHECK(*f0 == 1234);  // frame 0 memory untouched during frame 1
  CHECK(f0 != f1);
  frames.begin_frame();  // frame 2 reuses frame 0's buffer
  auto* f2 = static_cast<int*>(frames.allocate(sizeof(int), alignof(int)));
  CHECK(f2 == f0);
  CHECK(*f1 == 5678);
  CHECK(frames.frame_index() == 2);
}

TEST_CASE("frame arena: high-water mark tracks the largest frame") {
  HeapAllocator heap;
  FrameArena frames(1024, heap);
  frames.allocate(100, 1);
  frames.begin_frame();
  frames.allocate(300, 1);
  frames.begin_frame();
  frames.allocate(50, 1);
  CHECK(frames.high_water() == 300);
}

TEST_CASE("pool allocator: fixed blocks, reuse, exhaustion") {
  HeapAllocator heap;
  PoolAllocator pool(48, 16, 4, heap);
  void* blocks[4];
  for (void*& b : blocks) {
    b = pool.allocate(48, 16);
    REQUIRE(b != nullptr);
    CHECK(aligned(b, 16));
    CHECK(pool.owns(b));
  }
  CHECK(pool.allocate(48, 16) == nullptr);
  CHECK(pool.free_count() == 0);
  pool.deallocate(blocks[2], 48);
  CHECK(pool.free_count() == 1);
  CHECK(pool.allocate(48, 16) == blocks[2]);  // LIFO reuse keeps caches warm
  for (void* b : blocks) pool.deallocate(b, 48);
  CHECK(pool.free_count() == 4);
}

TEST_CASE("pool allocator: blocks do not overlap") {
  HeapAllocator heap;
  PoolAllocator pool(32, 8, 8, heap);
  unsigned char* blocks[8];
  for (int i = 0; i < 8; ++i) {
    blocks[i] = static_cast<unsigned char*>(pool.allocate(32, 8));
    std::memset(blocks[i], i, 32);
  }
  for (int i = 0; i < 8; ++i) {
    for (int j = 0; j < 32; ++j) REQUIRE(blocks[i][j] == i);
  }
  for (unsigned char* b : blocks) pool.deallocate(b, 32);
}

TEST_CASE("pool allocator: owns rejects outside pointers") {
  HeapAllocator heap;
  PoolAllocator pool(16, 8, 2, heap);
  int outside = 0;
  CHECK_FALSE(pool.owns(&outside));
}

TEST_CASE("pool allocator: small block sizes are rounded up to hold the free-list link") {
  HeapAllocator heap;
  PoolAllocator pool(1, 1, 3, heap);
  CHECK(pool.block_size() >= sizeof(void*));
  void* a = pool.allocate(1, 1);
  void* b = pool.allocate(1, 1);
  CHECK(a != b);
  pool.deallocate(a, 1);
  pool.deallocate(b, 1);
}

TEST_CASE("pool allocator: returns memory to the backing allocator") {
  HeapAllocator heap;
  { PoolAllocator pool(64, 16, 10, heap); CHECK(heap.live_allocations() == 1); }
  CHECK(heap.live_allocations() == 0);
}
