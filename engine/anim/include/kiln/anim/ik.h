#pragma once

#include <kiln/anim/skeleton.h>

namespace kiln::anim {

// Two-bone IK (hip-knee-ankle, shoulder-elbow-wrist) after D. Holden's analytic solution.
// Rotates the local rotations of `root` and `mid` so `end` reaches `target` (or as close as the
// limb allows), bending in the plane that contains `pole` (e.g. a point in front of the knee).
// `model` must be up to date for the chain on input; it is updated for root, mid and end on output.
// Returns true if the target was reachable.
bool two_bone_ik(const Skeleton& skeleton, Transform* local, Transform* model, uint32_t root, uint32_t mid,
                 uint32_t end, math::Vec3 target, math::Vec3 pole, float weight = 1.0f);

// Turns `joint` so its local `forward` axis points at `target`, limited to `max_angle` radians away
// from the animated direction and scaled by `weight`. Updates local[joint] and model[joint].
void look_at(const Skeleton& skeleton, Transform* local, Transform* model, uint32_t joint, math::Vec3 forward,
             math::Vec3 target, float max_angle, float weight = 1.0f);

}  // namespace kiln::anim
