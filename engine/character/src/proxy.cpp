#include <kiln/character/proxy.h>
#include <kiln/core/string_id.h>

#include <tracy/Tracy.hpp>
#include <yyjson.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace kiln::character {

using namespace math;
using physics::JointType;
using physics::ShapeType;

namespace {

enum class Kind : uint8_t { Box, Capsule, Sphere };
enum class Hinge : uint8_t { None, Elbow, Knee };

struct Def {
  const char* bone;
  const char* end;    // segment end joint (nullptr = computed: head top)
  float extend;       // extend the segment past `end` by this fraction (hands, feet: to the tips)
  int32_t parent;
  Kind kind;
  JointType joint;
  Hinge hinge;
  float swing, tmin, tmax;  // degrees
  float torque;             // N*m for a 75 kg average body
  float mass_male, mass_female;  // % of body mass (de Leva 1996), split per our segments
};

// Human ranges of motion (approximate, conservative) and motor strengths for a 75 kg adult.
const Def kDefs[] = {
    // Trunk: de Leva's lower / middle / upper trunk (male 11.17 / 16.33 / 15.96 %, female 12.47 /
    // 14.65 / 15.45 %); the middle trunk is split over spine_01 and spine_02. Head + neck: 6.94 / 6.68 %.
    {"pelvis", "spine_01", 0.0f, -1, Kind::Box, JointType::Ball, Hinge::None, 0, 0, 0, 0, 11.17f, 12.47f},
    {"spine_01", "spine_02", 0.0f, 0, Kind::Capsule, JointType::SwingTwist, Hinge::None, 20, -15, 15, 250, 8.17f, 7.33f},
    {"spine_02", "spine_03", 0.0f, 1, Kind::Capsule, JointType::SwingTwist, Hinge::None, 20, -15, 15, 250, 8.16f, 7.32f},
    {"spine_03", "neck_01", 0.0f, 2, Kind::Capsule, JointType::SwingTwist, Hinge::None, 15, -12, 12, 250, 15.96f, 15.45f},
    // Head + neck as one body jointed at neck_01 (a separate light neck body between the heavy chest
    // and head makes a two-joint chain that creeps through its limits when limp). Capsule, not a
    // sphere: a limp sphere keeps rolling on the floor.
    {"neck_01", nullptr, 0.0f, 3, Kind::Sphere, JointType::SwingTwist, Hinge::None, 45, -60, 60, 80, 6.94f, 6.68f},
    {"upperarm_l", "lowerarm_l", 0.0f, 3, Kind::Capsule, JointType::SwingTwist, Hinge::None, 85, -60, 60, 120, 2.71f, 2.55f},
    {"lowerarm_l", "hand_l", 0.0f, 5, Kind::Capsule, JointType::Hinge, Hinge::Elbow, 0, -145, 0, 80, 1.62f, 1.38f},
    {"hand_l", "middle_03_l", 0.25f, 6, Kind::Box, JointType::SwingTwist, Hinge::None, 50, -30, 30, 30, 0.61f, 0.56f},
    {"upperarm_r", "lowerarm_r", 0.0f, 3, Kind::Capsule, JointType::SwingTwist, Hinge::None, 85, -60, 60, 120, 2.71f, 2.55f},
    {"lowerarm_r", "hand_r", 0.0f, 8, Kind::Capsule, JointType::Hinge, Hinge::Elbow, 0, -145, 0, 80, 1.62f, 1.38f},
    {"hand_r", "middle_03_r", 0.25f, 9, Kind::Box, JointType::SwingTwist, Hinge::None, 50, -30, 30, 30, 0.61f, 0.56f},
    {"thigh_l", "calf_l", 0.0f, 0, Kind::Capsule, JointType::SwingTwist, Hinge::None, 70, -35, 35, 300, 14.16f, 14.78f},
    {"calf_l", "foot_l", 0.0f, 11, Kind::Capsule, JointType::Hinge, Hinge::Knee, 0, -2, 140, 200, 4.33f, 4.81f},
    {"foot_l", "ball_l", 0.6f, 12, Kind::Box, JointType::SwingTwist, Hinge::None, 30, -15, 15, 60, 1.37f, 1.29f},
    {"thigh_r", "calf_r", 0.0f, 0, Kind::Capsule, JointType::SwingTwist, Hinge::None, 70, -35, 35, 300, 14.16f, 14.78f},
    {"calf_r", "foot_r", 0.0f, 14, Kind::Capsule, JointType::Hinge, Hinge::Knee, 0, -2, 140, 200, 4.33f, 4.81f},
    {"foot_r", "ball_r", 0.6f, 15, Kind::Box, JointType::SwingTwist, Hinge::None, 30, -15, 15, 60, 1.37f, 1.29f},
};
constexpr uint32_t kParts = sizeof(kDefs) / sizeof(kDefs[0]);

Transform inverse_rigid(const Transform& t) {
  const Quat inv = conjugate(t.rotation);
  return {rotate(inv, -t.translation), inv, {1, 1, 1}};
}

// Distance from p to segment ab, and the segment parameter t in [0, 1].
float segment_distance(Vec3 p, Vec3 a, Vec3 b, float& t) {
  const Vec3 ab = b - a;
  const float l2 = length_sq(ab);
  t = l2 > 1e-12f ? std::min(1.0f, std::max(0.0f, dot(p - a, ab) / l2)) : 0.0f;
  return length(p - (a + ab * t));
}

// q-quantile (0..1) of values (sorts in place).
float quantile(core::Array<float>& v, float q) {
  if (v.empty()) return 0.0f;
  std::sort(v.begin(), v.end());
  const size_t i = std::min(v.size() - 1, static_cast<size_t>(q * static_cast<float>(v.size() - 1) + 0.5f));
  return v[i];
}

}  // namespace

bool build_physics_proxy(const ProxyInput& in, RagdollProxy& out, ProxyStats* stats) {
  ZoneScopedN("build_physics_proxy");
  out.parts.clear();
  if (!in.skeleton || !in.body || in.vertex_count == 0) return false;
  const anim::Skeleton& sk = *in.skeleton;
  core::Allocator& alloc = out.parts.allocator();
  core::Array<Transform> model(alloc);
  model.resize(sk.joint_count());
  anim::local_to_model(sk, sk.rest_pose(), model.data());
  auto joint_pos = [&](const char* name, bool& ok) {
    const int32_t j = sk.find(core::StringId(name).value());
    ok = ok && j >= 0;
    return j >= 0 ? model[static_cast<uint32_t>(j)].translation : Vec3{0, 0, 0};
  };

  // Segments in model space.
  Vec3 seg_a[kParts], seg_b[kParts];
  uint32_t bone[kParts];
  bool ok = true;
  const Vec3 head = joint_pos("head", ok), neck = joint_pos("neck_01", ok);
  const float stature_scale = length(head - joint_pos("pelvis", ok)) / 0.654f;  // 1 at the average male
  for (uint32_t i = 0; i < kParts; ++i) {
    const Def& d = kDefs[i];
    seg_a[i] = joint_pos(d.bone, ok);
    bone[i] = static_cast<uint32_t>(std::max(0, sk.find(core::StringId(d.bone).value())));
    if (d.end) {
      const Vec3 e = joint_pos(d.end, ok);
      seg_b[i] = e + (e - seg_a[i]) * d.extend;
    } else {  // head + neck: from neck_01 past the head joint, up along the neck direction
      const Vec3 up = normalize_or(head - neck, Vec3::unit_y());
      seg_b[i] = head + up * (0.20f * stature_scale);
    }
  }
  if (!ok) return false;

  // Assign every vertex to its nearest segment.
  core::Array<uint8_t> owner(alloc);
  core::Array<float> dist(alloc), along(alloc);
  owner.resize(in.vertex_count);
  dist.resize(in.vertex_count);
  along.resize(in.vertex_count);
  for (uint32_t v = 0; v < in.vertex_count; ++v) {
    float best = 1e30f, best_t = 0;
    uint32_t best_i = 0;
    for (uint32_t i = 0; i < kParts; ++i) {
      float t;
      const float dd = segment_distance(in.body[v], seg_a[i], seg_b[i], t);
      if (dd < best) {
        best = dd;
        best_i = i;
        best_t = t;
      }
    }
    owner[v] = static_cast<uint8_t>(best_i);
    dist[v] = best;
    along[v] = best_t;
  }

  // Enclosed volume (divergence theorem over the triangles).
  double vol = 0.0;
  for (uint32_t t = 0; t < in.triangle_count; ++t) {
    const Vec3 a = in.body[in.triangles[t * 3]], b = in.body[in.triangles[t * 3 + 1]], c = in.body[in.triangles[t * 3 + 2]];
    vol += static_cast<double>(dot(a, cross(b, c))) / 6.0;
  }
  const float volume = static_cast<float>(std::fabs(vol));
  // Tissue density: muscle (~1060 kg/m^3) is denser than fat (~900); an average body ~1010.
  const float density = 1010.0f + 80.0f * (in.muscle - 0.5f) - 100.0f * (in.fat - 0.5f);
  const float total_mass = volume * density;
  // Motor strength: proportional to mass, more with muscle, a little less per kg with fat.
  const float strength = (total_mass / 75.0f) * (0.7f + 0.6f * in.muscle) / (0.8f + 0.4f * in.fat);

  float shape_volume[kParts];
  core::Array<float> samples(alloc), sx(alloc), sz(alloc), sy(alloc);
  for (uint32_t i = 0; i < kParts; ++i) {
    const Def& d = kDefs[i];
    const Vec3 a = seg_a[i], b = seg_b[i];
    const Vec3 seg = b - a;
    const float len = length(seg);
    const Vec3 dir = len > 1e-5f ? seg / len : Vec3::unit_y();
    const Quat q = Quat::from_to(Vec3::unit_y(), dir);
    RagdollPart p;
    p.bone = bone[i];
    p.parent = d.parent;
    p.joint = d.joint;
    p.swing_limit = radians(d.swing);
    p.twist_min = radians(d.tmin);
    p.twist_max = radians(d.tmax);
    p.motor_torque = d.torque * strength;
    physics::Pose body{(a + b) * 0.5f, q};
    samples.clear();
    sx.clear();
    sy.clear();
    sz.clear();
    for (uint32_t v = 0; v < in.vertex_count; ++v) {
      if (owner[v] != i) continue;
      // Limb cross-sections: ignore the joint regions at the segment ends.
      if (d.kind == Kind::Capsule && (along[v] < 0.15f || along[v] > 0.85f)) continue;
      samples.push_back(dist[v]);
      const Vec3 l = rotate(conjugate(q), in.body[v] - body.position);
      sx.push_back(l.x);
      sy.push_back(l.y);
      sz.push_back(l.z);
    }
    if (samples.size() < 8) return false;  // a body part with almost no flesh: broken input
    switch (d.kind) {
      case Kind::Capsule: {
        const float r = std::max(0.015f, quantile(samples, 0.6f));
        p.shape.type = ShapeType::Capsule;
        p.shape.radius = r;
        p.shape.half_height = std::max(0.01f, len * 0.5f - r * 0.6f);
        shape_volume[i] = 3.14159265f * r * r * (2.0f * p.shape.half_height) + 4.18879f * r * r * r;
        break;
      }
      case Kind::Sphere: {
        // Head + neck capsule: radius from the head flesh (the widest part), slightly inside it.
        const float r = std::max(0.05f, quantile(samples, 0.8f) * 0.85f);
        p.shape.type = ShapeType::Capsule;
        p.shape.radius = r;
        p.shape.half_height = std::max(0.01f, len * 0.5f - r * 0.75f);
        shape_volume[i] = 3.14159265f * r * r * (2.0f * p.shape.half_height) + 4.18879f * r * r * r;
        break;
      }
      case Kind::Box: {
        // Box over the 5th..95th percentile of its vertices in the body frame (recentred).
        const float x0 = quantile(sx, 0.05f), x1 = quantile(sx, 0.95f);
        const float y0 = quantile(sy, 0.05f), y1 = quantile(sy, 0.95f);
        const float z0 = quantile(sz, 0.05f), z1 = quantile(sz, 0.95f);
        Vec3 he{std::max(0.01f, 0.5f * (x1 - x0)), std::max(0.01f, 0.5f * (y1 - y0)), std::max(0.01f, 0.5f * (z1 - z0))};
        if (i == 0) he.y = std::max(he.y * 0.5f, len * 0.5f + 0.02f);  // pelvis: keep it compact along the spine
        body.position = body.position + rotate(q, Vec3{0.5f * (x0 + x1), i == 0 ? 0.0f : 0.5f * (y0 + y1), 0.5f * (z0 + z1)});
        p.shape.type = ShapeType::Box;
        p.shape.half_extents = he;
        shape_volume[i] = 8.0f * he.x * he.y * he.z;
        break;
      }
    }
    // body_from_bone = inverse(bone_model) * body (rest pose).
    p.body_from_bone = combine(inverse_rigid(model[p.bone]), Transform{body.position, body.rotation, {1, 1, 1}});
    // Joint frame (model space): X along the bone for swing-twist; for hinges, the flexion axis.
    // cross(forward, bone) bends elbows forward and knees backward for both sides with the limits
    // above (forward = +Z, the direction the character faces).
    if (d.joint == JointType::Hinge) {
      const Vec3 axis = normalize_or(cross(Vec3::unit_z(), dir), Vec3::unit_x());
      p.joint_frame = Quat::from_to(Vec3::unit_x(), axis);
    } else {
      p.joint_frame = Quat::from_to(Vec3::unit_x(), dir);
    }
    out.parts.push_back(p);
  }
  (void)shape_volume;
  // Pelvis: nearest-segment flesh is mostly claimed by the thighs and spine, so size the box from
  // the hip geometry instead: hips wide (thigh joints + thigh flesh), as deep as the lower spine,
  // from the hip joints up to spine_01.
  {
    bool okp = true;
    const Vec3 tl = joint_pos("thigh_l", okp), tr = joint_pos("thigh_r", okp), top = joint_pos("spine_01", okp);
    const Vec3 hip = (tl + tr) * 0.5f;
    RagdollPart& pel = out.parts[0];
    const float r_thigh = out.parts[11].shape.radius, r_spine = out.parts[1].shape.radius;
    const Vec3 he{0.5f * length(tl - tr) + 0.8f * r_thigh, std::max(0.05f, 0.5f * (top.y - hip.y) + 0.03f), 0.95f * r_spine};
    const Vec3 centre = (hip + top) * 0.5f;
    pel.shape.type = ShapeType::Box;
    pel.shape.half_extents = he;
    pel.body_from_bone = combine(inverse_rigid(model[pel.bone]), Transform{centre, Quat::identity(), {1, 1, 1}});
  }
  // Segment masses from the anthropometric tables (blended by sex), normalised to the total.
  const float sexf = std::min(1.0f, std::max(0.0f, in.sex));
  float frac_sum = 0;
  for (const Def& d : kDefs) frac_sum += d.mass_male * (1 - sexf) + d.mass_female * sexf;
  for (uint32_t i = 0; i < kParts; ++i)
    out.parts[i].mass = total_mass * (kDefs[i].mass_male * (1 - sexf) + kDefs[i].mass_female * sexf) / frac_sum;
  // Solver-friendly masses: iterative solvers stretch joints between bodies of very different mass
  // (a light neck between a heavy chest and head). Keep jointed neighbours within kMaxRatio by moving
  // mass from the heavier to the lighter one (total unchanged; a physics-only adjustment).
  constexpr float kMaxRatio = 3.0f;
  for (int pass = 0; pass < 8; ++pass) {
    for (uint32_t i = 0; i < kParts; ++i) {
      const int32_t pi = out.parts[i].parent;
      if (pi < 0) continue;
      float& mp = out.parts[static_cast<uint32_t>(pi)].mass;
      float& mc = out.parts[i].mass;
      if (mp > kMaxRatio * mc) {
        const float t = (mp - kMaxRatio * mc) / (1.0f + kMaxRatio);
        mp -= t;
        mc += t;
      } else if (mc > kMaxRatio * mp) {
        const float t = (mc - kMaxRatio * mp) / (1.0f + kMaxRatio);
        mc -= t;
        mp += t;
      }
    }
  }
  if (stats) {
    stats->volume = volume;
    stats->density = density;
    stats->unassigned = 0;
  }
  return true;
}

bool proxy_to_json(const RagdollProxy& proxy, const anim::Skeleton& sk, const char* const* bone_names,
                   core::Array<char>& out) {
  yyjson_mut_doc* doc = yyjson_mut_doc_new(nullptr);
  if (!doc) return false;
  yyjson_mut_val* root = yyjson_mut_obj(doc);
  yyjson_mut_doc_set_root(doc, root);
  yyjson_mut_obj_add_uint(doc, root, "version", 1);
  auto num = [&](yyjson_mut_val* obj, const char* key, float v) {
    char buf[32];
    std::snprintf(buf, sizeof buf, "%.6g", static_cast<double>(v));
    yyjson_mut_obj_add_real(doc, obj, key, std::strtod(buf, nullptr));
  };
  auto vec = [&](yyjson_mut_val* obj, const char* key, const float* v, int n) {
    yyjson_mut_val* a = yyjson_mut_obj_add_arr(doc, obj, key);
    for (int k = 0; k < n; ++k) {
      char buf[32];
      std::snprintf(buf, sizeof buf, "%.6g", static_cast<double>(v[k]));
      yyjson_mut_arr_add_real(doc, a, std::strtod(buf, nullptr));
    }
  };
  num(root, "total_mass", proxy.total_mass());
  yyjson_mut_val* parts = yyjson_mut_obj_add_arr(doc, root, "parts");
  for (const RagdollPart& p : proxy.parts) {
    yyjson_mut_val* o = yyjson_mut_arr_add_obj(doc, parts);
    yyjson_mut_obj_add_str(doc, o, "bone", p.bone < sk.joint_count() && bone_names ? bone_names[p.bone] : "?");
    yyjson_mut_obj_add_int(doc, o, "parent", p.parent);
    const char* shape = p.shape.type == ShapeType::Capsule ? "capsule" : p.shape.type == ShapeType::Box ? "box" : "sphere";
    yyjson_mut_obj_add_str(doc, o, "shape", shape);
    if (p.shape.type == ShapeType::Box) {
      const float he[3] = {p.shape.half_extents.x, p.shape.half_extents.y, p.shape.half_extents.z};
      vec(o, "half_extents", he, 3);
    } else {
      num(o, "radius", p.shape.radius);
      if (p.shape.type == ShapeType::Capsule) num(o, "half_height", p.shape.half_height);
    }
    num(o, "mass", p.mass);
    const char* joint = p.joint == JointType::Hinge ? "hinge" : p.joint == JointType::Ball ? "ball" : "swing_twist";
    yyjson_mut_obj_add_str(doc, o, "joint", joint);
    num(o, "swing_limit", p.swing_limit);
    num(o, "twist_min", p.twist_min);
    num(o, "twist_max", p.twist_max);
    num(o, "motor_torque", p.motor_torque);
    const float t[3] = {p.body_from_bone.translation.x, p.body_from_bone.translation.y, p.body_from_bone.translation.z};
    const float r[4] = {p.body_from_bone.rotation.x, p.body_from_bone.rotation.y, p.body_from_bone.rotation.z,
                        p.body_from_bone.rotation.w};
    const float f[4] = {p.joint_frame.x, p.joint_frame.y, p.joint_frame.z, p.joint_frame.w};
    vec(o, "body_offset", t, 3);
    vec(o, "body_rotation", r, 4);
    vec(o, "joint_frame", f, 4);
  }
  size_t len = 0;
  char* text = yyjson_mut_write(doc, YYJSON_WRITE_PRETTY_TWO_SPACES | YYJSON_WRITE_NEWLINE_AT_END, &len);
  yyjson_mut_doc_free(doc);
  if (!text) return false;
  out.clear();
  for (size_t k = 0; k < len; ++k) out.push_back(text[k]);
  std::free(text);
  return true;
}

}  // namespace kiln::character
