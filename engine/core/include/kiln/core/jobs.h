#pragma once

#include <kiln/core/allocator.h>

#include <atomic>
#include <cstdint>
#include <type_traits>

namespace kiln::core {

// A job function receives its data pointer and a [begin, end) range (both 0 for plain jobs).
using JobFn = void (*)(void* data, uint32_t begin, uint32_t end);

struct Job {
  JobFn fn = nullptr;
  void* data = nullptr;
  uint32_t begin = 0;
  uint32_t end = 0;
};

// Counts outstanding jobs. run() increments it, finishing a job decrements it.
class JobCounter {
 public:
  bool done() const { return value_.load(std::memory_order_acquire) == 0; }
  int32_t pending() const { return value_.load(std::memory_order_acquire); }

 private:
  friend class JobSystem;
  std::atomic<int32_t> value_{0};
};

// Fixed pool of worker threads with per-worker lock-free work-stealing deques (Chase-Lev).
//
// - The thread that calls init() becomes worker 0 and runs jobs while it waits.
// - Each worker pops its own newest job first (cache-warm) and steals the oldest job from others.
// - Threads that are not workers submit into a small locked injection queue instead.
// - Any thread may call run() and wait(); waiting threads execute jobs instead of blocking.
// - Queue memory comes from the Allocator given to init(); run/wait/parallel_for never allocate.
// - Job execution order is not deterministic. Jobs must write to separate outputs (or reduce in a
//   fixed order afterwards) so simulation results don't depend on scheduling.
class JobSystem {
 public:
  static constexpr uint32_t kNotAWorker = ~uint32_t{0};
  static constexpr uint32_t kQueueCapacity = 8192;  // per worker; a full queue makes the pusher help

  JobSystem() = default;
  ~JobSystem();
  JobSystem(const JobSystem&) = delete;
  JobSystem& operator=(const JobSystem&) = delete;

  // Starts `extra_workers` threads (0 = run everything on the calling thread).
  bool init(uint32_t extra_workers, Allocator& allocator);
  void shutdown();

  void run(const Job& job, JobCounter* counter);
  void wait(JobCounter& counter);

  // Splits [0, count) into batches of `batch` and blocks until all are done.
  void parallel_for(uint32_t count, uint32_t batch, JobFn fn, void* data);
  template <typename F>
  void parallel_for(uint32_t count, uint32_t batch, F&& fn) {
    parallel_for(count, batch, &call_range<std::remove_reference_t<F>>, &fn);
  }

  uint32_t worker_count() const { return worker_count_; }
  // Index of the calling thread in this process's job system, or kNotAWorker.
  static uint32_t this_worker();

  // Default number of extra workers: leaves 4 hardware threads free on machines with 8 or more
  // (OS, render thread, I/O, audio), 2 on smaller machines, and always at least 1.
  static uint32_t default_extra_workers();

 private:
  struct Queue;
  struct Injection;
  struct Worker;

  template <typename F>
  static void call_range(void* data, uint32_t begin, uint32_t end) {
    (*static_cast<F*>(data))(begin, end);
  }

  bool try_get(uint32_t self, Job& job, JobCounter*& counter);
  void execute(const Job& job, JobCounter* counter);
  void worker_main(uint32_t index);
  void wake_one();

  Allocator* alloc_ = nullptr;
  Queue* queues_ = nullptr;
  Injection* injection_ = nullptr;
  Worker* threads_ = nullptr;
  uint32_t worker_count_ = 0;
  std::atomic<bool> stop_{false};
  std::atomic<int32_t> sleeping_{0};
  void* wake_ = nullptr;  // std::counting_semaphore, kept out of the header
};

}  // namespace kiln::core
