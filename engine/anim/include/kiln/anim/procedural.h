#pragma once

// Procedurally generated test humanoid and clips (no external assets; licence: our own, CC0).
// Stands at the origin facing +Z, about 1.75 m tall at height_scale 1. Joint names follow the rig
// contract naming (sub-plan 01 §4); the real ~80-joint skeleton_spec.json arrives in M8.

#include <kiln/anim/clip.h>
#include <kiln/anim/skeleton.h>

namespace kiln::anim {

namespace joint {
enum : uint32_t {
  root, pelvis, spine_01, spine_02, spine_03, neck_01, head, eye_l, eye_r,
  clavicle_l, upperarm_l, lowerarm_l, hand_l, clavicle_r, upperarm_r, lowerarm_r, hand_r,
  thigh_l, calf_l, foot_l, ball_l, thigh_r, calf_r, foot_r, ball_r, count
};
}  // namespace joint

const char* test_joint_name(uint32_t j);
void build_test_humanoid(Skeleton& out, float height_scale = 1.0f);
void build_tpose_clip(const Skeleton& skeleton, Clip& out);
void build_idle_clip(const Skeleton& skeleton, Clip& out);                   // 4 s loop, subtle sway
void build_walk_clip(const Skeleton& skeleton, Clip& out, float speed = 1.4f);  // 1 s loop, root motion +Z

}  // namespace kiln::anim
