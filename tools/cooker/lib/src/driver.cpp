#include <kiln/asset/format.h>
#include <kiln/cook/driver.h>
#include <kiln/cook/importers.h>
#include <kiln/cook/fit.h>
#include <kiln/cook/rig.h>
#include <kiln/core/file.h>
#include <kiln/core/hash.h>

#include <yyjson.h>

#include <algorithm>
#include <cinttypes>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <map>

namespace fs = std::filesystem;

namespace kiln::cook {

namespace {

struct InputRecord {
  std::string path;  // relative to source_root, '/' separators
  uint64_t size = 0;
  int64_t mtime = 0;
  uint64_t hash = 0;
};
struct OutputRecord {
  uint64_t settings = 0;
  uint64_t output_hash = 0;
  std::vector<InputRecord> inputs;
};
using CookDb = std::map<std::string, OutputRecord>;

std::string hex(uint64_t v) {
  char buf[17];
  std::snprintf(buf, sizeof(buf), "%016" PRIx64, v);
  return buf;
}
uint64_t unhex(const char* s) { return s ? std::strtoull(s, nullptr, 16) : 0; }

bool read_all(const fs::path& p, std::vector<uint8_t>& out) {
  std::ifstream in(p, std::ios::binary);
  if (!in) return false;
  in.seekg(0, std::ios::end);
  out.resize(static_cast<size_t>(in.tellg()));
  in.seekg(0);
  in.read(reinterpret_cast<char*>(out.data()), static_cast<std::streamsize>(out.size()));
  return static_cast<bool>(in) || out.empty();
}

uint64_t hash_file(const fs::path& p) {
  std::vector<uint8_t> bytes;
  return read_all(p, bytes) ? core::xxh64(bytes.data(), bytes.size(), 0) : 0;
}

bool stat_file(const fs::path& p, uint64_t& size, int64_t& mtime) {
  std::error_code ec;
  size = fs::file_size(p, ec);
  if (ec) return false;
  mtime = static_cast<int64_t>(fs::last_write_time(p, ec).time_since_epoch().count());
  return !ec;
}

// Content hash stored in a cooked file's header (reads only the header). Returns 0 if the header
// is damaged or doesn't match the file size, which forces a re-cook.
uint64_t cooked_hash(const fs::path& p) {
  std::ifstream in(p, std::ios::binary);
  asset::FileHeader h{};
  if (!in.read(reinterpret_cast<char*>(&h), sizeof(h)) || h.magic != asset::kMagic ||
      h.header_size != sizeof(asset::FileHeader))
    return 0;
  std::error_code ec;
  const uintmax_t size = fs::file_size(p, ec);
  if (ec || size != sizeof(asset::FileHeader) + h.payload_size) return 0;
  return h.content_hash;
}

CookDb load_db(const fs::path& path) {
  CookDb db;
  yyjson_doc* doc = yyjson_read_file(path.string().c_str(), 0, nullptr, nullptr);
  if (doc == nullptr) return db;
  yyjson_val* root = yyjson_doc_get_root(doc);
  if (yyjson_get_uint(yyjson_obj_get(root, "cooker")) == kCookerVersion) {
    yyjson_val* outputs = yyjson_obj_get(root, "outputs");
    size_t idx, max;
    yyjson_val *key, *val;
    yyjson_obj_foreach(outputs, idx, max, key, val) {
      OutputRecord r;
      r.settings = unhex(yyjson_get_str(yyjson_obj_get(val, "settings")));
      r.output_hash = unhex(yyjson_get_str(yyjson_obj_get(val, "output_hash")));
      size_t i2, m2;
      yyjson_val* in;
      yyjson_arr_foreach(yyjson_obj_get(val, "inputs"), i2, m2, in) {
        InputRecord ir;
        ir.path = yyjson_get_str(yyjson_obj_get(in, "path"));
        ir.size = yyjson_get_uint(yyjson_obj_get(in, "size"));
        ir.mtime = yyjson_get_sint(yyjson_obj_get(in, "mtime"));
        ir.hash = unhex(yyjson_get_str(yyjson_obj_get(in, "hash")));
        r.inputs.push_back(ir);
      }
      db[yyjson_get_str(key)] = r;
    }
  }
  yyjson_doc_free(doc);
  return db;
}

bool save_db(const fs::path& path, const CookDb& db) {
  yyjson_mut_doc* doc = yyjson_mut_doc_new(nullptr);
  yyjson_mut_val* root = yyjson_mut_obj(doc);
  yyjson_mut_doc_set_root(doc, root);
  yyjson_mut_obj_add_uint(doc, root, "cooker", kCookerVersion);
  yyjson_mut_val* outputs = yyjson_mut_obj_add_obj(doc, root, "outputs");
  for (const auto& [name, r] : db) {
    yyjson_mut_val* o = yyjson_mut_obj_add_obj(doc, outputs, name.c_str());
    yyjson_mut_obj_add_strcpy(doc, o, "settings", hex(r.settings).c_str());
    yyjson_mut_obj_add_strcpy(doc, o, "output_hash", hex(r.output_hash).c_str());
    yyjson_mut_val* arr = yyjson_mut_obj_add_arr(doc, o, "inputs");
    for (const InputRecord& in : r.inputs) {
      yyjson_mut_val* e = yyjson_mut_arr_add_obj(doc, arr);
      yyjson_mut_obj_add_strcpy(doc, e, "path", in.path.c_str());
      yyjson_mut_obj_add_uint(doc, e, "size", in.size);
      yyjson_mut_obj_add_sint(doc, e, "mtime", in.mtime);
      yyjson_mut_obj_add_strcpy(doc, e, "hash", hex(in.hash).c_str());
    }
  }
  size_t len = 0;
  char* text = yyjson_mut_write(doc, YYJSON_WRITE_PRETTY, &len);
  const bool ok = text != nullptr && core::write_file(path.string().c_str(), text, len) == core::FileError::None;
  std::free(text);
  yyjson_mut_doc_free(doc);
  return ok;
}

std::string rel(const fs::path& p, const fs::path& root) {
  std::string s = fs::relative(p, root).generic_string();
  return s;
}

struct Entry {
  std::string type, source, output, kind;
  float scale = 1.0f;
  std::vector<std::string> targets;  // relative paths, sorted
  std::vector<std::string> groups;   // OBJ groups to keep (empty = all)
  std::string spec, rigs_dir;        // rig entries: skeleton spec and MPFB rigs folder
  std::string proxy, body;           // fit entries: the proxy OBJ and the body OBJ
  std::vector<std::string> extra;    // further inputs tracked for re-cooking (spec, rig files)
  uint64_t settings = 0;
};

bool parse_manifest(const CookOptions& o, std::vector<Entry>& entries, std::string& error) {
  yyjson_read_err err{};
  yyjson_doc* doc = yyjson_read_file(o.manifest.c_str(), 0, nullptr, &err);
  if (doc == nullptr) {
    error = "cannot read manifest " + o.manifest + ": " + (err.msg ? err.msg : "?");
    return false;
  }
  size_t idx, max;
  yyjson_val* a;
  yyjson_arr_foreach(yyjson_obj_get(yyjson_doc_get_root(doc), "assets"), idx, max, a) {
    Entry e;
    const char* type = yyjson_get_str(yyjson_obj_get(a, "type"));
    const char* source = yyjson_get_str(yyjson_obj_get(a, "source"));
    const char* output = yyjson_get_str(yyjson_obj_get(a, "output"));
    if (!type || !source || !output) {
      error = "manifest entry " + std::to_string(idx) + " needs type, source and output";
      yyjson_doc_free(doc);
      return false;
    }
    e.type = type;
    e.source = source;
    e.output = output;
    if (yyjson_val* s = yyjson_obj_get(a, "scale")) e.scale = static_cast<float>(yyjson_get_num(s));
    if (const char* k = yyjson_get_str(yyjson_obj_get(a, "kind"))) e.kind = k;
    size_t i2, m2;
    yyjson_val* t;
    yyjson_arr_foreach(yyjson_obj_get(a, "targets"), i2, m2, t) e.targets.push_back(yyjson_get_str(t));
    yyjson_arr_foreach(yyjson_obj_get(a, "groups"), i2, m2, t) e.groups.push_back(yyjson_get_str(t));
    if (const char* px = yyjson_get_str(yyjson_obj_get(a, "proxy"))) {
      e.proxy = px;
      e.extra.push_back(px);
    }
    if (const char* bd = yyjson_get_str(yyjson_obj_get(a, "body"))) {
      e.body = bd;
      e.extra.push_back(bd);
    }
    if (const char* sp = yyjson_get_str(yyjson_obj_get(a, "spec"))) {
      e.spec = sp;
      e.extra.push_back(sp);
    }
    if (const char* rd = yyjson_get_str(yyjson_obj_get(a, "rigs_dir"))) {
      e.rigs_dir = rd;
      std::error_code ec;
      std::vector<std::string> rigs;
      for (const auto& f : fs::directory_iterator(fs::path(o.source_root) / rd, ec)) {
        const std::string fname = f.path().filename().string();
        if (f.is_regular_file() && (fname.rfind("rig.", 0) == 0 || fname.rfind("weights.", 0) == 0) &&
            f.path().extension() == ".json")
          rigs.push_back(rel(f.path(), o.source_root));
      }
      std::sort(rigs.begin(), rigs.end());
      e.extra.insert(e.extra.end(), rigs.begin(), rigs.end());
    }
    // "targets_dir": one folder or a list of folders, searched recursively for .target(.gz) files.
    std::vector<std::string> dirs;
    yyjson_val* td = yyjson_obj_get(a, "targets_dir");
    if (yyjson_is_str(td)) dirs.push_back(yyjson_get_str(td));
    yyjson_arr_foreach(td, i2, m2, t) if (yyjson_is_str(t)) dirs.push_back(yyjson_get_str(t));
    for (const std::string& dir : dirs) {
      std::error_code ec;
      for (const auto& f : fs::recursive_directory_iterator(fs::path(o.source_root) / dir, ec)) {
        const std::string name = f.path().filename().string();
        const bool target = name.size() > 7 && (name.compare(name.size() - 7, 7, ".target") == 0 ||
                                                (name.size() > 10 && name.compare(name.size() - 10, 10, ".target.gz") == 0));
        if (f.is_regular_file() && target) e.targets.push_back(rel(f.path(), o.source_root));
      }
    }
    std::sort(e.targets.begin(), e.targets.end());
    // Settings = this entry's JSON text + format versions (any edit to the entry re-cooks it).
    size_t len = 0;
    char* text = yyjson_val_write(a, 0, &len);
    e.settings = core::hash_combine(core::xxh64(text, len, 0), (uint64_t{kCookerVersion} << 32) | asset::kMeshVersion);
    e.settings = core::hash_combine(core::hash_combine(e.settings, asset::kTextureVersion), asset::kRigVersion);
    if (e.type == "fit") e.settings = core::hash_combine(e.settings, asset::kFitVersion);
    std::free(text);
    entries.push_back(std::move(e));
  }
  yyjson_doc_free(doc);
  return true;
}

std::string morph_name(const std::string& target_rel) {
  fs::path p(target_rel);
  if (p.extension() == ".gz") p.replace_extension("");  // name.target.gz -> name.target
  std::string n = p.replace_extension("").generic_string();
  const size_t cut = n.find("targets/");
  if (cut != std::string::npos) n = n.substr(cut + 8);
  std::replace(n.begin(), n.end(), '/', '.');
  return n;
}

bool cook_entry(const CookOptions& o, const Entry& e, uint64_t source_hash, Bytes& out, std::string& error) {
  const std::string src = (fs::path(o.source_root) / e.source).string();
  if (e.type == "mesh") {
    SourceMesh mesh;
    const std::string ext = fs::path(e.source).extension().string();
    if (ext == ".obj") {
      std::vector<uint32_t> source_vertex;
      if (!import_obj(src, e.scale, mesh, source_vertex, error, e.groups)) return false;
      if (!e.spec.empty()) {  // skinned on the spec skeleton (M8 rig builder)
        RigCookInput in;
        in.obj_path = src;
        in.spec_path = (fs::path(o.source_root) / e.spec).string();
        in.rigs_dir = (fs::path(o.source_root) / e.rigs_dir).string();
        in.scale = e.scale;
        std::vector<std::array<std::pair<uint32_t, float>, 4>> weights;
        if (!compute_skin_weights(in, weights, error)) return false;
        mesh.joints.resize(source_vertex.size());
        mesh.weights.resize(source_vertex.size());
        for (size_t c = 0; c < source_vertex.size(); ++c) {
          const auto& wv = weights[source_vertex[c]];
          for (int k = 0; k < 4; ++k) {
            mesh.joints[c][static_cast<size_t>(k)] = static_cast<uint8_t>(wv[static_cast<size_t>(k)].first);
            mesh.weights[c][static_cast<size_t>(k)] = wv[static_cast<size_t>(k)].second;
          }
        }
      }
      for (const std::string& t : e.targets) {
        if (!import_target((fs::path(o.source_root) / t).string(), morph_name(t), e.scale, source_vertex, mesh, error))
          return false;
      }
    } else if (ext == ".gltf" || ext == ".glb") {
      if (!e.targets.empty()) {
        error = e.output + ": .target files apply to OBJ sources only";
        return false;
      }
      if (!import_gltf_mesh(src, e.scale, mesh, error)) return false;
    } else {
      error = "unsupported mesh source " + e.source;
      return false;
    }
    out = cook_mesh(std::move(mesh), source_hash);
    return true;
  }
  if (e.type == "rig") {
    RigCookInput in;
    in.obj_path = src;
    in.spec_path = (fs::path(o.source_root) / e.spec).string();
    in.rigs_dir = (fs::path(o.source_root) / e.rigs_dir).string();
    in.scale = e.scale;
    for (const std::string& t : e.targets) in.targets.emplace_back((fs::path(o.source_root) / t).string(), morph_name(t));
    return cook_rig(in, source_hash, out, error);
  }
  if (e.type == "fit") {
    FitCookInput in;
    in.mhclo_path = src;
    in.proxy_obj_path = (fs::path(o.source_root) / e.proxy).string();
    in.body_obj_path = (fs::path(o.source_root) / e.body).string();
    in.groups = e.groups;
    in.scale = e.scale;
    return cook_fit(in, source_hash, out, error);
  }
  if (e.type == "texture") {
    SourceImage img;
    if (!import_image(src, img, error)) return false;
    const asset::TextureKind kind = e.kind == "normal" ? asset::TextureKind::Normal
                                    : e.kind == "data" ? asset::TextureKind::Data
                                                       : asset::TextureKind::Color;
    return cook_texture(img, kind, source_hash, out, error);
  }
  error = "unknown asset type '" + e.type + "'";
  return false;
}

asset::AssetType type_of(const std::string& t) {
  return t == "mesh"      ? asset::AssetType::Mesh
         : t == "texture" ? asset::AssetType::Texture
         : t == "rig"     ? asset::AssetType::Rig
         : t == "fit"     ? asset::AssetType::Fit
                          : asset::AssetType::Unknown;
}

}  // namespace

CookStats run_cook(const CookOptions& o) {
  CookStats stats;
  std::vector<Entry> entries;
  std::string error;
  if (!parse_manifest(o, entries, error)) {
    stats.failed = 1;
    stats.errors.push_back(error);
    return stats;
  }
  const fs::path out_root(o.out_root);
  std::error_code ec;
  fs::create_directories(out_root, ec);
  const fs::path db_path = out_root / ".cookdb.json";
  CookDb db = o.force ? CookDb{} : load_db(db_path);
  bool db_dirty = false;

  for (const Entry& e : entries) {
    const fs::path out_file = out_root / e.output;
    std::vector<std::string> inputs = {e.source};
    inputs.insert(inputs.end(), e.extra.begin(), e.extra.end());
    inputs.insert(inputs.end(), e.targets.begin(), e.targets.end());

    // Gather current input records, re-hashing only files whose size or time changed.
    const auto found = db.find(e.output);
    const OutputRecord* old = found != db.end() ? &found->second : nullptr;
    OutputRecord fresh;
    fresh.settings = e.settings;
    bool missing_input = false;
    for (const std::string& in : inputs) {
      InputRecord r;
      r.path = in;
      const fs::path p = fs::path(o.source_root) / in;
      if (!stat_file(p, r.size, r.mtime)) {
        stats.errors.push_back(e.output + ": missing input " + in);
        missing_input = true;
        break;
      }
      const InputRecord* prev = nullptr;
      if (old) {
        for (const InputRecord& x : old->inputs) {
          if (x.path == in) prev = &x;
        }
      }
      r.hash = (prev && prev->size == r.size && prev->mtime == r.mtime) ? prev->hash : hash_file(p);
      fresh.inputs.push_back(r);
    }
    if (missing_input) {
      ++stats.failed;
      continue;
    }

    bool up_to_date = old != nullptr && old->settings == fresh.settings && old->inputs.size() == fresh.inputs.size() &&
                      fs::exists(out_file) && cooked_hash(out_file) == old->output_hash;
    for (size_t i = 0; up_to_date && i < fresh.inputs.size(); ++i) {
      up_to_date = old->inputs[i].path == fresh.inputs[i].path && old->inputs[i].hash == fresh.inputs[i].hash;
    }
    if (up_to_date) {
      ++stats.skipped;
      if (old->inputs[0].mtime != fresh.inputs[0].mtime || old->inputs.back().mtime != fresh.inputs.back().mtime) {
        fresh.output_hash = old->output_hash;  // touched but unchanged: remember the new times
        db[e.output] = fresh;
        db_dirty = true;
      }
      continue;
    }

    uint64_t source_hash = fresh.settings;
    for (const InputRecord& r : fresh.inputs) source_hash = core::hash_combine(source_hash, r.hash);
    Bytes bytes;
    std::string err;
    if (!cook_entry(o, e, source_hash, bytes, err)) {
      ++stats.failed;
      stats.errors.push_back(e.output + ": " + err);
      continue;
    }
    fs::create_directories(out_file.parent_path(), ec);
    if (core::write_file(out_file.string().c_str(), bytes.data(), bytes.size()) != core::FileError::None) {
      ++stats.failed;
      stats.errors.push_back(e.output + ": cannot write " + out_file.string());
      continue;
    }
    fresh.output_hash = reinterpret_cast<const asset::FileHeader*>(bytes.data())->content_hash;
    db[e.output] = fresh;
    db_dirty = true;
    ++stats.cooked;
    stats.cooked_outputs.push_back(e.output);
    if (o.verbose) std::printf("cooked %s (%zu bytes)\n", e.output.c_str(), bytes.size());
  }

  // Rebuild the index when anything changed or it doesn't exist yet.
  const fs::path index_path = out_root / "index.kidx";
  if (db_dirty || !fs::exists(index_path)) {
    std::vector<IndexItem> items;
    for (const Entry& e : entries) {
      const fs::path f = out_root / e.output;
      if (!fs::exists(f)) continue;
      items.push_back({e.output, type_of(e.type), static_cast<uint64_t>(fs::file_size(f, ec)), cooked_hash(f)});
    }
    const Bytes idx = cook_index(items);
    core::write_file(index_path.string().c_str(), idx.data(), idx.size());
  }
  if (db_dirty) save_db(db_path, db);
  return stats;
}

}  // namespace kiln::cook
