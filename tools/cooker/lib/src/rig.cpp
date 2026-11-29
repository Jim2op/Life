#include <kiln/asset/format.h>
#include <kiln/core/string_id.h>
#include <kiln/cook/importers.h>
#include <kiln/cook/rig.h>

#include <yyjson.h>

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

}  // namespace

bool cook_rig(const RigCookInput& in, uint64_t source_hash, Bytes& out, std::string& error) {
  Obj obj;
  if (!load_obj(in.obj_path, obj, error)) return false;
  yyjson_doc* spec = yyjson_read_file(in.spec_path.c_str(), 0, nullptr, nullptr);
  if (!spec) {
    error = "cannot read " + in.spec_path;
    return false;
  }
  yyjson_val* root = yyjson_doc_get_root(spec);
  Resolver res(obj, in.rigs_dir);

  struct Item {
    std::string name;
    int32_t parent = -1;  // joints: parent joint; sockets: attached joint
    uint32_t flags = 0;
    Combo combo;
  };
  std::vector<Item> joints, sockets;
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
  std::vector<uint64_t> facs;
  yyjson_arr_foreach(yyjson_obj_get(root, "facs_shapes"), i, n, j) facs.push_back(core::StringId(yyjson_get_str(j)).value());
  yyjson_doc_free(spec);
  if (!ok) return false;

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
  auto base = [&](const Combo& c) {
    double x = 0, y = 0, z = 0;
    for (const auto& [v, w] : c.w) {
      x += w * obj.positions[v].x;
      y += w * obj.positions[v].y;
      z += w * obj.positions[v].z;
    }
    return Vec3{static_cast<float>(x * in.scale), static_cast<float>(y * in.scale), static_cast<float>(z * in.scale)} +
           c.offset;
  };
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

}  // namespace kiln::cook
