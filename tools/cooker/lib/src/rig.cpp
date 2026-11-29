#include <kiln/asset/format.h>
#include <kiln/core/string_id.h>
#include <kiln/cook/importers.h>
#include <kiln/cook/rig.h>

#include <yyjson.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <fstream>
#include <map>
#include <sstream>

namespace kiln::cook {

namespace {

using math::Vec3;

struct Combo {
  std::map<uint32_t, double> w;  // source vertex -> weight (ordered: deterministic)
  Vec3 offset{0, 0, 0};          // metres
};

struct Obj {
  std::vector<Vec3> positions;                       // OBJ units, all vertices
  std::map<std::string, std::vector<uint32_t>> groups;  // group -> unique vertices of its faces
};

bool read_text(const std::string& path, std::string& text, std::string& error) {
  std::ifstream f(path, std::ios::binary);
  if (!f) {
    error = "cannot open " + path;
    return false;
  }
  text.assign((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
  if (path.size() > 3 && path.compare(path.size() - 3, 3, ".gz") == 0) {
    std::string plain;
    if (!gunzip(reinterpret_cast<const unsigned char*>(text.data()), text.size(), plain, error)) {
      error = path + ": " + error;
      return false;
    }
    text.swap(plain);
  }
  return true;
}

bool load_obj(const std::string& path, Obj& obj, std::string& error) {
  std::string text;
  if (!read_text(path, text, error)) return false;
  std::istringstream in(text);
  std::string line, group;
  std::map<std::string, std::map<uint32_t, bool>> sets;
  while (std::getline(in, line)) {
    if (line.size() > 2 && line[0] == 'v' && line[1] == ' ') {
      std::istringstream ss(line.substr(2));
      Vec3 p;
      ss >> p.x >> p.y >> p.z;
      obj.positions.push_back(p);
    } else if (line.size() > 2 && line[0] == 'g' && line[1] == ' ') {
      group = line.substr(2);
      while (!group.empty() && (group.back() == '\r' || group.back() == ' ')) group.pop_back();
    } else if (line.size() > 2 && line[0] == 'f' && line[1] == ' ') {
      std::istringstream ss(line.substr(2));
      std::string tok;
      while (ss >> tok) {
        const long v = std::strtol(tok.c_str(), nullptr, 10);
        if (v > 0) sets[group][static_cast<uint32_t>(v - 1)] = true;
      }
    }
  }
  for (auto& [g, s] : sets) {
    std::vector<uint32_t>& out = obj.groups[g];
    for (auto& [v, _] : s) out.push_back(v);
  }
  return true;
}

class Resolver {
 public:
  Resolver(const Obj& obj, std::string rigs_dir) : obj_(obj), rigs_dir_(std::move(rigs_dir)) {}
  ~Resolver() {
    for (auto& [_, d] : rigs_) yyjson_doc_free(d);
  }

  // Placement JSON ("place" object) -> combo. `named` holds already-resolved spec joints.
  bool resolve(yyjson_val* place, const std::map<std::string, Combo>& named, Combo& out, std::string& error) {
    out = Combo{};
    if (yyjson_val* m = yyjson_obj_get(place, "mpfb")) {
      const char* rig = yyjson_get_str(yyjson_obj_get(place, "rig"));
      const char* end = yyjson_get_str(yyjson_obj_get(place, "end"));
      yyjson_doc* doc = rig_doc(rig ? rig : "game_engine", error);
      if (!doc) return false;
      yyjson_val* joint = yyjson_obj_get(yyjson_doc_get_root(doc), yyjson_get_str(m));
      yyjson_val* point = yyjson_obj_get(joint, end ? end : "head");
      if (!point) {
        error = std::string("MPFB joint not found: ") + (rig ? rig : "") + ":" + yyjson_get_str(m);
        return false;
      }
      const std::string strategy = yyjson_get_str(yyjson_obj_get(point, "strategy"));
      if (strategy == "CUBE") {
        const char* cube = yyjson_get_str(yyjson_obj_get(point, "cube_name"));
        const auto g = cube ? obj_.groups.find(cube) : obj_.groups.end();
        if (g == obj_.groups.end() || g->second.empty()) {
          error = std::string("joint cube group missing in base.obj: ") + (cube ? cube : "?");
          return false;
        }
        for (uint32_t v : g->second) out.w[v] += 1.0 / static_cast<double>(g->second.size());
      } else if (strategy == "MEAN") {
        yyjson_val* idx = yyjson_obj_get(point, "vertex_indices");
        const size_t n = yyjson_arr_size(idx);
        size_t i, max;
        yyjson_val* v;
        yyjson_arr_foreach(idx, i, max, v) out.w[static_cast<uint32_t>(yyjson_get_uint(v))] += 1.0 / static_cast<double>(n);
      } else if (strategy == "VERTEX") {
        out.w[static_cast<uint32_t>(yyjson_get_uint(yyjson_obj_get(point, "vertex_index")))] += 1.0;
      } else {
        error = "unsupported MPFB placement strategy " + strategy;
        return false;
      }
      for (const auto& [v, _] : out.w)
        if (v >= obj_.positions.size()) {
          error = "placement references vertex beyond base.obj";
          return false;
        }
      return true;
    }
    if (yyjson_val* l = yyjson_obj_get(place, "lerp")) {
      const auto a = named.find(yyjson_get_str(yyjson_arr_get(l, 0)));
      const auto b = named.find(yyjson_get_str(yyjson_arr_get(l, 1)));
      if (a == named.end() || b == named.end()) {
        error = "lerp references a joint not resolved yet (order the spec so lerp ends come first)";
        return false;
      }
      const double t = yyjson_get_num(yyjson_obj_get(place, "t"));
      for (const auto& [v, w] : a->second.w) out.w[v] += (1.0 - t) * w;
      for (const auto& [v, w] : b->second.w) out.w[v] += t * w;
      out.offset = a->second.offset * static_cast<float>(1.0 - t) + b->second.offset * static_cast<float>(t);
      if (yyjson_val* off = yyjson_obj_get(place, "offset")) {
        out.offset += Vec3{static_cast<float>(yyjson_get_num(yyjson_arr_get(off, 0))),
                           static_cast<float>(yyjson_get_num(yyjson_arr_get(off, 1))),
                           static_cast<float>(yyjson_get_num(yyjson_arr_get(off, 2)))};
      }
      return true;
    }
    error = "placement needs 'mpfb' or 'lerp'";
    return false;
  }

 private:
  yyjson_doc* rig_doc(const std::string& name, std::string& error) {
    auto it = rigs_.find(name);
    if (it != rigs_.end()) return it->second;
    const std::string path = rigs_dir_ + "/rig." + name + ".json";
    yyjson_doc* d = yyjson_read_file(path.c_str(), 0, nullptr, nullptr);
    if (!d) error = "cannot read " + path;
    else rigs_[name] = d;
    return d;
  }
  const Obj& obj_;
  std::string rigs_dir_;
  std::map<std::string, yyjson_doc*> rigs_;
};

struct Item {
  std::string name;
  int32_t parent = -1;  // joints: parent joint; sockets: attached joint
  uint32_t flags = 0;
  Combo combo;
};

// Reads the skeleton spec and resolves every joint and socket to a vertex combination.
bool resolve_spec(const RigCookInput& in, const Obj& obj, std::vector<Item>& joints, std::vector<Item>& sockets,
                  std::vector<uint64_t>& facs, std::string& error) {
  yyjson_doc* spec = yyjson_read_file(in.spec_path.c_str(), 0, nullptr, nullptr);
  if (!spec) {
    error = "cannot read " + in.spec_path;
    return false;
  }
  yyjson_val* root = yyjson_doc_get_root(spec);
  Resolver res(obj, in.rigs_dir);

  std::map<std::string, Combo> named;
  std::map<std::string, int32_t> index;
  bool ok = true;
  size_t i, n;
  yyjson_val* j;
  yyjson_arr_foreach(yyjson_obj_get(root, "joints"), i, n, j) {
    if (!ok) break;
    Item it;
    it.name = yyjson_get_str(yyjson_obj_get(j, "name"));
    const char* parent = yyjson_get_str(yyjson_obj_get(j, "parent"));
    if (parent && *parent) {
      const auto p = index.find(parent);
      if (p == index.end()) {
        error = "joint " + it.name + ": parent " + parent + " must come first";
        ok = false;
        break;
      }
      it.parent = p->second;
    }
    size_t fi, fn;
    yyjson_val* f;
    yyjson_arr_foreach(yyjson_obj_get(j, "flags"), fi, fn, f) {
      const std::string flag = yyjson_get_str(f);
      if (flag == "twist") it.flags |= asset::kRigTwist;
      if (flag == "jiggle") it.flags |= asset::kRigJiggle;
    }
    index[it.name] = static_cast<int32_t>(joints.size());
    joints.push_back(std::move(it));
  }
  // Placements resolve in passes: a lerp may name joints later in the hierarchy (neck_02 sits
  // between neck_01 and its own child head), so keep resolving until every joint is placed.
  std::vector<yyjson_val*> places;
  yyjson_arr_foreach(yyjson_obj_get(root, "joints"), i, n, j) places.push_back(yyjson_obj_get(j, "place"));
  std::vector<bool> done(joints.size(), false);
  for (size_t remaining = joints.size(); ok && remaining > 0;) {
    size_t progressed = 0;
    for (size_t q = 0; q < joints.size(); ++q) {
      if (done[q]) continue;
      yyjson_val* l = yyjson_obj_get(places[q], "lerp");
      if (l && (!named.count(yyjson_get_str(yyjson_arr_get(l, 0))) || !named.count(yyjson_get_str(yyjson_arr_get(l, 1)))))
        continue;  // an end isn't placed yet
      if (!res.resolve(places[q], named, joints[q].combo, error)) {
        error = "joint " + joints[q].name + ": " + error;
        ok = false;
        break;
      }
      named[joints[q].name] = joints[q].combo;
      done[q] = true;
      ++progressed;
      --remaining;
    }
    if (ok && progressed == 0) {
      error = "lerp placements form a cycle or name unknown joints";
      ok = false;
    }
  }
  // Sockets: an explicit placement, or the joint's position plus a fixed offset.
  yyjson_arr_foreach(yyjson_obj_get(root, "sockets"), i, n, j) {
    if (!ok) break;
    Item it;
    it.name = yyjson_get_str(yyjson_obj_get(j, "name"));
    const char* jn = yyjson_get_str(yyjson_obj_get(j, "joint"));
    const auto p = jn ? index.find(jn) : index.end();
    if (p == index.end()) {
      error = "socket " + it.name + ": unknown joint";
      ok = false;
      break;
    }
    it.parent = p->second;
    if (yyjson_val* place = yyjson_obj_get(j, "place")) {
      if (!res.resolve(place, named, it.combo, error)) {
        error = "socket " + it.name + ": " + error;
        ok = false;
        break;
      }
    } else {
      it.combo = named[jn];
      yyjson_val* off = yyjson_obj_get(j, "offset");
      it.combo.offset += Vec3{static_cast<float>(yyjson_get_num(yyjson_arr_get(off, 0))),
                              static_cast<float>(yyjson_get_num(yyjson_arr_get(off, 1))),
                              static_cast<float>(yyjson_get_num(yyjson_arr_get(off, 2)))};
    }
    sockets.push_back(std::move(it));
  }
  yyjson_arr_foreach(yyjson_obj_get(root, "facs_shapes"), i, n, j) facs.push_back(core::StringId(yyjson_get_str(j)).value());
  yyjson_doc_free(spec);
  return ok;
}

Vec3 combo_position(const Obj& obj, const Combo& c, float scale) {
  double x = 0, y = 0, z = 0;
  for (const auto& [v, w] : c.w) {
    x += w * obj.positions[v].x;
    y += w * obj.positions[v].y;
    z += w * obj.positions[v].z;
  }
  return Vec3{static_cast<float>(x * scale), static_cast<float>(y * scale), static_cast<float>(z * scale)} + c.offset;
}

}  // namespace

bool cook_rig(const RigCookInput& in, uint64_t source_hash, Bytes& out, std::string& error) {
  Obj obj;
  if (!load_obj(in.obj_path, obj, error)) return false;
  std::vector<Item> joints, sockets;
  std::vector<uint64_t> facs;
  if (!resolve_spec(in, obj, joints, sockets, facs, error)) return false;

  // Slots: every source vertex any landmark uses, so each target is applied once per vertex.
  std::vector<int32_t> slot(obj.positions.size(), -1);
  uint32_t slots = 0;
  for (const std::vector<Item>* list : {&joints, &sockets})
    for (const Item& it : *list)
      for (const auto& [v, _] : it.combo.w)
        if (slot[v] < 0) slot[v] = static_cast<int32_t>(slots++);

  // deltas[item] = list of (morph, delta)
  const size_t items = joints.size() + sockets.size();
  std::vector<std::vector<asset::RigDelta>> deltas(items);
  std::vector<Vec3> slot_delta(slots);
  std::vector<uint32_t> touched;
  for (const auto& [path, name] : in.targets) {
    std::string text;
    if (!read_text(path, text, error)) return false;
    for (uint32_t s : touched) slot_delta[s] = Vec3{0, 0, 0};
    touched.clear();
    std::istringstream ss(text);
    std::string line;
    while (std::getline(ss, line)) {
      if (line.empty() || line[0] == '#') continue;
      std::istringstream ls(line);
      uint32_t idx;
      Vec3 d;
      if (!(ls >> idx >> d.x >> d.y >> d.z)) continue;
      if (idx >= slot.size() || slot[idx] < 0) continue;
      slot_delta[static_cast<uint32_t>(slot[idx])] = d * in.scale;
      touched.push_back(static_cast<uint32_t>(slot[idx]));
    }
    if (touched.empty()) continue;
    const uint64_t morph = core::StringId(name).value();
    size_t k = 0;
    for (const std::vector<Item>* list : {&joints, &sockets})
      for (const Item& it : *list) {
        double dx = 0, dy = 0, dz = 0;
        for (const auto& [v, w] : it.combo.w) {
          const Vec3 sd = slot_delta[static_cast<uint32_t>(slot[v])];
          dx += w * sd.x;
          dy += w * sd.y;
          dz += w * sd.z;
        }
        if (std::fabs(dx) + std::fabs(dy) + std::fabs(dz) > 1e-7)
          deltas[k].push_back({morph, {static_cast<float>(dx), static_cast<float>(dy), static_cast<float>(dz)}, 0});
        ++k;
      }
  }

  std::vector<asset::RigJoint> rj;
  std::vector<asset::RigSocket> rs;
  std::vector<asset::RigDelta> all;
  std::string names;
  auto base = [&](const Combo& c) { return combo_position(obj, c, in.scale); };

  size_t k = 0;
  for (const Item& it : joints) {
    const Vec3 b = base(it.combo);
    rj.push_back({core::StringId(it.name).value(), it.parent, it.flags, {b.x, b.y, b.z},
                  static_cast<uint32_t>(all.size()), static_cast<uint32_t>(deltas[k].size()), 0});
    all.insert(all.end(), deltas[k].begin(), deltas[k].end());
    names += it.name;
    names.push_back('\0');
    ++k;
  }
  for (const Item& it : sockets) {
    const Vec3 b = base(it.combo);
    rs.push_back({core::StringId(it.name).value(), static_cast<uint32_t>(it.parent), {b.x, b.y, b.z},
                  static_cast<uint32_t>(all.size()), static_cast<uint32_t>(deltas[k].size())});
    all.insert(all.end(), deltas[k].begin(), deltas[k].end());
    names += it.name;
    names.push_back('\0');
    ++k;
  }

  asset::RigHeader h{};
  h.joint_count = static_cast<uint32_t>(rj.size());
  h.socket_count = static_cast<uint32_t>(rs.size());
  BlobWriter bw(sizeof(h));
  h.joints = bw.add(rj.data(), sizeof(asset::RigJoint), rj.size());
  h.sockets = bw.add(rs.data(), sizeof(asset::RigSocket), rs.size());
  h.deltas = bw.add(all.data(), sizeof(asset::RigDelta), all.size());
  h.name_text = bw.add(names.data(), 1, names.size());
  h.facs = bw.add(facs.data(), sizeof(uint64_t), facs.size());
  bw.set_header(&h, sizeof(h));
  out = bw.finish(asset::AssetType::Rig, asset::kRigVersion, source_hash);
  return true;
}

namespace {

float smoothstep(float a, float b, float x) {
  const float t = std::min(1.0f, std::max(0.0f, (x - a) / (b - a)));
  return t * t * (3.0f - 2.0f * t);
}

std::string lower(std::string s) {
  for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  return s;
}

// weights.<rig>.json -> bone -> list of (vertex, weight)
bool load_weights(const std::string& path, yyjson_doc*& doc, std::string& error) {
  doc = yyjson_read_file(path.c_str(), 0, nullptr, nullptr);
  if (!doc) error = "cannot read " + path;
  return doc != nullptr;
}

}  // namespace

bool compute_skin_weights(const RigCookInput& in, std::vector<std::array<std::pair<uint32_t, float>, 4>>& out,
                          std::string& error) {
  Obj obj;
  if (!load_obj(in.obj_path, obj, error)) return false;
  std::vector<Item> joints, sockets;
  std::vector<uint64_t> facs;
  if (!resolve_spec(in, obj, joints, sockets, facs, error)) return false;
  const size_t nv = obj.positions.size();
  const uint32_t nj = static_cast<uint32_t>(joints.size());
  std::map<std::string, uint32_t> index;
  std::vector<Vec3> jp(nj);
  for (uint32_t j = 0; j < nj; ++j) {
    index[joints[j].name] = j;
    jp[j] = combo_position(obj, joints[j].combo, in.scale);
  }
  auto pos = [&](size_t v) { return obj.positions[v] * in.scale; };
  // Dense per-vertex weights over the spec joints (77 floats x ~19k vertices: fine for a cook step).
  std::vector<float> W(nv * nj, 0.0f);
  auto w = [&](size_t v, uint32_t j) -> float& { return W[v * nj + j]; };

  yyjson_doc* ge = nullptr;
  yyjson_doc* def = nullptr;
  if (!load_weights(in.rigs_dir + "/weights.game_engine.json", ge, error)) return false;
  if (!load_weights(in.rigs_dir + "/weights.default.json", def, error)) {
    yyjson_doc_free(ge);
    return false;
  }
  // 1. Main bones from the game-engine rig (names match ours; its "Root" is our "root").
  {
    yyjson_val* bones = yyjson_obj_get(yyjson_doc_get_root(ge), "weights");
    yyjson_obj_iter it = yyjson_obj_iter_with(bones);
    yyjson_val* key;
    while ((key = yyjson_obj_iter_next(&it))) {
      const auto j = index.find(lower(yyjson_get_str(key)));
      if (j == index.end()) continue;
      size_t i, n;
      yyjson_val* e;
      yyjson_arr_foreach(yyjson_obj_iter_get_val(key), i, n, e) {
        const uint64_t v = yyjson_get_uint(yyjson_arr_get(e, 0));
        if (v < nv) w(v, j->second) += static_cast<float>(yyjson_get_num(yyjson_arr_get(e, 1)));
      }
    }
  }
  // 2. Jaw, tongue, breasts: the default rig's share of each vertex, taken proportionally.
  {
    yyjson_val* bones = yyjson_obj_get(yyjson_doc_get_root(def), "weights");
    std::vector<float> total(nv, 0.0f);
    yyjson_obj_iter it = yyjson_obj_iter_with(bones);
    yyjson_val* key;
    while ((key = yyjson_obj_iter_next(&it))) {
      size_t i, n;
      yyjson_val* e;
      yyjson_arr_foreach(yyjson_obj_iter_get_val(key), i, n, e) {
        const uint64_t v = yyjson_get_uint(yyjson_arr_get(e, 0));
        if (v < nv) total[v] += static_cast<float>(yyjson_get_num(yyjson_arr_get(e, 1)));
      }
    }
    const std::pair<const char*, const char*> takes[] = {
        {"jaw", "jaw"},           {"tongue00", "tongue_01"}, {"tongue01", "tongue_01"}, {"tongue02", "tongue_01"},
        {"tongue03", "tongue_01"}, {"tongue04", "tongue_01"}, {"tongue05.L", "tongue_01"}, {"tongue05.R", "tongue_01"},
        {"tongue06.L", "tongue_01"}, {"tongue06.R", "tongue_01"}, {"tongue07.L", "tongue_01"}, {"tongue07.R", "tongue_01"},
        {"breast.L", "breast_l"}, {"breast.R", "breast_r"}};
    for (const auto& [src, dst] : takes) {
      const auto j = index.find(dst);
      yyjson_val* list = yyjson_obj_get(bones, src);
      if (j == index.end() || !list) continue;
      size_t i, n;
      yyjson_val* e;
      yyjson_arr_foreach(list, i, n, e) {
        const uint64_t v = yyjson_get_uint(yyjson_arr_get(e, 0));
        if (v >= nv || total[v] <= 0.0f) continue;
        const float frac = std::min(1.0f, static_cast<float>(yyjson_get_num(yyjson_arr_get(e, 1))) / total[v]);
        float sum = 0;
        for (uint32_t k = 0; k < nj; ++k) sum += w(v, k);
        if (sum <= 0.0f) continue;
        for (uint32_t k = 0; k < nj; ++k) w(v, k) *= (1.0f - frac);
        w(v, j->second) += frac * sum;
      }
    }
  }
  yyjson_doc_free(ge);
  yyjson_doc_free(def);

  // Child along a bone: the first non-twist, non-jiggle child joint.
  auto main_child = [&](uint32_t p) -> int32_t {
    for (uint32_t c = 0; c < nj; ++c)
      if (joints[c].parent == static_cast<int32_t>(p) && !(joints[c].flags & (asset::kRigTwist | asset::kRigJiggle)) &&
          joints[c].name != "neck_02")
        return static_cast<int32_t>(c);
    return -1;
  };
  // 3. Twist bones and neck_02: the far part of the parent bone's segment.
  for (uint32_t t = 0; t < nj; ++t) {
    const bool split = (joints[t].flags & asset::kRigTwist) || joints[t].name == "neck_02";
    if (!split || joints[t].parent < 0) continue;
    const uint32_t p = static_cast<uint32_t>(joints[t].parent);
    // neck_02 sits between neck_01 and head: its segment runs to head (a child of neck_02 itself).
    int32_t c = main_child(p);
    if (joints[t].name == "neck_02") {
      const auto h = index.find("head");
      c = h == index.end() ? -1 : static_cast<int32_t>(h->second);
    }
    if (c < 0) continue;
    const Vec3 a = jp[p], b = jp[static_cast<uint32_t>(c)];
    const Vec3 ab = b - a;
    const float l2 = math::length_sq(ab);
    if (l2 < 1e-10f) continue;
    for (size_t v = 0; v < nv; ++v) {
      const float wp = w(v, p);
      if (wp <= 0.0f) continue;
      const float s = smoothstep(0.3f, 0.9f, math::dot(pos(v) - a, ab) / l2);
      w(v, t) += s * wp;
      w(v, p) -= s * wp;
    }
  }
  // 4. Other jiggle bones: soft spherical falloff, taken from the parent bone.
  for (uint32_t j = 0; j < nj; ++j) {
    if (!(joints[j].flags & asset::kRigJiggle) || joints[j].parent < 0) continue;
    if (joints[j].name.rfind("breast_", 0) == 0) continue;  // weighted from the default rig above
    const std::string& n = joints[j].name;
    const float radius = n == "belly" ? 0.13f : n.rfind("glute", 0) == 0 ? 0.11f : n.rfind("thigh", 0) == 0 ? 0.09f
                         : n.rfind("upperarm", 0) == 0                    ? 0.06f
                                                                          : 0.035f;  // cheeks
    const uint32_t p = static_cast<uint32_t>(joints[j].parent);
    for (size_t v = 0; v < nv; ++v) {
      const float wp = w(v, p);
      if (wp <= 0.0f) continue;
      const float d = math::length(pos(v) - jp[j]);
      if (d >= radius) continue;
      const float f = 0.6f * smoothstep(0.0f, 1.0f, 1.0f - d / radius);
      w(v, j) += f * wp;
      w(v, p) -= f * wp;
    }
  }
  // 5. Top 4 per vertex, normalised; deterministic order (weight desc, joint asc).
  out.assign(nv, {});
  for (size_t v = 0; v < nv; ++v) {
    std::array<std::pair<uint32_t, float>, 4> best{};
    for (auto& b : best) b = {0u, 0.0f};
    for (uint32_t k = 0; k < nj; ++k) {
      const float x = w(v, k);
      if (x <= 1e-6f) continue;
      for (int s = 0; s < 4; ++s) {
        if (x > best[static_cast<size_t>(s)].second) {
          for (int m = 3; m > s; --m) best[static_cast<size_t>(m)] = best[static_cast<size_t>(m - 1)];
          best[static_cast<size_t>(s)] = {k, x};
          break;
        }
      }
    }
    float sum = 0;
    for (const auto& b : best) sum += b.second;
    if (sum <= 0.0f) {
      // Unweighted vertex (helper geometry): bind it to the root so skinning stays defined.
      best[0] = {0u, 1.0f};
      sum = 1.0f;
    }
    for (auto& b : best) b.second /= sum;
    out[v] = best;
  }
  return true;
}

}  // namespace kiln::cook
