#include <doctest/doctest.h>
#include <kiln/core/allocator.h>
#include <kiln/core/jobs.h>

#include <atomic>
#include <chrono>
#include <memory>
#include <mutex>
#include <set>
#include <thread>
#include <vector>

using namespace kiln::core;

namespace {

struct System {
  HeapAllocator heap;
  JobSystem jobs;
  explicit System(uint32_t workers = 4) { REQUIRE(jobs.init(workers, heap)); }
  ~System() { jobs.shutdown(); }
};

void increment(void* data, uint32_t, uint32_t) { static_cast<std::atomic<int>*>(data)->fetch_add(1); }

// Marks slot[begin..end) once each. A slot seen twice means a duplicated job.
struct Marks {
  std::unique_ptr<std::atomic<uint32_t>[]> slots;
  size_t count;
  explicit Marks(size_t n) : slots(new std::atomic<uint32_t>[n]), count(n) {
    for (size_t i = 0; i < n; ++i) slots[i].store(0, std::memory_order_relaxed);
  }
  size_t wrong() const {
    size_t bad = 0;
    for (size_t i = 0; i < count; ++i) bad += slots[i].load() != 1;
    return bad;
  }
};

void mark_range(void* data, uint32_t begin, uint32_t end) {
  auto* marks = static_cast<Marks*>(data);
  for (uint32_t i = begin; i < end; ++i) marks->slots[i].fetch_add(1, std::memory_order_relaxed);
}

}  // namespace

TEST_CASE("jobs: init reports worker count including the calling thread") {
  System s(3);
  CHECK(s.jobs.worker_count() == 4);
  CHECK(JobSystem::this_worker() == 0);
}

TEST_CASE("jobs: init with 0 extra workers runs everything on the caller") {
  HeapAllocator heap;
  JobSystem jobs;
  REQUIRE(jobs.init(0, heap));
  std::atomic<int> n{0};
  JobCounter c;
  for (int i = 0; i < 100; ++i) jobs.run({&increment, &n}, &c);
  jobs.wait(c);
  CHECK(n == 100);
  jobs.shutdown();
}

TEST_CASE("jobs: a single job runs and its counter reaches zero") {
  System s;
  std::atomic<int> n{0};
  JobCounter c;
  s.jobs.run({&increment, &n}, &c);
  s.jobs.wait(c);
  CHECK(n == 1);
  CHECK(c.done());
}

TEST_CASE("jobs: waiting on an untouched counter returns immediately") {
  System s;
  JobCounter c;
  s.jobs.wait(c);
  CHECK(c.done());
}

TEST_CASE("jobs: jobs without a counter still run") {
  System s;
  std::atomic<int> n{0};
  for (int i = 0; i < 50; ++i) s.jobs.run({&increment, &n}, nullptr);
  // Use a counter job afterwards as a fence: wait until all queues have drained.
  for (int spin = 0; spin < 2000 && n.load() < 50; ++spin) std::this_thread::sleep_for(std::chrono::milliseconds(1));
  CHECK(n == 50);
}

TEST_CASE("jobs: stress, 1M jobs from one thread, none lost or duplicated") {
  System s(7);
  constexpr uint32_t kJobs = 1'000'000;
  Marks marks(kJobs);
  JobCounter c;
  const auto t0 = std::chrono::steady_clock::now();
  for (uint32_t i = 0; i < kJobs; ++i) s.jobs.run({&mark_range, &marks, i, i + 1}, &c);
  s.jobs.wait(c);
  const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
  MESSAGE("1M single jobs on " << s.jobs.worker_count() << " threads: " << ms << " ms");
  CHECK(c.done());
  CHECK(marks.wrong() == 0);
}

namespace {
struct Spawner {
  JobSystem* jobs;
  Marks* marks;
  JobCounter* counter;
};
void spawn_children(void* data, uint32_t begin, uint32_t end) {
  auto* sp = static_cast<Spawner*>(data);
  for (uint32_t i = begin; i < end; ++i) sp->jobs->run({&mark_range, sp->marks, i, i + 1}, sp->counter);
}
}  // namespace

TEST_CASE("jobs: stress, jobs spawning jobs from every worker (1M leaves)") {
  System s(7);
  constexpr uint32_t kParents = 1000, kChildren = 1000;
  Marks marks(kParents * kChildren);
  JobCounter c;
  Spawner sp{&s.jobs, &marks, &c};
  for (uint32_t p = 0; p < kParents; ++p) s.jobs.run({&spawn_children, &sp, p * kChildren, (p + 1) * kChildren}, &c);
  s.jobs.wait(c);
  CHECK(marks.wrong() == 0);
}

TEST_CASE("jobs: stress, many threads submitting at once") {
  System s(4);
  constexpr uint32_t kPerThread = 100'000;
  constexpr int kThreads = 4;
  Marks marks(kPerThread * kThreads);
  JobCounter c;
  std::vector<std::thread> submitters;
  for (int t = 0; t < kThreads; ++t) {
    submitters.emplace_back([&, t] {
      for (uint32_t i = 0; i < kPerThread; ++i) {
        const uint32_t slot = t * kPerThread + i;
        s.jobs.run({&mark_range, &marks, slot, slot + 1}, &c);
      }
    });
  }
  for (auto& th : submitters) th.join();
  s.jobs.wait(c);
  CHECK(marks.wrong() == 0);
}

TEST_CASE("jobs: parallel_for covers every index exactly once") {
  System s;
  for (uint32_t count : {0u, 1u, 7u, 64u, 1000u, 100'003u}) {
    for (uint32_t batch : {1u, 3u, 64u, 5000u}) {
      Marks marks(count == 0 ? 1 : count);
      s.jobs.parallel_for(count, batch, &mark_range, &marks);
      if (count == 0) {
        REQUIRE(marks.slots[0].load() == 0);
      } else {
        REQUIRE(marks.wrong() == 0);
      }
    }
  }
}

TEST_CASE("jobs: parallel_for with a lambda computes a sum") {
  System s;
  constexpr uint32_t kCount = 1 << 20;
  std::atomic<uint64_t> total{0};
  s.jobs.parallel_for(kCount, 4096, [&](uint32_t begin, uint32_t end) {
    uint64_t local = 0;
    for (uint32_t i = begin; i < end; ++i) local += i;
    total.fetch_add(local);
  });
  CHECK(total == uint64_t{kCount} * (kCount - 1) / 2);
}

TEST_CASE("jobs: work is spread across several threads") {
  System s(3);
  std::mutex m;
  std::set<std::thread::id> ids;
  s.jobs.parallel_for(256, 1, [&](uint32_t, uint32_t) {
    std::this_thread::sleep_for(std::chrono::microseconds(200));
    std::lock_guard lock(m);
    ids.insert(std::this_thread::get_id());
  });
  CHECK(ids.size() > 1);
}

TEST_CASE("jobs: this_worker inside jobs is a valid index") {
  System s(3);
  std::atomic<int> bad{0};
  s.jobs.parallel_for(1000, 1, [&](uint32_t, uint32_t) {
    if (JobSystem::this_worker() >= s.jobs.worker_count()) bad.fetch_add(1);
  });
  CHECK(bad == 0);
  CHECK(JobSystem::this_worker() == 0);
}

TEST_CASE("jobs: a foreign thread is not a worker but can still submit and wait") {
  System s(2);
  std::atomic<int> n{0};
  std::thread outside([&] {
    CHECK(JobSystem::this_worker() == JobSystem::kNotAWorker);
    JobCounter c;
    for (int i = 0; i < 1000; ++i) s.jobs.run({&increment, &n}, &c);
    s.jobs.wait(c);
  });
  outside.join();
  CHECK(n == 1000);
}

TEST_CASE("jobs: nested wait inside a job does not deadlock") {
  System s(2);
  std::atomic<int> n{0};
  s.jobs.parallel_for(8, 1, [&](uint32_t, uint32_t) {
    JobCounter inner;
    for (int i = 0; i < 100; ++i) s.jobs.run({&increment, &n}, &inner);
    s.jobs.wait(inner);
  });
  CHECK(n == 800);
}

TEST_CASE("jobs: no heap allocations after init (master plan 3.3)") {
  HeapAllocator heap;
  JobSystem jobs;
  REQUIRE(jobs.init(3, heap));
  const uint64_t before = heap.total_allocations();
  const uint64_t global_before = default_allocator().total_allocations();
  std::atomic<int> n{0};
  JobCounter c;
  for (int i = 0; i < 20000; ++i) jobs.run({&increment, &n}, &c);
  jobs.wait(c);
  jobs.parallel_for(10000, 16, [&](uint32_t b, uint32_t e) { n.fetch_add(static_cast<int>(e - b)); });
  CHECK(heap.total_allocations() == before);
  CHECK(default_allocator().total_allocations() == global_before);
  CHECK(n == 30000);
  jobs.shutdown();
}

TEST_CASE("jobs: init and shutdown can repeat") {
  HeapAllocator heap;
  for (int round = 0; round < 3; ++round) {
    JobSystem jobs;
    REQUIRE(jobs.init(2, heap));
    std::atomic<int> n{0};
    jobs.parallel_for(100, 10, [&](uint32_t b, uint32_t e) { n.fetch_add(static_cast<int>(e - b)); });
    CHECK(n == 100);
    jobs.shutdown();
  }
  CHECK(heap.live_allocations() == 0);
}

TEST_CASE("jobs: perf, parallel_for over 4M items in batches of 1024") {
  System s(7);
  constexpr uint32_t kCount = 4u << 20;
  std::unique_ptr<float[]> values(new float[kCount]);
  const auto t0 = std::chrono::steady_clock::now();
  s.jobs.parallel_for(kCount, 1024, [&](uint32_t begin, uint32_t end) {
    for (uint32_t i = begin; i < end; ++i) values[i] = static_cast<float>(i) * 0.5f + 1.0f;
  });
  const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
  MESSAGE("parallel_for 4M items / 4096 jobs: " << ms << " ms");
  CHECK(values[kCount - 1] == static_cast<float>(kCount - 1) * 0.5f + 1.0f);
}
