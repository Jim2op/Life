#include <kiln/anim/ik.h>

namespace kiln::anim {

using namespace math;

namespace {
float safe_acos(float x) { return std::acos(clamp(x, -1.0f, 1.0f)); }
}  // namespace

bool two_bone_ik(const Skeleton& s, Transform* local, Transform* model, uint32_t a_j, uint32_t b_j, uint32_t c_j,
                 Vec3 target, Vec3 pole, float weight) {
  const Vec3 a = model[a_j].translation, b = model[b_j].translation, c = model[c_j].translation;
  const float lab = length(b - a), lcb = length(c - b);
  const float eps = 1e-4f;
  const float reach = lab + lcb;
  const float lat_raw = length(target - a);
  const float lat = clamp(lat_raw, eps, reach - eps);

  const Vec3 ac = normalize_or(c - a, Vec3::unit_y());
  const Vec3 ab = normalize_or(b - a, Vec3::unit_y());
  const Vec3 ba = -ab;
  const Vec3 bc = normalize_or(c - b, Vec3::unit_y());
  const Vec3 at = normalize_or(target - a, ac);

  const float ac_ab_0 = safe_acos(dot(ac, ab));
  const float ba_bc_0 = safe_acos(dot(ba, bc));
  const float ac_at_0 = safe_acos(dot(ac, at));
  const float ac_ab_1 = safe_acos((lcb * lcb - lab * lab - lat * lat) / (-2.0f * lab * lat));
  const float ba_bc_1 = safe_acos((lat * lat - lab * lab - lcb * lcb) / (-2.0f * lab * lcb));

  // Bend plane: contains the chain and the pole. Fall back to the current bend if degenerate.
  Vec3 axis0 = cross(ac, pole - a);
  if (length_sq(axis0) < 1e-10f) axis0 = cross(ac, ab);
  axis0 = normalize_or(axis0, any_orthogonal(ac));
  Vec3 axis1 = cross(ac, at);
  axis1 = length_sq(axis1) < 1e-12f ? axis0 : normalize(axis1);

  const Quat a_gr = model[a_j].rotation, b_gr = model[b_j].rotation;
  const Quat r0 = Quat::from_axis_angle(rotate(conjugate(a_gr), axis0), (ac_ab_1 - ac_ab_0) * weight);
  const Quat r1 = Quat::from_axis_angle(rotate(conjugate(b_gr), axis0), (ba_bc_1 - ba_bc_0) * weight);
  const Quat r2 = Quat::from_axis_angle(rotate(conjugate(a_gr), axis1), ac_at_0 * weight);
  local[a_j].rotation = normalize(local[a_j].rotation * (r2 * r0));
  local[b_j].rotation = normalize(local[b_j].rotation * r1);

  // Refresh the chain's model transforms (mid and end hang off root).
  const int32_t pa = s.parent(a_j);
  model[a_j] = pa >= 0 ? combine(model[pa], local[a_j]) : local[a_j];
  model[b_j] = combine(model[a_j], local[b_j]);
  model[c_j] = combine(model[b_j], local[c_j]);
  return lat_raw <= reach - eps;
}

void look_at(const Skeleton& s, Transform* local, Transform* model, uint32_t j, Vec3 forward, Vec3 target,
             float max_angle, float weight) {
  const Vec3 current = normalize_or(rotate(model[j].rotation, forward), Vec3{0, 0, 1});
  const Vec3 wanted = normalize_or(target - model[j].translation, current);
  Quat delta = Quat::from_to(current, wanted);
  const float angle = angle_between(Quat::identity(), delta);
  const float allowed = angle > max_angle ? max_angle / angle : 1.0f;
  delta = slerp(Quat::identity(), delta, allowed * clamp(weight, 0.0f, 1.0f));
  const Quat new_model = normalize(delta * model[j].rotation);
  const int32_t p = s.parent(j);
  local[j].rotation = p >= 0 ? normalize(conjugate(model[p].rotation) * new_model) : new_model;
  model[j] = p >= 0 ? combine(model[p], local[j]) : local[j];
}

}  // namespace kiln::anim
