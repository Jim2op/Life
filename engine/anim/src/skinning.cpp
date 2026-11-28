#include <kiln/anim/skinning.h>
#include <kiln/asset/packing.h>

#include <tracy/Tracy.hpp>

namespace kiln::anim {

using namespace math;

void skin_lbs(const SkinVertex* in, uint32_t count, const Mat4* m, Vec3* out_pos, Vec3* out_nrm) {
  ZoneScoped;
  for (uint32_t v = 0; v < count; ++v) {
    Vec4 p{0, 0, 0, 0}, n{0, 0, 0, 0};
    const Vec4 pi{in[v].position, 1}, ni{in[v].normal, 0};
    for (int k = 0; k < 4; ++k) {
      const float w = in[v].weights[k];
      if (w == 0.0f) continue;
      const Mat4& jm = m[in[v].joints[k]];
      p = p + (jm * pi) * w;
      n = n + (jm * ni) * w;
    }
    out_pos[v] = p.xyz();
    out_nrm[v] = normalize_or(n.xyz(), in[v].normal);
  }
}

DualQuat DualQuat::from_transform(const Quat& q, Vec3 t) {
  const Quat tq{t.x, t.y, t.z, 0.0f};
  const Quat d = tq * q;
  return {q, Quat{d.x * 0.5f, d.y * 0.5f, d.z * 0.5f, d.w * 0.5f}};
}

DualQuat dual_quat_from_matrix(const Mat4& m) {
  Transform t;
  if (!decompose(m, t)) return DualQuat::from_transform(Quat::identity(), m.cols[3].xyz());
  return DualQuat::from_transform(t.rotation, t.translation);
}

void skin_dqs(const SkinVertex* in, uint32_t count, const DualQuat* joints, Vec3* out_pos, Vec3* out_nrm) {
  ZoneScoped;
  for (uint32_t v = 0; v < count; ++v) {
    const DualQuat& first = joints[in[v].joints[0]];
    Quat r{0, 0, 0, 0}, d{0, 0, 0, 0};
    for (int k = 0; k < 4; ++k) {
      float w = in[v].weights[k];
      if (w == 0.0f) continue;
      const DualQuat& j = joints[in[v].joints[k]];
      if (dot(j.real, first.real) < 0.0f) w = -w;  // same hemisphere: shortest blend
      r = Quat{r.x + j.real.x * w, r.y + j.real.y * w, r.z + j.real.z * w, r.w + j.real.w * w};
      d = Quat{d.x + j.dual.x * w, d.y + j.dual.y * w, d.z + j.dual.z * w, d.w + j.dual.w * w};
    }
    const float inv = 1.0f / length(r);
    r = Quat{r.x * inv, r.y * inv, r.z * inv, r.w * inv};
    d = Quat{d.x * inv, d.y * inv, d.z * inv, d.w * inv};
    // translation = 2 * d * conj(r)
    const Quat tq = d * conjugate(r);
    const Vec3 t{2.0f * tq.x, 2.0f * tq.y, 2.0f * tq.z};
    out_pos[v] = rotate(r, in[v].position) + t;
    out_nrm[v] = rotate(r, in[v].normal);
  }
}

void apply_morphs(const MorphInput& m, const float* weights, Vec3* positions, Vec3* normals) {
  ZoneScoped;
  for (uint32_t t = 0; t < m.target_count; ++t) {
    const float w = weights[t];
    if (w == 0.0f) continue;
    const asset::MorphTarget& target = m.targets[t];
    for (uint32_t i = 0; i < target.delta_count; ++i) {
      const asset::MorphDelta& d = m.deltas[target.first_delta + i];
      const Vec3 dp = Vec3{asset::from_snorm16(d.dpos[0]), asset::from_snorm16(d.dpos[1]), asset::from_snorm16(d.dpos[2])} *
                      target.position_scale;
      positions[d.vertex] += dp * w;
      if (normals) {
        const Vec3 dn = Vec3{asset::from_snorm16(d.dnrm[0]), asset::from_snorm16(d.dnrm[1]), asset::from_snorm16(d.dnrm[2])} *
                        target.normal_scale;
        normals[d.vertex] += dn * w;
      }
    }
  }
}

}  // namespace kiln::anim
