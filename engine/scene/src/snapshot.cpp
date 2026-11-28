#include <kiln/scene/snapshot.h>

namespace kiln::scene {

uint32_t FixedStepClock::advance(double elapsed) {
  if (elapsed < 0) elapsed = 0;
  accumulator_ += elapsed;
  uint32_t steps = 0;
  while (accumulator_ >= step_ && steps < max_steps_) {
    accumulator_ -= step_;
    ++steps;
  }
  if (accumulator_ >= step_) {  // spiral of death guard
    const double whole = static_cast<double>(static_cast<uint64_t>(accumulator_ / step_)) * step_;
    dropped_ += whole;
    accumulator_ -= whole;
  }
  total_steps_ += steps;
  return steps;
}

}  // namespace kiln::scene
