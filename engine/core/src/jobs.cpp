#include <kiln/core/assert.h>
#include <kiln/core/jobs.h>
#include <kiln/core/log.h>

#include <tracy/Tracy.hpp>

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

// Bounded ring buffer guarded by a spinlock. The owner pushes/pops at the bottom (LIFO);
// thieves take from the top (FIFO). Critical sections are a handful of instructions.
struct alignas(64) JobSystem::Queue {
  struct Entry {
    Job job;
    JobCounter* counter;
  };

  std::atomic_flag lock = ATOMIC_FLAG_INIT;
  Entry* entries = nullptr;
  uint32_t top = 0;     // next to steal
  uint32_t bottom = 0;  // next free slot
  std::atomic<uint32_t> approx_size{0};

  void acquire() {
    while (lock.test_and_set(std::memory_order_acquire)) {
      while (lock.test(std::memory_order_relaxed)) KILN_CPU_RELAX();
    }
  }
  void release() { lock.clear(std::memory_order_release); }

  bool push(const Job& job, JobCounter* counter) {
    acquire();
    const bool ok = bottom - top < kQueueCapacity;
    if (ok) {
      entries[bottom & (kQueueCapacity - 1)] = {job, counter};
      ++bottom;
      approx_size.store(bottom - top, std::memory_order_relaxed);
    }
    release();
    return ok;
  }
  bool pop(Entry& out) {
    if (approx_size.load(std::memory_order_relaxed) == 0) return false;
    acquire();
    const bool ok = bottom != top;
    if (ok) {
      --bottom;
      out = entries[bottom & (kQueueCapacity - 1)];
      approx_size.store(bottom - top, std::memory_order_relaxed);
    }
    release();
    return ok;
  }
  bool steal(Entry& out) {
    if (approx_size.load(std::memory_order_relaxed) == 0) return false;
    acquire();
    const bool ok = bottom != top;
    if (ok) {
      out = entries[top & (kQueueCapacity - 1)];
      ++top;
      approx_size.store(bottom - top, std::memory_order_relaxed);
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
  const uint32_t hw = std::thread::hardware_concurrency();
  return hw > 1 ? hw - 1 : 1;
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
        static_cast<Queue::Entry*>(alloc_->allocate(sizeof(Queue::Entry) * kQueueCapacity, alignof(Queue::Entry)));
    if (queues_[i].entries == nullptr) return false;
  }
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
    alloc_->deallocate(queues_[i].entries, sizeof(Queue::Entry) * kQueueCapacity);
    queues_[i].~Queue();
  }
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
  const uint32_t self = t_worker < worker_count_ ? t_worker : 0;
  // A full queue means the producer is far ahead: help by running queued work, then retry.
  while (!queues_[self].push(job, counter)) {
    Job other;
    JobCounter* other_counter = nullptr;
    if (try_get(self, other, other_counter)) execute(other, other_counter);
  }
  wake_one();
}

bool JobSystem::try_get(uint32_t self, Job& job, JobCounter*& counter) {
  Queue::Entry e;
  if (self < worker_count_ && queues_[self].pop(e)) {
    job = e.job;
    counter = e.counter;
    return true;
  }
  for (uint32_t k = 1; k <= worker_count_; ++k) {
    const uint32_t victim = (self + k) % worker_count_;
    if (victim == self) continue;
    if (queues_[victim].steal(e)) {
      job = e.job;
      counter = e.counter;
      return true;
    }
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

  uint32_t idle = 0;
  while (!stop_.load(std::memory_order_relaxed)) {
    Job job;
    JobCounter* counter = nullptr;
    if (try_get(index, job, counter)) {
      execute(job, counter);
      idle = 0;
      continue;
    }
    if (++idle < 256) {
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
