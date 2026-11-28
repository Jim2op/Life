#include <kiln/anim/procedural.h>
#include <kiln/core/string_id.h>

namespace kiln::anim {

using namespace math;

namespace {
struct JointDef {
  const char* name;
  int32_t parent;
  Vec3 offset;  // rest translation relative to the parent, metres at height_scale 1
};
const JointDef kJoints[joint::count] = {
    {"root", -1, {0, 0, 0}},
    {"pelvis", joint::root, {0, 0.95f, 0}},
    {"spine_01", joint::pelvis, {0, 0.10f, 0}},
    {"spine_02", joint::spine_01, {0, 0.12f, 0}},
    {"spine_03", joint::spine_02, {0, 0.14f, 0}},
    {"neck_01", joint::spine_03, {0, 0.12f, 0}},
    {"head", joint::neck_01, {0, 0.10f, 0.01f}},
    {"eye_l", joint::head, {0.032f, 0.07f, 0.08f}},
    {"eye_r", joint::head, {-0.032f, 0.07f, 0.08f}},
    {"clavicle_l", joint::spine_03, {0.04f, 0.10f, 0}},
    {"upperarm_l", joint::clavicle_l, {0.14f, 0, 0}},
    {"lowerarm_l", joint::upperarm_l, {0.28f, 0, 0}},
    {"hand_l", joint::lowerarm_l, {0.25f, 0, 0}},
    {"clavicle_r", joint::spine_03, {-0.04f, 0.10f, 0}},
    {"upperarm_r", joint::clavicle_r, {-0.14f, 0, 0}},
    {"lowerarm_r", joint::upperarm_r, {-0.28f, 0, 0}},
    {"hand_r", joint::lowerarm_r, {-0.25f, 0, 0}},
    {"thigh_l", joint::pelvis, {0.09f, -0.05f, 0}},
    {"calf_l", joint::thigh_l, {0, -0.43f, 0.01f}},
    {"foot_l", joint::calf_l, {0, -0.42f, -0.01f}},
    {"ball_l", joint::foot_l, {0, -0.05f, 0.13f}},
    {"thigh_r", joint::pelvis, {-0.09f, -0.05f, 0}},
    {"calf_r", joint::thigh_r, {0, -0.43f, 0.01f}},
    {"foot_r", joint::calf_r, {0, -0.42f, -0.01f}},
    {"ball_r", joint::foot_r, {0, -0.05f, 0.13f}},
};

Quat rx(float deg) { return Quat::from_axis_angle(Vec3::unit_x(), radians(deg)); }
Quat ry(float deg) { return Quat::from_axis_angle(Vec3::unit_y(), radians(deg)); }
Quat rz(float deg) { return Quat::from_axis_angle(Vec3::unit_z(), radians(deg)); }
}  // namespace

const char* test_joint_name(uint32_t j) { return j < joint::count ? kJoints[j].name : "?"; }

void build_test_humanoid(Skeleton& out, float h) {
  for (uint32_t j = 0; j < joint::count; ++j) {
    const JointDef& d = kJoints[j];
    out.add_joint(core::StringId{d.name}.value(), d.parent, Transform{d.offset * h, Quat::identity(), {1, 1, 1}});
  }
  out.compute_inverse_bind();
}

void build_tpose_clip(const Skeleton& s, Clip& out) {
  out.create(s.joint_count(), 2, 30.0f, true);
  for (uint32_t f = 0; f < 2; ++f)
    for (uint32_t j = 0; j < s.joint_count(); ++j) out.key(f, j) = s.rest(j);
}

void build_idle_clip(const Skeleton& s, Clip& out) {
  constexpr uint32_t kFrames = 121;  // 4 s at 30 fps, first == last for a seamless loop
  out.create(s.joint_count(), kFrames, 30.0f, true);
  for (uint32_t f = 0; f < kFrames; ++f) {
    const float phase = kTwoPi * static_cast<float>(f) / static_cast<float>(kFrames - 1);
    for (uint32_t j = 0; j < s.joint_count(); ++j) out.key(f, j) = s.rest(j);
    out.key(f, joint::pelvis).translation.x += 0.008f * std::sin(phase);
    out.key(f, joint::spine_02).rotation = rz(0.8f * std::sin(phase + 0.5f));
    out.key(f, joint::upperarm_l).rotation = rz(-75.0f);  // arms relaxed down
    out.key(f, joint::upperarm_r).rotation = rz(75.0f);
    out.key(f, joint::lowerarm_l).rotation = ry(-8.0f);
    out.key(f, joint::lowerarm_r).rotation = ry(8.0f);
  }
}

void build_walk_clip(const Skeleton& s, Clip& out, float speed) {
  constexpr uint32_t kFrames = 31;  // 1 s at 30 fps; one full stride
  out.create(s.joint_count(), kFrames, 30.0f, true);
  for (uint32_t f = 0; f < kFrames; ++f) {
    const float t = static_cast<float>(f) / 30.0f;
    const float phase = kTwoPi * t;  // left leg forward at phase pi/2
    for (uint32_t j = 0; j < s.joint_count(); ++j) out.key(f, j) = s.rest(j);
    out.key(f, joint::root).translation.z = speed * t;  // root motion
    out.key(f, joint::pelvis).translation.y += 0.02f * std::cos(2.0f * phase);
    const float swing = 25.0f * std::sin(phase);  // + = left leg forward
    out.key(f, joint::thigh_l).rotation = rx(-swing);
    out.key(f, joint::thigh_r).rotation = rx(swing);
    out.key(f, joint::calf_l).rotation = rx(max(0.0f, 40.0f * std::sin(phase + 1.2f)));  // knee flex
    out.key(f, joint::calf_r).rotation = rx(max(0.0f, 40.0f * std::sin(phase + 1.2f + kPi)));
    out.key(f, joint::upperarm_l).rotation = rz(-75.0f) * rx(15.0f * std::sin(phase));  // counter-swing
    out.key(f, joint::upperarm_r).rotation = rz(75.0f) * rx(-15.0f * std::sin(phase));
    out.key(f, joint::spine_03).rotation = ry(4.0f * std::sin(phase));
  }
}

}  // namespace kiln::anim
