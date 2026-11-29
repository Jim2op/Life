#include <kiln/character/fit.h>

#include <tracy/Tracy.hpp>

#include <algorithm>

namespace kiln::character {

using math::Vec3;

SkeletonFitter::SkeletonFitter(core::Allocator& a) : delta_morph_(a) {}

bool SkeletonFitter::init(const asset::RigView& rig, const uint64_t* morph_names, uint32_t morph_count) {
  rig_ = &rig;
  morph_count_ = morph_count;
  missing_ = 0;
  // Sorted (name, index) lookup; deterministic and allocation-free after init.
  core::Array<uint64_t> keys(delta_morph_.allocator());
  core::Array<uint32_t> order(delta_morph_.allocator());
  for (uint32_t i = 0; i < morph_count; ++i) order.push_back(i);
  std::sort(order.begin(), order.end(), [&](uint32_t a, uint32_t b) {
    return morph_names[a] != morph_names[b] ? morph_names[a] < morph_names[b] : a < b;
  });
  for (uint32_t i : order) keys.push_back(morph_names[i]);
  const asset::ArrayView<asset::RigDelta> deltas = rig.deltas();
  delta_morph_.resize(deltas.count);
  for (uint32_t d = 0; d < deltas.count; ++d) {
    const uint64_t* it = std::lower_bound(keys.begin(), keys.end(), deltas[d].morph);
    if (it != keys.end() && *it == deltas[d].morph) {
      delta_morph_[d] = static_cast<int32_t>(order[static_cast<size_t>(it - keys.begin())]);
    } else {
      delta_morph_[d] = -1;
      ++missing_;
    }
  }
  return true;
}

void SkeletonFitter::fit(const float* weights, Vec3* joints, Vec3* sockets) const {
  ZoneScopedN("SkeletonFitter::fit");
  const asset::ArrayView<asset::RigDelta> deltas = rig_->deltas();
  auto eval = [&](const float base[3], uint32_t first, uint32_t count) {
    Vec3 p{base[0], base[1], base[2]};
    for (uint32_t k = first; k < first + count; ++k) {
      const int32_t m = delta_morph_[k];
      if (m < 0) continue;
      const float w = weights[m];
      if (w == 0.0f) continue;
      p += Vec3{deltas[k].d[0], deltas[k].d[1], deltas[k].d[2]} * w;
    }
    return p;
  };
  if (joints) {
    const asset::ArrayView<asset::RigJoint> rj = rig_->joints();
    for (uint32_t j = 0; j < rj.count; ++j) joints[j] = eval(rj[j].base, rj[j].first_delta, rj[j].delta_count);
  }
  if (sockets) {
    const asset::ArrayView<asset::RigSocket> rs = rig_->sockets();
    for (uint32_t s = 0; s < rs.count; ++s) sockets[s] = eval(rs[s].base, rs[s].first_delta, rs[s].delta_count);
  }
}

void SkeletonFitter::build_skeleton(const float* weights, anim::Skeleton& out, Vec3* joints_out) const {
  ZoneScopedN("SkeletonFitter::build_skeleton");
  const uint32_t n = joint_count();
  core::Array<Vec3> local(delta_morph_.allocator());
  Vec3* p = joints_out;
  if (!p) {
    local.resize(n);
    p = local.data();
  }
  fit(weights, p, nullptr);
  out.clear();
  const asset::ArrayView<asset::RigJoint> rj = rig_->joints();
  for (uint32_t j = 0; j < n; ++j) {
    const int32_t parent = rj[j].parent;
    math::Transform t = math::Transform::identity();
    t.translation = parent >= 0 ? p[j] - p[parent] : p[j];
    out.add_joint(rj[j].name, parent, t);
  }
  out.compute_inverse_bind();
}

Vec3 SkeletonFitter::socket_offset(uint32_t socket, const Vec3* joints, const Vec3* sockets) const {
  return sockets[socket] - joints[rig_->sockets()[socket].joint];
}

}  // namespace kiln::character
