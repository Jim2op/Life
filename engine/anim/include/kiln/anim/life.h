#pragma once

// The "life layer" (sub-plan 01 M5): procedural additive motion so a character is never perfectly
// still. Breathing (rate/depth follow exertion), idle weight shifts and sway with feet kept planted
// by IK, head drift, eye saccades and blinks. Seeded per character (crowds never move in sync) and
// deterministic. Generated motion, no assets (see data/source/LICENSES.md).

#include <kiln/anim/skeleton.h>

#include <cstdint>

namespace kiln::anim {

enum class LifeLod : uint8_t {
  Full,  // everything
  Mid,   // breathing + weight shift (with foot IK)
  Off,   // nothing applied (timers still advance so switching LOD doesn't pop)
};

class LifeLayer {
 public:
  // Resolves the joints it drives by name (pelvis, spine_01..03, neck_01, head, eyes, clavicles,
  // thigh/calf/foot). Missing joints are skipped.
  void init(const Skeleton& skeleton, uint64_t seed);

  // exertion: 0 calm .. 1 after a sprint. Rises within ~2 s, eases back over ~30 s.
  void update(float dt, float exertion);

  // Adds life motion on top of `local` (the animated pose). `model` is scratch space with
  // joint_count entries and holds the final model pose on return.
  void apply(const Skeleton& skeleton, Transform* local, Transform* model, LifeLod lod) const;

  float breath() const;            // 0 exhaled .. 1 inhaled (drive a chest/belly morph with it)
  float blink() const;             // 0 open .. 1 closed (eyelid morph / FACS blink)
  float breaths_per_minute() const;
  float exertion() const { return exertion_smoothed_; }
  double time() const { return time_; }

 private:
  float noise(uint32_t channel, float x) const;
  float next_random();  // [0, 1)

  int32_t pelvis_ = -1, spine1_ = -1, spine2_ = -1, spine3_ = -1, neck_ = -1, head_ = -1;
  int32_t eye_l_ = -1, eye_r_ = -1, clav_l_ = -1, clav_r_ = -1;
  int32_t thigh_l_ = -1, calf_l_ = -1, foot_l_ = -1, thigh_r_ = -1, calf_r_ = -1, foot_r_ = -1;

  uint64_t seed_ = 1;
  uint64_t rng_ = 1;
  double time_ = 0.0;
  float rate_scale_ = 1.0f;   // per-character breathing rate variation
  float amp_scale_ = 1.0f;    // per-character motion amplitude
  float breath_phase_ = 0.0f;
  float exertion_smoothed_ = 0.0f;
  float next_blink_ = 3.0f;   // seconds until the next blink starts
  float blink_t_ = -1.0f;     // time into the current blink, -1 when not blinking
  float next_saccade_ = 0.5f;
  float gaze_target_[2] = {0, 0};
  float gaze_[2] = {0, 0};    // yaw, pitch (radians)
};

}  // namespace kiln::anim
