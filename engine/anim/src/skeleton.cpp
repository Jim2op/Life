#include <kiln/anim/clip.h>
#include <kiln/anim/skeleton.h>
#include <kiln/core/assert.h>

#include <tracy/Tracy.hpp>

namespace kiln::anim {

using namespace math;

Skeleton::Skeleton(core::Allocator& a) : parents_(a), names_(a), rest_(a), inverse_bind_(a) {}

void Skeleton::clear() {
  parents_.clear();
  names_.clear();
  rest_.clear();
  inverse_bind_.clear();
}

uint32_t Skeleton::add_joint(uint64_t name, int32_t parent, const Transform& rest) {
  KILN_ASSERT_MSG(parent < static_cast<int32_t>(parents_.size()), "parents must be added before children");
  parents_.push_back(parent);
  names_.push_back(name);
  rest_.push_back(rest);
  inverse_bind_.push_back(Mat4::identity());
  return static_cast<uint32_t>(parents_.size() - 1);
}

bool Skeleton::load(const asset::SkeletonView& v) {
  const uint32_t n = v.joint_count();
  parents_.clear();
  names_.clear();
  rest_.clear();
  inverse_bind_.clear();
  for (uint32_t j = 0; j < n; ++j) {
    const asset::JointPose& p = v.rest()[j];
    const Transform t{{p.translation[0], p.translation[1], p.translation[2]},
                      Quat{p.rotation[0], p.rotation[1], p.rotation[2], p.rotation[3]},
                      {p.scale[0], p.scale[1], p.scale[2]}};
    add_joint(v.names()[j], v.parents()[j], t);
    Mat4& ib = inverse_bind_[j];
    const float* f = v.inverse_bind(j);
    for (int c = 0; c < 4; ++c)
      for (int r = 0; r < 4; ++r) ib.at(r, c) = f[c * 4 + r];
  }
  return true;
}

void Skeleton::compute_inverse_bind() {
  core::Array<Transform> model(parents_.allocator());
  model.resize(parents_.size());
  local_to_model(*this, rest_.data(), model.data());
  for (uint32_t j = 0; j < parents_.size(); ++j) inverse_bind_[j] = inverse_affine(model[j].to_mat4());
}

int32_t Skeleton::find(uint64_t name) const {
  for (uint32_t j = 0; j < names_.size(); ++j) {
    if (names_[j] == name) return static_cast<int32_t>(j);
  }
  return -1;
}

void local_to_model(const Skeleton& s, const Transform* local, Transform* model) {
  const uint32_t n = s.joint_count();
  for (uint32_t j = 0; j < n; ++j) {
    const int32_t p = s.parent(j);
    model[j] = p >= 0 ? combine(model[p], local[j]) : local[j];
  }
}

void skinning_matrices(const Skeleton& s, const Transform* model, Mat4* out) {
  for (uint32_t j = 0; j < s.joint_count(); ++j) out[j] = model[j].to_mat4() * s.inverse_bind(j);
}

// ---- blending ----

namespace {
Transform lerp_tr(const Transform& a, const Transform& b, float w) {
  return {lerp(a.translation, b.translation, w), nlerp(a.rotation, b.rotation, w), lerp(a.scale, b.scale, w)};
}
}  // namespace

void blend(const Transform* a, const Transform* b, float w, uint32_t count, Transform* out) {
  for (uint32_t j = 0; j < count; ++j) out[j] = lerp_tr(a[j], b[j], w);
}

void blend_masked(const Transform* a, const Transform* b, float w, const float* mask, uint32_t count, Transform* out) {
  for (uint32_t j = 0; j < count; ++j) out[j] = lerp_tr(a[j], b[j], w * mask[j]);
}

void make_additive(const Transform* pose, const Transform* ref, uint32_t count, Transform* delta) {
  for (uint32_t j = 0; j < count; ++j) {
    delta[j].rotation = normalize(conjugate(ref[j].rotation) * pose[j].rotation);
    delta[j].translation = pose[j].translation - ref[j].translation;
    delta[j].scale = pose[j].scale / ref[j].scale;
  }
}

void apply_additive(Transform* base, const Transform* delta, float w, uint32_t count, const float* mask) {
  for (uint32_t j = 0; j < count; ++j) {
    const float k = mask ? w * mask[j] : w;
    if (k == 0.0f) continue;
    base[j].rotation = normalize(base[j].rotation * nlerp(Quat::identity(), delta[j].rotation, k));
    base[j].translation += delta[j].translation * k;
    base[j].scale = base[j].scale * lerp(Vec3{1, 1, 1}, delta[j].scale, k);
  }
}

void retarget(const Skeleton& source, const Transform* source_pose, const Skeleton& target, float height_ratio,
              Transform* target_pose) {
  for (uint32_t j = 0; j < target.joint_count(); ++j) {
    const int32_t sj = source.find(target.name(j));
    Transform t = target.rest(j);
    if (sj >= 0) {
      t.rotation = source_pose[sj].rotation;
      if (target.parent(j) < 0) t.translation = source_pose[sj].translation * height_ratio;  // root carries motion
    }
    target_pose[j] = t;
  }
}

// ---- Clip ----

Clip::Clip(core::Allocator& a) : keys_(a) {}

void Clip::create(uint32_t joint_count, uint32_t frame_count, float sample_rate, bool looping) {
  joints_ = joint_count;
  frames_ = frame_count;
  rate_ = sample_rate;
  looping_ = looping;
  keys_.clear();
  keys_.resize(size_t{joint_count} * frame_count);
}

bool Clip::load(const asset::AnimView& v) {
  const asset::AnimHeader& h = v.header();
  create(h.joint_count, h.frame_count, h.sample_rate, (h.flags & asset::kAnimLooping) != 0);
  for (uint32_t f = 0; f < frames_; ++f)
    for (uint32_t j = 0; j < joints_; ++j) key(f, j) = Transform{v.translation(f, j), v.rotation(f, j), v.scale(f, j)};
  return true;
}

void Clip::sample(float time, Transform* out) const {
  if (frames_ == 1) {
    for (uint32_t j = 0; j < joints_; ++j) out[j] = key(0, j);
    return;
  }
  const float d = duration();
  if (looping_ && d > 0) {
    time = std::fmod(time, d);
    if (time < 0) time += d;
  } else {
    time = clamp(time, 0.0f, d);
  }
  const float fpos = time * rate_;
  uint32_t f0 = static_cast<uint32_t>(fpos);
  if (f0 >= frames_ - 1) f0 = frames_ - 2;
  const float w = fpos - static_cast<float>(f0);
  for (uint32_t j = 0; j < joints_; ++j) out[j] = lerp_tr(key(f0, j), key(f0 + 1, j), w);
}

Vec3 Clip::root_delta(uint32_t root, float from, float to) const {
  Transform a, b;
  auto sample_root = [&](float t, Transform& out) {
    // Only the root joint is needed: sample it directly.
    const float d = duration();
    float tt = looping_ && d > 0 ? std::fmod(t, d) : clamp(t, 0.0f, d);
    if (tt < 0) tt += d;
    const float fpos = tt * rate_;
    uint32_t f0 = static_cast<uint32_t>(fpos);
    if (f0 >= frames_ - 1) f0 = frames_ - 2;
    out = lerp_tr(key(f0, root), key(f0 + 1, root), fpos - static_cast<float>(f0));
  };
  if (!looping_ || to - from <= 0) {
    sample_root(from, a);
    sample_root(to, b);
    return b.translation - a.translation;
  }
  // Looping: add whole cycles' displacement plus the partial ends.
  const float d = duration();
  const Vec3 cycle = key(frames_ - 1, root).translation - key(0, root).translation;
  const float start_cycle = std::floor(from / d), end_cycle = std::floor(to / d);
  sample_root(from, a);
  sample_root(to, b);
  return b.translation - a.translation + cycle * (end_cycle - start_cycle);
}

void strip_root_motion(Transform* pose, uint32_t root, const Transform& rest_root) {
  pose[root].translation.x = rest_root.translation.x;
  pose[root].translation.z = rest_root.translation.z;
}

}  // namespace kiln::anim
