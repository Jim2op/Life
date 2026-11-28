#pragma once

#include <kiln/core/array.h>
#include <kiln/core/jobs.h>
#include <kiln/scene/world.h>

namespace kiln::scene {

struct SystemContext {
  World& world;
  core::JobSystem& jobs;
  float dt;
  void* user;
};

struct SystemDesc {
  const char* name = "system";
  Signature reads = 0;   // components/resources read
  Signature writes = 0;  // components/resources written (implies read)
  void (*run)(SystemContext& ctx) = nullptr;
  void* user = nullptr;
};

// Groups systems into stages. A system runs after every earlier-declared system it conflicts with
// (one writes what the other reads or writes); systems in the same stage run in parallel as jobs.
// Results therefore match running the systems one by one in declaration order.
class Scheduler {
 public:
  explicit Scheduler(core::Allocator& allocator = core::default_allocator());
  uint32_t add(const SystemDesc& desc);  // returns the system index
  void build();
  void run(World& world, core::JobSystem& jobs, float dt);

  uint32_t system_count() const { return static_cast<uint32_t>(systems_.size()); }
  uint32_t stage_count() const { return stage_count_; }
  uint32_t stage_of(uint32_t system) const { return stage_[system]; }

 private:
  core::Array<SystemDesc> systems_;
  core::Array<uint32_t> stage_;
  uint32_t stage_count_ = 0;
  bool built_ = false;
};

// Helper: signature bits for component types, e.g. reads = sig<Position, Velocity>(world).
template <typename... Ts>
Signature sig(const World& w) {
  return (Signature{0} | ... | bit(w.id<Ts>()));
}

}  // namespace kiln::scene
