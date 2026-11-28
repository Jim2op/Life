#include <doctest/doctest.h>
#include <kiln/core/array.h>
#include <kiln/core/handle.h>
#include <kiln/core/hash_map.h>
#include <kiln/core/small_vector.h>
#include <kiln/core/string_id.h>

#include <map>
#include <random>
#include <string>

using namespace kiln::core;

namespace {

// Counts live instances to catch missing destructors / double destruction.
struct Tracked {
  static inline int live = 0;
  int value;
  explicit Tracked(int v = 0) : value(v) { ++live; }
  Tracked(const Tracked& o) : value(o.value) { ++live; }
  Tracked(Tracked&& o) noexcept : value(o.value) { o.value = -1; ++live; }
  Tracked& operator=(const Tracked& o) { value = o.value; return *this; }
  Tracked& operator=(Tracked&& o) noexcept { value = o.value; o.value = -1; return *this; }
  ~Tracked() { --live; }
};

}  // namespace

// ---- Array ------------------------------------------------------------------------------------

TEST_CASE("array: push, index, size, capacity growth") {
  HeapAllocator heap;
  Array<int> a(heap);
  CHECK(a.empty());
  for (int i = 0; i < 100; ++i) a.push_back(i);
  CHECK(a.size() == 100);
  CHECK(a.capacity() >= 100);
  for (int i = 0; i < 100; ++i) REQUIRE(a[i] == i);
  CHECK(a.front() == 0);
  CHECK(a.back() == 99);
}

TEST_CASE("array: uses only the given allocator and frees on destruction") {
  HeapAllocator heap;
  {
    Array<int> a(heap);
    a.reserve(10);
    CHECK(heap.live_allocations() == 1);
  }
  CHECK(heap.live_allocations() == 0);
}

TEST_CASE("array: reserve avoids reallocation") {
  HeapAllocator heap;
  Array<int> a(heap);
  a.reserve(64);
  const uint64_t before = heap.total_allocations();
  for (int i = 0; i < 64; ++i) a.push_back(i);
  CHECK(heap.total_allocations() == before);
}

TEST_CASE("array: emplace_back, pop_back and destructors") {
  Tracked::live = 0;
  {
    HeapAllocator heap;
    Array<Tracked> a(heap);
    a.emplace_back(1);
    a.emplace_back(2);
    a.emplace_back(3);
    CHECK(Tracked::live == 3);
    a.pop_back();
    CHECK(Tracked::live == 2);
    CHECK(a.back().value == 2);
  }
  CHECK(Tracked::live == 0);
}

TEST_CASE("array: growth moves elements without leaking") {
  Tracked::live = 0;
  {
    HeapAllocator heap;
    Array<Tracked> a(heap);
    for (int i = 0; i < 50; ++i) a.emplace_back(i);
    CHECK(Tracked::live == 50);
    for (int i = 0; i < 50; ++i) REQUIRE(a[i].value == i);
  }
  CHECK(Tracked::live == 0);
}

TEST_CASE("array: resize grows with default values and shrinks with destruction") {
  Tracked::live = 0;
  HeapAllocator heap;
  Array<Tracked> a(heap);
  a.resize(5);
  CHECK(a.size() == 5);
  CHECK(Tracked::live == 5);
  a.resize(2);
  CHECK(Tracked::live == 2);
  a.clear();
  CHECK(Tracked::live == 0);
  CHECK(a.capacity() >= 5);  // clear keeps capacity
}

TEST_CASE("array: erase keeps order, erase_swap is O(1)") {
  HeapAllocator heap;
  Array<int> a(heap);
  for (int i = 0; i < 5; ++i) a.push_back(i);  // 0 1 2 3 4
  a.erase(1);                                  // 0 2 3 4
  CHECK(a.size() == 4);
  CHECK(a[1] == 2);
  CHECK(a[3] == 4);
  a.erase_swap(0);  // 4 2 3
  CHECK(a.size() == 3);
  CHECK(a[0] == 4);
}

TEST_CASE("array: insert in the middle") {
  HeapAllocator heap;
  Array<int> a(heap);
  a.push_back(1);
  a.push_back(3);
  a.insert(1, 2);
  a.insert(0, 0);
  a.insert(4, 4);
  REQUIRE(a.size() == 5);
  for (int i = 0; i < 5; ++i) CHECK(a[i] == i);
}

TEST_CASE("array: range-for and find") {
  HeapAllocator heap;
  Array<int> a(heap);
  for (int i = 1; i <= 4; ++i) a.push_back(i * 10);
  int sum = 0;
  for (int v : a) sum += v;
  CHECK(sum == 100);
  CHECK(a.find(30) == 2);
  CHECK(a.find(99) == Array<int>::npos);
  CHECK(a.contains(40));
}

TEST_CASE("array: move construction steals the buffer") {
  HeapAllocator heap;
  Array<int> a(heap);
  a.push_back(7);
  const int* data = a.data();
  Array<int> b(static_cast<Array<int>&&>(a));
  CHECK(b.data() == data);
  CHECK(b.size() == 1);
  CHECK(a.empty());
  CHECK(heap.live_allocations() == 1);
}

TEST_CASE("array: move assignment frees the old buffer") {
  HeapAllocator heap;
  Array<int> a(heap), b(heap);
  a.push_back(1);
  b.push_back(2);
  b.push_back(3);
  b = static_cast<Array<int>&&>(a);
  CHECK(b.size() == 1);
  CHECK(b[0] == 1);
  CHECK(heap.live_allocations() == 1);
}

TEST_CASE("array: copy makes an independent deep copy") {
  HeapAllocator heap;
  Array<int> a(heap);
  a.push_back(1);
  Array<int> b(a);
  b[0] = 2;
  CHECK(a[0] == 1);
  CHECK(b[0] == 2);
}

TEST_CASE("array: copy assignment") {
  HeapAllocator heap;
  Array<int> a(heap), b(heap);
  for (int i = 0; i < 10; ++i) a.push_back(i);
  b.push_back(42);
  b = a;
  CHECK(b.size() == 10);
  CHECK(b[9] == 9);
}

TEST_CASE("array: default-constructed array uses the default allocator") {
  Array<int> a;
  a.push_back(5);
  CHECK(a[0] == 5);
  CHECK(&a.allocator() == &default_allocator());
}

TEST_CASE("array: works with a linear arena") {
  unsigned char buffer[1024];
  LinearAllocator arena(buffer, sizeof(buffer));
  Array<int> a(arena);
  for (int i = 0; i < 16; ++i) a.push_back(i);
  CHECK(a.size() == 16);
  CHECK(arena.used() > 0);
}

// ---- SmallVector ------------------------------------------------------------------------------

TEST_CASE("small vector: stays inline up to N without allocating") {
  HeapAllocator heap;
  SmallVector<int, 8> v(heap);
  for (int i = 0; i < 8; ++i) v.push_back(i);
  CHECK(v.is_inline());
  CHECK(heap.total_allocations() == 0);
}

TEST_CASE("small vector: spills to the allocator past N and keeps contents") {
  HeapAllocator heap;
  SmallVector<int, 4> v(heap);
  for (int i = 0; i < 10; ++i) v.push_back(i);
  CHECK_FALSE(v.is_inline());
  CHECK(heap.live_allocations() == 1);
  for (int i = 0; i < 10; ++i) REQUIRE(v[i] == i);
}

TEST_CASE("small vector: destructors run for inline and heap storage") {
  Tracked::live = 0;
  {
    HeapAllocator heap;
    SmallVector<Tracked, 2> a(heap);
    a.emplace_back(1);
    SmallVector<Tracked, 2> b(heap);
    for (int i = 0; i < 5; ++i) b.emplace_back(i);
    CHECK(Tracked::live == 6);
  }
  CHECK(Tracked::live == 0);
}

TEST_CASE("small vector: move of inline storage moves elements") {
  HeapAllocator heap;
  SmallVector<int, 4> a(heap);
  a.push_back(1);
  a.push_back(2);
  SmallVector<int, 4> b(static_cast<SmallVector<int, 4>&&>(a));
  CHECK(b.size() == 2);
  CHECK(b[1] == 2);
  CHECK(b.is_inline());
  CHECK(a.empty());
}

TEST_CASE("small vector: move of heap storage steals the buffer") {
  HeapAllocator heap;
  SmallVector<int, 2> a(heap);
  for (int i = 0; i < 6; ++i) a.push_back(i);
  const int* data = a.data();
  SmallVector<int, 2> b(static_cast<SmallVector<int, 2>&&>(a));
  CHECK(b.data() == data);
  CHECK(heap.live_allocations() == 1);
}

TEST_CASE("small vector: clear keeps heap capacity; shrink_to_fit returns inline") {
  HeapAllocator heap;
  SmallVector<int, 2> v(heap);
  for (int i = 0; i < 6; ++i) v.push_back(i);
  v.clear();
  CHECK_FALSE(v.is_inline());
  v.shrink_to_fit();
  CHECK(v.is_inline());
  CHECK(heap.live_allocations() == 0);
}

// ---- HashMap ----------------------------------------------------------------------------------

TEST_CASE("hash map: insert, find, contains") {
  HeapAllocator heap;
  HashMap<int, int> m(heap);
  CHECK(m.insert(1, 10));
  CHECK(m.insert(2, 20));
  CHECK_FALSE(m.insert(1, 99));  // existing key is not overwritten by insert
  CHECK(m.size() == 2);
  REQUIRE(m.find(1) != nullptr);
  CHECK(*m.find(1) == 10);
  CHECK(m.find(3) == nullptr);
  CHECK(m.contains(2));
}

TEST_CASE("hash map: insert_or_assign and operator[]") {
  HeapAllocator heap;
  HashMap<int, int> m(heap);
  m.insert_or_assign(5, 1);
  m.insert_or_assign(5, 2);
  CHECK(*m.find(5) == 2);
  m[7] += 3;  // default-constructs 0 then adds
  CHECK(m[7] == 3);
  CHECK(m.size() == 2);
}

TEST_CASE("hash map: erase with backward shift keeps other keys findable") {
  HeapAllocator heap;
  HashMap<int, int> m(heap);
  for (int i = 0; i < 200; ++i) m.insert(i, i * 2);
  for (int i = 0; i < 200; i += 2) REQUIRE(m.erase(i));
  CHECK_FALSE(m.erase(0));
  CHECK(m.size() == 100);
  for (int i = 0; i < 200; ++i) {
    if (i % 2 == 0) REQUIRE(m.find(i) == nullptr);
    else REQUIRE(*m.find(i) == i * 2);
  }
}

TEST_CASE("hash map: grows and rehashes past the load factor") {
  HeapAllocator heap;
  HashMap<uint64_t, uint64_t> m(heap);
  for (uint64_t i = 0; i < 10000; ++i) m.insert(i * 7919, i);
  CHECK(m.size() == 10000);
  CHECK(m.capacity() >= 10000);
  for (uint64_t i = 0; i < 10000; ++i) REQUIRE(*m.find(i * 7919) == i);
}

TEST_CASE("hash map: randomized operations match std::map") {
  HeapAllocator heap;
  HashMap<int, int> m(heap);
  std::map<int, int> ref;
  std::mt19937 rng(12345);
  for (int step = 0; step < 50000; ++step) {
    const int key = static_cast<int>(rng() % 2000);
    switch (rng() % 3) {
      case 0: m.insert_or_assign(key, step); ref[key] = step; break;
      case 1: REQUIRE(m.erase(key) == (ref.erase(key) == 1)); break;
      default: {
        const int* v = m.find(key);
        const auto it = ref.find(key);
        REQUIRE((v != nullptr) == (it != ref.end()));
        if (v) REQUIRE(*v == it->second);
      }
    }
  }
  CHECK(m.size() == ref.size());
}

TEST_CASE("hash map: iteration visits every entry once") {
  HeapAllocator heap;
  HashMap<int, int> m(heap);
  for (int i = 0; i < 64; ++i) m.insert(i, i);
  int count = 0, sum = 0;
  for (auto& entry : m) {
    ++count;
    sum += entry.value;
    CHECK(entry.key == entry.value);
  }
  CHECK(count == 64);
  CHECK(sum == 63 * 64 / 2);
}

TEST_CASE("hash map: iteration order is deterministic for the same insert sequence") {
  HeapAllocator heap;
  HashMap<int, int> a(heap), b(heap);
  for (int i = 0; i < 500; ++i) { a.insert(i * 31, i); b.insert(i * 31, i); }
  auto ia = a.begin();
  for (auto& e : b) {
    REQUIRE(ia != a.end());
    REQUIRE((*ia).key == e.key);
    ++ia;
  }
}

TEST_CASE("hash map: non-trivial values are destroyed") {
  Tracked::live = 0;
  {
    HeapAllocator heap;
    HashMap<int, Tracked> m(heap);
    for (int i = 0; i < 100; ++i) m.insert(i, Tracked{i});
    CHECK(Tracked::live == 100);
    m.erase(5);
    CHECK(Tracked::live == 99);
  }
  CHECK(Tracked::live == 0);
}

TEST_CASE("hash map: clear and reuse") {
  HeapAllocator heap;
  HashMap<int, int> m(heap);
  for (int i = 0; i < 50; ++i) m.insert(i, i);
  m.clear();
  CHECK(m.empty());
  CHECK(m.find(3) == nullptr);
  m.insert(3, 4);
  CHECK(*m.find(3) == 4);
}

TEST_CASE("hash map: reserve prevents rehash allocations") {
  HeapAllocator heap;
  HashMap<int, int> m(heap);
  m.reserve(1000);
  const uint64_t before = heap.total_allocations();
  for (int i = 0; i < 1000; ++i) m.insert(i, i);
  CHECK(heap.total_allocations() == before);
}

TEST_CASE("hash map: StringId keys") {
  HeapAllocator heap;
  HashMap<StringId, int> m(heap);
  m.insert("nose.width"_sid, 1);
  m.insert("jaw.width"_sid, 2);
  CHECK(*m.find(StringId{"jaw.width"}) == 2);
}

// ---- Handle / HandlePool ----------------------------------------------------------------------

struct Mesh {
  int id;
};

TEST_CASE("handle: default handle is invalid") {
  Handle<Mesh> h;
  CHECK_FALSE(h.valid());
  CHECK(h == Handle<Mesh>{});
}

TEST_CASE("handle pool: create, get, destroy") {
  HeapAllocator heap;
  HandlePool<Mesh> pool(heap);
  Handle<Mesh> a = pool.create(Mesh{1});
  Handle<Mesh> b = pool.create(Mesh{2});
  CHECK(a.valid());
  CHECK(a != b);
  CHECK(pool.size() == 2);
  REQUIRE(pool.get(a) != nullptr);
  CHECK(pool.get(a)->id == 1);
  CHECK(pool.destroy(a));
  CHECK(pool.get(a) == nullptr);
  CHECK_FALSE(pool.destroy(a));
  CHECK(pool.size() == 1);
  CHECK(pool.get(b)->id == 2);
}

TEST_CASE("handle pool: stale handles stay invalid after the slot is reused") {
  HeapAllocator heap;
  HandlePool<Mesh> pool(heap);
  Handle<Mesh> old = pool.create(Mesh{1});
  pool.destroy(old);
  Handle<Mesh> fresh = pool.create(Mesh{2});
  CHECK(fresh.index == old.index);  // slot reused
  CHECK(fresh.generation != old.generation);
  CHECK(pool.get(old) == nullptr);
  CHECK(pool.get(fresh)->id == 2);
}

TEST_CASE("handle pool: handles from out of range indices are rejected") {
  HeapAllocator heap;
  HandlePool<Mesh> pool(heap);
  Handle<Mesh> bogus{12345, 1};
  CHECK(pool.get(bogus) == nullptr);
  CHECK_FALSE(pool.valid(bogus));
}

TEST_CASE("handle pool: destroys values and survives growth") {
  Tracked::live = 0;
  {
    HeapAllocator heap;
    HandlePool<Tracked> pool(heap);
    Array<Handle<Tracked>> handles(heap);
    for (int i = 0; i < 300; ++i) handles.push_back(pool.create(Tracked{i}));
    for (int i = 0; i < 300; ++i) REQUIRE(pool.get(handles[i])->value == i);
    for (int i = 0; i < 300; i += 3) pool.destroy(handles[i]);
    CHECK(Tracked::live == 200);
  }
  CHECK(Tracked::live == 0);
}

TEST_CASE("handle pool: for_each visits live values only") {
  HeapAllocator heap;
  HandlePool<Mesh> pool(heap);
  Handle<Mesh> a = pool.create(Mesh{1});
  pool.create(Mesh{2});
  pool.create(Mesh{3});
  pool.destroy(a);
  int sum = 0;
  pool.for_each([&](Handle<Mesh>, Mesh& m) { sum += m.id; });
  CHECK(sum == 5);
}

TEST_CASE("handle: typed handles do not mix") {
  struct Texture {};
  static_assert(!std::is_convertible_v<Handle<Mesh>, Handle<Texture>>);
  CHECK(sizeof(Handle<Mesh>) == 8);
}
