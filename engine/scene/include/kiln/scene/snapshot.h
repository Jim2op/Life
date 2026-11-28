#pragma once

#include <kiln/core/array.h>
#include <kiln/math/math.h>

#include <atomic>
#include <cstdint>

namespace kiln::scene {

// Lock-free triple buffer: one producer thread publishes whole values, one consumer thread reads the
// newest published value. Neither side ever waits or sees a half-written value.
template <typename T>
class TripleBuffer {
 public:
  T& write_buffer() { return buffers_[write_]; }
  void publish() {
    const uint32_t prev = ready_.exchange(write_ | kFresh, std::memory_order_acq_rel);
    write_ = prev & kIndexMask;
  }
  // The newest published value (the same one again if nothing new was published).
  const T& read_latest() {
    if (ready_.load(std::memory_order_acquire) & kFresh) {
      const uint32_t prev = ready_.exchange(read_, std::memory_order_acq_rel);
      read_ = prev & kIndexMask;
    }
    return buffers_[read_];
  }
  bool has_new() const { return (ready_.load(std::memory_order_acquire) & kFresh) != 0; }

 private:
  static constexpr uint32_t kIndexMask = 3;
  static constexpr uint32_t kFresh = 4;
  T buffers_[3];
  uint32_t write_ = 0;
  uint32_t read_ = 1;
  std::atomic<uint32_t> ready_{2};
};

// What the renderer needs from one simulation frame (game -> render decoupling, master plan §2).
struct RenderItem {
  math::Mat4 world;
  uint64_t mesh = 0;      // AssetId value
  uint64_t material = 0;  // StringId / material id
};

struct RenderSnapshot {
  uint64_t frame = 0;
  float alpha = 0.0f;  // interpolation factor already applied to `world`
  math::Mat4 view;
  math::Mat4 projection;
  core::Array<RenderItem> items;  // capacity is kept between frames: no steady-state allocations
};

using SnapshotBuffer = TripleBuffer<RenderSnapshot>;

// Fixed-timestep accumulator. Simulation runs in whole steps; rendering interpolates with alpha().
class FixedStepClock {
 public:
  explicit FixedStepClock(double step_seconds = 1.0 / 60.0, uint32_t max_steps = 8)
      : step_(step_seconds), max_steps_(max_steps) {}

  // Adds real elapsed time; returns how many simulation steps to run now. If the simulation falls
  // too far behind (e.g. after a breakpoint), the backlog beyond max_steps is dropped.
  uint32_t advance(double elapsed_seconds);
  float alpha() const { return static_cast<float>(accumulator_ / step_); }
  double step() const { return step_; }
  uint64_t total_steps() const { return total_steps_; }
  double dropped_seconds() const { return dropped_; }

 private:
  double step_;
  uint32_t max_steps_;
  double accumulator_ = 0.0;
  uint64_t total_steps_ = 0;
  double dropped_ = 0.0;
};

}  // namespace kiln::scene
