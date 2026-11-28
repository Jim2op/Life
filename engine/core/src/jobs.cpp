#include <kiln/core/assert.h>
#include <kiln/core/jobs.h>
#include <kiln/core/log.h>

#include <tracy/Tracy.hpp>

#include <chrono>
#include <cstdio>
#include <new>
#include <semaphore>
#include <thread>

#if defined(_M_X64) || defined(__SSE2__)
#include <immintrin.h>
#define KILN_CPU_RELAX() _mm_pause()
#else
#define KILN_CPU_RELAX() std::this_thread::yield()
#endif

#if defined(_MSC_VER)
#pragma warning(disable : 4324)  // Queue is padded to a cache line on purpose (no false sharing)
#endif

namespace kiln::core {

namespace {
thread_local uint32_t t_worker = JobSystem::kNotAWorker;
using Semaphore = std::counting_semaphore<1 << 20>;
}  // namespace

// One queued job, stored as four atomic words so a thief may read a slot speculatively (before
// its CAS on `top`) without a data race. If the CAS succeeds, the owner cannot have overwritten the
// slot in between: reusing slot t needs top > t, which only a successful CAS can make true.
struct PackedEntry {
  std::atomic<uint64_t> w[4];

  void store(const Job& job, JobCounter* counter) {
    w[0].store(reinterpret_cast<uintptr_t>(job.fn), std::memory_order_relaxed);
    w[1].store(reinterpret_cast<uintptr_t>(job.data), std::memory_order_relaxed);
    w[2].store((uint64_t{job.end} << 32) | job.begin, std::memory_order_relaxed);
    w[3].store(reinterpret_cast<uintptr_t>(counter), std::memory_order_relaxed);
  }
  void load(Job& job, JobCounter*& counter) const {
    job.fn = reinterpret_cast<JobFn>(static_cast<uintptr_t>(w[0].load(std::memory_order_relaxed)));
    job.data = reinterpret_cast<void*>(static_cast<uintptr_t>(w[1].load(std::memory_order_relaxed)));
    const uint64_t range = w[2].load(std::memory_order_relaxed);
    job.begin = static_cast<uint32_t>(range);
    job.end = static_cast<uint32_t>(range >> 32);
    counter = reinterpret_cast<JobCounter*>(static_cast<uintptr_t>(w[3].load(std::memory_order_relaxed)));
  }
};

// Bounded Chase-Lev work-stealing deque (Le, Pop, Cohen, Zappa Nardelli, PPoPP 2013).
// Only the owning worker calls push/pop; any thread may call steal.
struct alignas(64) JobSystem::Queue {
  alignas(64) std::atomic<int64_t> top{0};
  alignas(64) std::atomic<int64_t> bottom{0};
  PackedEntry* entries = nullptr;

  static constexpr int64_t kMask = kQueueCapacity - 1;

  bool push(const Job& job, JobCounter* counter) {
    const int64_t b = bottom.load(std::memory_order_relaxed);
    const int64_t t = top.load(std::memory_order_acquire);
    if (b - t >= static_cast<int64_t>(kQueueCapacity)) return false;
    entries[b & kMask].store(job, counter);
    std::atomic_thread_fence(std::memory_order_release);
    bottom.store(b + 1, std::memory_order_relaxed);
    return true;
  }

  bool pop(Job& job, JobCounter*& counter) {
    const int64_t b = bottom.load(std::memory_order_relaxed) - 1;
    bottom.store(b, std::memory_order_relaxed);
    std::atomic_thread_fence(std::memory_order_seq_cst);
    int64_t t = top.load(std::memory_order_relaxed);
    if (t > b) {  // empty
      bottom.store(b + 1, std::memory_order_relaxed);
      return false;
    }
    entries[b & kMask].load(job, counter);
    if (t == b) {  // last element: race thieves for it
      const bool won = top.compare_exchange_strong(t, t + 1, std::memory_order_seq_cst, std::memory_order_relaxed);
      bottom.store(b + 1, std::memory_order_relaxed);
      return won;
    }
    return true;
  }

  bool steal(Job& job, JobCounter*& counter) {
    int64_t t = top.load(std::memory_order_acquire);
    std::atomic_thread_fence(std::memory_order_seq_cst);
    const int64_t b = bottom.load(std::memory_order_acquire);
    if (t >= b) return false;
    entries[t & kMask].load(job, counter);
    return top.compare_exchange_strong(t, t + 1, std::memory_order_seq_cst, std::memory_order_relaxed);
  }

  bool maybe_nonempty() const {
    return bottom.load(std::memory_order_relaxed) > top.load(std::memory_order_relaxed);
  }
};

// Jobs submitted by threads that are not workers (I/O thread, tools, tests). Rare path: a small
// ring under a spinlock, drained by workers when their own deque is empty.
struct JobSystem::Injection {
  struct Entry {
    Job job;
    JobCounter* counter;
  };
  std::atomic_flag lock = ATOMIC_FLAG_INIT;
  Entry* entries = nullptr;
  uint32_t head = 0;
  uint32_t count = 0;
  std::atomic<uint32_t> approx{0};

  void acquire() {
    while (lock.test_and_set(std::memory_order_acquire)) {
      while (lock.test(std::memory_order_relaxed)) KILN_CPU_RELAX();
    }
  }
  void release() { lock.clear(std::memory_order_release); }
  bool push(const Job& job, JobCounter* counter) {
    acquire();
    const bool ok = count < kQueueCapacity;
    if (ok) {
      entries[(head + count) & (kQueueCapacity - 1)] = {job, counter};
      approx.store(++count, std::memory_order_relaxed);
    }
    release();
    return ok;
  }
  bool pop(Job& job, JobCounter*& counter) {
    if (approx.load(std::memory_order_relaxed) == 0) return false;
    acquire();
    const bool ok = count > 0;
    if (ok) {
      const Entry& e = entries[head];
      job = e.job;
      counter = e.counter;
      head = (head + 1) & (kQueueCapacity - 1);
      approx.store(--count, std::memory_order_relaxed);
    }
    release();
    return ok;
  }
};

struct JobSystem::Worker {
  std::thread thread;
};

JobSystem::~JobSystem() { shutdown(); }

uint32_t JobSystem::this_worker() { return t_worker; }

uint32_t JobSystem::default_extra_workers() {
  // Leave hardware threads free for the OS, the render thread, file I/O and audio. Measured on a
  // 16-thread laptop (M4 perf probe): all 16 threads -> p99 5.7 ms / max 30 ms frame spikes from
  // preemption; 12 threads -> same median, max 1.0 ms.
  // Also count physical cores, not SMT threads: two busy job threads on one core slow each other
  // down (M6 probe on an 8-core/16-thread Ryzen: physics step 3.3 ms with 4-6 threads, 3.5 ms
  // with 13, and some processes landed at 7 ms). Assume 2-way SMT when there are 8+ threads.
  const uint32_t hw = std::thread::hardware_concurrency();
  if (hw >= 8) return hw / 2 - 1;  // one thread per physical core, the caller included
  return hw > 2 ? hw - 2 : 1;
}

bool JobSystem::init(uint32_t extra_workers, Allocator& allocator) {
  ZoneScoped;
  KILN_ASSERT_MSG(worker_count_ == 0, "JobSystem::init called twice");
  alloc_ = &allocator;
  worker_count_ = extra_workers + 1;
  stop_.store(false);
  sleeping_.store(0);

  queues_ = static_cast<Queue*>(alloc_->allocate(sizeof(Queue) * worker_count_, alignof(Queue)));
  if (queues_ == nullptr) return false;
  for (uint32_t i = 0; i < worker_count_; ++i) {
    new (&queues_[i]) Queue();
    queues_[i].entries =
        static_cast<PackedEntry*>(alloc_->allocate(sizeof(PackedEntry) * kQueueCapacity, alignof(PackedEntry)));
    if (queues_[i].entries == nullptr) return false;
    for (uint32_t e = 0; e < kQueueCapacity; ++e) new (&queues_[i].entries[e]) PackedEntry();
  }
  injection_ = new (alloc_->allocate(sizeof(Injection), alignof(Injection))) Injection();
  injection_->entries = static_cast<Injection::Entry*>(
      alloc_->allocate(sizeof(Injection::Entry) * kQueueCapacity, alignof(Injection::Entry)));
  if (injection_->entries == nullptr) return false;
  wake_ = new (alloc_->allocate(sizeof(Semaphore), alignof(Semaphore))) Semaphore(0);

  t_worker = 0;
  threads_ = static_cast<Worker*>(alloc_->allocate(sizeof(Worker) * worker_count_, alignof(Worker)));
  for (uint32_t i = 1; i < worker_count_; ++i) {
    new (&threads_[i]) Worker();
    threads_[i].thread = std::thread([this, i] { worker_main(i); });
  }
  KILN_LOG_INFO("jobs", "job system started: %u threads (incl. caller)", worker_count_);
  return true;
}

void JobSystem::shutdown() {
  if (worker_count_ == 0) return;
  ZoneScoped;
  stop_.store(true);
  auto* sem = static_cast<Semaphore*>(wake_);
  sem->release(static_cast<ptrdiff_t>(worker_count_));
  for (uint32_t i = 1; i < worker_count_; ++i) {
    threads_[i].thread.join();
    threads_[i].~Worker();
  }
  // Run anything still queued so counters are never left pending.
  Job job;
  JobCounter* counter = nullptr;
  while (try_get(0, job, counter)) execute(job, counter);

  alloc_->deallocate(threads_, sizeof(Worker) * worker_count_);
  for (uint32_t i = 0; i < worker_count_; ++i) {
    alloc_->deallocate(queues_[i].entries, sizeof(PackedEntry) * kQueueCapacity);
    queues_[i].~Queue();
  }
  alloc_->deallocate(injection_->entries, sizeof(Injection::Entry) * kQueueCapacity);
  injection_->~Injection();
  alloc_->deallocate(injection_, sizeof(Injection));
  injection_ = nullptr;
  alloc_->deallocate(queues_, sizeof(Queue) * worker_count_);
  sem->~Semaphore();
  alloc_->deallocate(wake_, sizeof(Semaphore));
  wake_ = nullptr;
  queues_ = nullptr;
  threads_ = nullptr;
  worker_count_ = 0;
  if (t_worker == 0) t_worker = kNotAWorker;
}

void JobSystem::wake_one() {
  if (sleeping_.load(std::memory_order_seq_cst) > 0) static_cast<Semaphore*>(wake_)->release();
}

void JobSystem::run(const Job& job, JobCounter* counter) {
  KILN_ASSERT(job.fn != nullptr);
  if (counter != nullptr) counter->value_.fetch_add(1, std::memory_order_relaxed);
  const uint32_t self = t_worker < worker_count_ ? t_worker : kNotAWorker;
  // A full queue means the producer is far ahead: help by running queued work, then retry.
  for (;;) {
    const bool pushed = self != kNotAWorker ? queues_[self].push(job, counter) : injection_->push(job, counter);
    if (pushed) break;
    Job other;
    JobCounter* other_counter = nullptr;
    if (try_get(self, other, other_counter)) execute(other, other_counter);
    else KILN_CPU_RELAX();
  }
  wake_one();
}

bool JobSystem::try_get(uint32_t self, Job& job, JobCounter*& counter) {
  if (self < worker_count_ && queues_[self].pop(job, counter)) return true;
  if (injection_->pop(job, counter)) return true;
  for (uint32_t k = 1; k <= worker_count_; ++k) {
    const uint32_t victim = self < worker_count_ ? (self + k) % worker_count_ : k - 1;
    if (victim == self) continue;
    // A failed CAS means another thread took that job; move on rather than spin on one victim.
    if (queues_[victim].maybe_nonempty() && queues_[victim].steal(job, counter)) return true;
  }
  return false;
}

void JobSystem::execute(const Job& job, JobCounter* counter) {
  {
    ZoneScopedN("Job");
    job.fn(job.data, job.begin, job.end);
  }
  if (counter != nullptr) counter->value_.fetch_sub(1, std::memory_order_acq_rel);
}

void JobSystem::wait(JobCounter& counter) {
  ZoneScoped;
  const uint32_t self = t_worker < worker_count_ ? t_worker : kNotAWorker;
  uint32_t idle = 0;
  while (!counter.done()) {
    Job job;
    JobCounter* c = nullptr;
    if (try_get(self, job, c)) {
      execute(job, c);
      idle = 0;
    } else if (++idle < 64) {
      KILN_CPU_RELAX();
    } else {
      std::this_thread::yield();
    }
  }
}

void JobSystem::parallel_for(uint32_t count, uint32_t batch, JobFn fn, void* data) {
  if (count == 0) return;
  ZoneScoped;
  if (batch == 0) batch = 1;
  JobCounter counter;
  for (uint32_t begin = 0; begin < count; begin += batch) {
    const uint32_t end = count - begin < batch ? count : begin + batch;
    run(Job{fn, data, begin, end}, &counter);
  }
  wait(counter);
}

void JobSystem::worker_main(uint32_t index) {
  t_worker = index;
  char name[32];
  std::snprintf(name, sizeof(name), "Job worker %u", index);
  tracy::SetThreadName(name);
  auto* sem = static_cast<Semaphore*>(wake_);

  // Idle workers spin for a short, time-bounded window before sleeping: frames issue several
  // parallel_for calls with short serial gaps between them, and waking a sleeping thread costs an
  // OS round trip with unpredictable latency (measured: 1.7-5.5 ms swings in the physics step).
  using clock = std::chrono::steady_clock;
  constexpr auto kSpinWindow = std::chrono::microseconds(200);
  uint32_t idle = 0;
  clock::time_point idle_since{};
  while (!stop_.load(std::memory_order_relaxed)) {
    Job job;
    JobCounter* counter = nullptr;
    if (try_get(index, job, counter)) {
      execute(job, counter);
      idle = 0;
      continue;
    }
    if (idle++ == 0) idle_since = clock::now();
    if ((idle & 63) != 0 || clock::now() - idle_since < kSpinWindow) {
      KILN_CPU_RELAX();
      continue;
    }
    // Announce we're going to sleep, then re-check so a push between the check and the sleep
    // is never missed (the pusher reads sleeping_ after its push).
    sleeping_.fetch_add(1, std::memory_order_seq_cst);
    if (try_get(index, job, counter)) {
      sleeping_.fetch_sub(1, std::memory_order_seq_cst);
      execute(job, counter);
      idle = 0;
      continue;
    }
    sem->acquire();
    sleeping_.fetch_sub(1, std::memory_order_seq_cst);
    idle = 0;
  }
  t_worker = kNotAWorker;
}

}  // namespace kiln::core
