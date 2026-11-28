#include <kiln/scene/scheduler.h>

#include <tracy/Tracy.hpp>

#include <cstring>

namespace kiln::scene {

Scheduler::Scheduler(core::Allocator& a) : systems_(a), stage_(a) {}

uint32_t Scheduler::add(const SystemDesc& desc) {
  KILN_ASSERT(desc.run != nullptr);
  systems_.push_back(desc);
  built_ = false;
  return static_cast<uint32_t>(systems_.size() - 1);
}

void Scheduler::build() {
  stage_.resize(systems_.size());
  stage_count_ = 0;
  for (uint32_t i = 0; i < systems_.size(); ++i) {
    const SystemDesc& s = systems_[i];
    const Signature s_touch = s.reads | s.writes;
    uint32_t stage = 0;
    for (uint32_t j = 0; j < i; ++j) {
      const SystemDesc& o = systems_[j];
      const bool conflict = (s.writes & (o.reads | o.writes)) != 0 || (s_touch & o.writes) != 0;
      if (conflict && stage_[j] + 1 > stage) stage = stage_[j] + 1;
    }
    stage_[i] = stage;
    if (stage + 1 > stage_count_) stage_count_ = stage + 1;
  }
  built_ = true;
}

namespace {
struct StageJob {
  const SystemDesc* system;
  World* world;
  core::JobSystem* jobs;
  float dt;
};
void run_system(void* data, uint32_t, uint32_t) {
  auto* j = static_cast<StageJob*>(data);
  ZoneScopedN("System");
  ZoneName(j->system->name, std::strlen(j->system->name));
  SystemContext ctx{*j->world, *j->jobs, j->dt, j->system->user};
  j->system->run(ctx);
}
}  // namespace

void Scheduler::run(World& world, core::JobSystem& jobs, float dt) {
  ZoneScoped;
  if (!built_) build();
  constexpr uint32_t kMaxParallel = 64;
  StageJob batch[kMaxParallel];
  for (uint32_t stage = 0; stage < stage_count_; ++stage) {
    uint32_t n = 0;
    core::JobCounter counter;
    for (uint32_t i = 0; i < systems_.size(); ++i) {
      if (stage_[i] != stage) continue;
      batch[n] = {&systems_[i], &world, &jobs, dt};
      if (n + 1 == kMaxParallel) {  // flush a full batch
        for (uint32_t k = 0; k < n + 1; ++k) jobs.run({&run_system, &batch[k]}, &counter);
        jobs.wait(counter);
        n = 0;
        continue;
      }
      ++n;
    }
    if (n == 1) {
      run_system(&batch[0], 0, 0);  // no point paying for a job
    } else {
      for (uint32_t k = 0; k < n; ++k) jobs.run({&run_system, &batch[k]}, &counter);
      jobs.wait(counter);
    }
  }
}

}  // namespace kiln::scene
