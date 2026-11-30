#include <kiln/cook/fit.h>
#include <kiln/cook/importers.h>

#include <cmath>
#include <fstream>
#include <sstream>

namespace kiln::cook {

bool cook_fit(const FitCookInput& in, uint64_t source_hash, Bytes& out, std::string& error) {
  // Body: OBJ position index -> first cooked vertex (seam copies share the position).
  SourceMesh body, proxy;
  std::vector<uint32_t> body_src, proxy_src;
  if (!import_obj(in.body_obj_path, in.scale, body, body_src, error, in.groups)) return false;
  if (!import_obj(in.proxy_obj_path, in.scale, proxy, proxy_src, error, {})) return false;
  std::vector<int64_t> cooked_of;
  for (uint32_t c = 0; c < body_src.size(); ++c) {
    if (body_src[c] >= cooked_of.size()) cooked_of.resize(body_src[c] + 1, -1);
    if (cooked_of[body_src[c]] < 0) cooked_of[body_src[c]] = c;
  }
  auto body_vertex = [&](long ref, uint32_t& outv) {
    if (ref < 0 || static_cast<size_t>(ref) >= cooked_of.size() || cooked_of[static_cast<size_t>(ref)] < 0) return false;
    outv = static_cast<uint32_t>(cooked_of[static_cast<size_t>(ref)]);
    return true;
  };
  // Every base-mesh position (helper geometry included), for proxies bound to helper vertices
  // (MakeHuman's eyelashes use the eyelash helper): those are re-anchored on the nearest body
  // vertex, the difference going into the offset.
  SourceMesh all;
  std::vector<uint32_t> all_src;
  if (!import_obj(in.body_obj_path, in.scale, all, all_src, error, {})) return false;
  std::vector<math::Vec3> base_pos;
  std::vector<bool> base_has;
  for (uint32_t c = 0; c < all_src.size(); ++c) {
    if (all_src[c] >= base_pos.size()) base_pos.resize(all_src[c] + 1), base_has.resize(all_src[c] + 1, false);
    base_pos[all_src[c]] = all.positions[c];
    base_has[all_src[c]] = true;
  }
  auto anchor = [&](long ref, uint32_t& outv, math::Vec3& delta) {
    delta = {0, 0, 0};
    if (body_vertex(ref, outv)) return true;
    if (ref < 0 || static_cast<size_t>(ref) >= base_pos.size() || !base_has[static_cast<size_t>(ref)]) return false;
    const math::Vec3 p = base_pos[static_cast<size_t>(ref)];
    float best = 1e30f;
    for (uint32_t c = 0; c < body.positions.size(); ++c) {
      const float d = math::length_sq(body.positions[c] - p);
      if (d < best) best = d, outv = c;  // lowest index wins ties: deterministic
    }
    delta = p - body.positions[outv];
    return true;
  };
  uint32_t reanchored = 0;

  std::ifstream file(in.mhclo_path);
  if (!file) {
    error = "cannot open " + in.mhclo_path;
    return false;
  }
  asset::FitHeader h{};
  bool have_scale[3] = {false, false, false};
  std::vector<asset::FitBinding> by_source;  // per proxy OBJ position
  std::string line;
  bool in_verts = false;
  int line_no = 0;
  while (std::getline(file, line)) {
    ++line_no;
    const size_t hash = line.find('#');
    if (hash != std::string::npos) line.resize(hash);
    std::istringstream ss(line);
    std::string first;
    if (!(ss >> first)) continue;
    const bool numeric = (first[0] >= '0' && first[0] <= '9') || first[0] == '-';
    if (!numeric) {
      // The vertex block starts at "verts" and runs to "delete_verts" (other keywords may sit in it).
      if (first == "verts") in_verts = true;
      if (first == "delete_verts") in_verts = false;
      const int axis = first == "x_scale" ? 0 : first == "y_scale" ? 1 : first == "z_scale" ? 2 : -1;
      if (axis >= 0) {
        long a = 0, b = 0;
        float d = 0;
        if (!(ss >> a >> b >> d) || !body_vertex(a, h.scale_body[axis][0]) || !body_vertex(b, h.scale_body[axis][1]) || d <= 0) {
          error = in.mhclo_path + ":" + std::to_string(line_no) + ": bad " + first;
          return false;
        }
        h.scale_base[axis] = d * in.scale;
        have_scale[axis] = true;
      }
      continue;
    }
    if (!in_verts) continue;
    std::vector<double> n;
    std::istringstream nums(line);
    double x;
    while (nums >> x) n.push_back(x);
    asset::FitBinding fb{};
    math::Vec3 d;
    if (n.size() == 1) {  // exactly on one base vertex
      if (!anchor(static_cast<long>(n[0]), fb.body[0], d)) {
        error = in.mhclo_path + ":" + std::to_string(line_no) + ": vertex outside the base mesh";
        return false;
      }
      fb.body[1] = fb.body[2] = fb.body[0];
      fb.weight[0] = 1.0f;
      fb.offset[0] = d.x, fb.offset[1] = d.y, fb.offset[2] = d.z;
      reanchored += d.x != 0 || d.y != 0 || d.z != 0;
    } else if (n.size() >= 9) {
      math::Vec3 off{static_cast<float>(n[6]) * in.scale, static_cast<float>(n[7]) * in.scale, static_cast<float>(n[8]) * in.scale};
      for (int k = 0; k < 3; ++k) {
        if (!anchor(static_cast<long>(n[static_cast<size_t>(k)]), fb.body[k], d)) {
          error = in.mhclo_path + ":" + std::to_string(line_no) + ": vertex outside the base mesh";
          return false;
        }
        fb.weight[k] = static_cast<float>(n[3 + static_cast<size_t>(k)]);
        off += d * fb.weight[k];
        reanchored += d.x != 0 || d.y != 0 || d.z != 0;
      }
      fb.offset[0] = off.x, fb.offset[1] = off.y, fb.offset[2] = off.z;
    } else {
      error = in.mhclo_path + ":" + std::to_string(line_no) + ": expected 1 or 9 numbers";
      return false;
    }
    by_source.push_back(fb);
  }
  if (!have_scale[0] || !have_scale[1] || !have_scale[2]) {
    error = in.mhclo_path + ": x_scale, y_scale and z_scale are required";
    return false;
  }
  std::vector<asset::FitBinding> bindings(proxy_src.size());
  for (size_t c = 0; c < proxy_src.size(); ++c) {
    if (proxy_src[c] >= by_source.size()) {
      error = in.mhclo_path + ": fewer bound vertices than the proxy OBJ has";
      return false;
    }
    bindings[c] = by_source[proxy_src[c]];
  }
  (void)reanchored;
  h.vertex_count = static_cast<uint32_t>(bindings.size());
  h.body_vertex_count = static_cast<uint32_t>(body_src.size());
  BlobWriter bw(sizeof(h));
  h.bindings = bw.add(bindings);
  bw.set_header(&h, sizeof(h));
  out = bw.finish(asset::AssetType::Fit, asset::kFitVersion, source_hash);
  return true;
}

}  // namespace kiln::cook
