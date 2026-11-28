#include <kiln/cook/importers.h>

#if defined(_MSC_VER)
#pragma warning(push, 0)
#pragma warning(disable : 4996 4244 4267 4456 4457 4100 4189 4127 4701 4703)
#endif
#define CGLTF_IMPLEMENTATION
#include <cgltf.h>
#define STB_IMAGE_IMPLEMENTATION
#define STBI_FAILURE_USERMSG
#include <stb_image.h>
#if defined(_MSC_VER)
#pragma warning(pop)
#endif

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
#include <map>
#include <sstream>
#include <tuple>

namespace kiln::cook {

using namespace kiln::math;

uint32_t crc32(const unsigned char* data, size_t size, uint32_t crc) {
  static uint32_t table[256];
  static bool ready = false;
  if (!ready) {
    for (uint32_t i = 0; i < 256; ++i) {
      uint32_t c = i;
      for (int k = 0; k < 8; ++k) c = (c & 1) ? 0xEDB88320u ^ (c >> 1) : c >> 1;
      table[i] = c;
    }
    ready = true;
  }
  crc = ~crc;
  for (size_t i = 0; i < size; ++i) crc = table[(crc ^ data[i]) & 0xFF] ^ (crc >> 8);
  return ~crc;
}

bool gunzip(const unsigned char* d, size_t n, std::string& out, std::string& error) {
  if (n < 18 || d[0] != 0x1F || d[1] != 0x8B || d[2] != 8) {
    error = "not a gzip stream";
    return false;
  }
  const unsigned char flags = d[3];
  size_t at = 10;
  if (flags & 4) {  // FEXTRA
    if (at + 2 > n) return error = "truncated gzip header", false;
    at += 2 + (static_cast<size_t>(d[at]) | (static_cast<size_t>(d[at + 1]) << 8));
  }
  for (const unsigned bit : {8u, 16u}) {  // FNAME, FCOMMENT: zero-terminated
    if (!(flags & bit)) continue;
    while (at < n && d[at] != 0) ++at;
    ++at;
  }
  if (flags & 2) at += 2;  // FHCRC
  if (at + 8 > n) return error = "truncated gzip stream", false;
  int len = 0;
  char* raw = stbi_zlib_decode_noheader_malloc(reinterpret_cast<const char*>(d + at), static_cast<int>(n - at - 8), &len);
  if (raw == nullptr) return error = "corrupt deflate data", false;
  out.assign(raw, static_cast<size_t>(len));
  STBI_FREE(raw);
  const unsigned char* t = d + n - 8;
  const uint32_t want_crc = t[0] | (t[1] << 8) | (t[2] << 16) | (static_cast<uint32_t>(t[3]) << 24);
  const uint32_t want_size = t[4] | (t[5] << 8) | (t[6] << 16) | (static_cast<uint32_t>(t[7]) << 24);
  if (static_cast<uint32_t>(out.size()) != want_size || crc32(reinterpret_cast<const unsigned char*>(out.data()), out.size()) != want_crc) {
    error = "gzip checksum mismatch";
    return false;
  }
  return true;
}

bool import_obj(const std::string& path, float scale, SourceMesh& mesh, std::vector<uint32_t>& source_vertex,
                std::string& error, const std::vector<std::string>& groups) {
  std::ifstream in(path);
  if (!in) {
    error = "cannot open " + path;
    return false;
  }
  std::vector<Vec3> v, vn;
  std::vector<Vec2> vt;
  std::map<std::tuple<int, int, int>, uint32_t> remap;
  mesh = {};
  source_vertex.clear();
  std::string line, material = "default";
  bool any_normals = false;
  bool keep_faces = groups.empty();

  auto start_submesh = [&](const std::string& name) {
    const uint32_t at = static_cast<uint32_t>(mesh.indices.size());
    if (!mesh.submeshes.empty()) {
      SourceSubmesh& last = mesh.submeshes.back();
      last.index_count = at - last.first_index;
      if (last.index_count == 0) mesh.submeshes.pop_back();
    }
    mesh.submeshes.push_back({at, 0, name});
  };
  start_submesh(material);

  int line_no = 0;
  while (std::getline(in, line)) {
    ++line_no;
    std::istringstream ss(line);
    std::string tag;
    ss >> tag;
    if (tag == "v") {
      Vec3 p;
      ss >> p.x >> p.y >> p.z;
      v.push_back(p * scale);
    } else if (tag == "vt") {
      Vec2 t;
      ss >> t.x >> t.y;
      vt.push_back({t.x, 1.0f - t.y});  // OBJ V points up; ours points down (Vulkan)
    } else if (tag == "vn") {
      Vec3 n;
      ss >> n.x >> n.y >> n.z;
      vn.push_back(n);
    } else if (tag == "g") {
      std::string g;
      ss >> g;
      keep_faces = groups.empty();
      for (const std::string& want : groups) keep_faces = keep_faces || want == g;
    } else if (tag == "usemtl") {
      ss >> material;
      start_submesh(material);
    } else if (tag == "f" && keep_faces) {
      std::vector<uint32_t> face;
      std::string corner;
      while (ss >> corner) {
        int iv = 0, it = 0, in_ = 0;
        const char* s = corner.c_str();
        iv = std::atoi(s);
        const char* slash = std::strchr(s, '/');
        if (slash) {
          if (slash[1] != '/') it = std::atoi(slash + 1);
          const char* slash2 = std::strchr(slash + 1, '/');
          if (slash2) in_ = std::atoi(slash2 + 1);
        }
        auto fix = [](int i, size_t n) { return i < 0 ? static_cast<int>(n) + i : i - 1; };  // OBJ is 1-based
        iv = fix(iv, v.size());
        it = it ? fix(it, vt.size()) : -1;
        in_ = in_ ? fix(in_, vn.size()) : -1;
        if (iv < 0 || iv >= static_cast<int>(v.size()) || it >= static_cast<int>(vt.size()) ||
            in_ >= static_cast<int>(vn.size())) {
          error = path + ":" + std::to_string(line_no) + ": index out of range";
          return false;
        }
        const auto key = std::make_tuple(iv, it, in_);
        auto found = remap.find(key);
        if (found == remap.end()) {
          const uint32_t id = static_cast<uint32_t>(mesh.positions.size());
          mesh.positions.push_back(v[iv]);
          mesh.uvs.push_back(it >= 0 ? vt[it] : Vec2{0, 0});
          mesh.normals.push_back(in_ >= 0 ? vn[in_] : Vec3{0, 0, 0});
          any_normals = any_normals || in_ >= 0;
          source_vertex.push_back(static_cast<uint32_t>(iv));
          found = remap.emplace(key, id).first;
        }
        face.push_back(found->second);
      }
      for (size_t k = 1; k + 1 < face.size(); ++k) mesh.indices.insert(mesh.indices.end(), {face[0], face[k], face[k + 1]});
    }
  }
  start_submesh("");  // closes the last one
  mesh.submeshes.pop_back();
  if (!any_normals) mesh.normals.clear();  // regenerated by cook_mesh
  if (mesh.positions.empty()) {
    error = path + ": no vertices";
    return false;
  }
  return true;
}

bool import_target(const std::string& path, const std::string& name, float scale,
                   const std::vector<uint32_t>& source_vertex, SourceMesh& mesh, std::string& error) {
  std::ifstream file(path, std::ios::binary);
  if (!file) {
    error = "cannot open " + path;
    return false;
  }
  std::string text((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
  if (path.size() > 3 && path.compare(path.size() - 3, 3, ".gz") == 0) {
    std::string plain;
    if (!gunzip(reinterpret_cast<const unsigned char*>(text.data()), text.size(), plain, error)) {
      error = path + ": " + error;
      return false;
    }
    text.swap(plain);
  }
  std::istringstream in(text);
  // Source position index -> cooked vertices (one OBJ position can become several vertices at UV seams).
  uint32_t max_source = 0;
  for (uint32_t s : source_vertex) max_source = s > max_source ? s : max_source;
  std::vector<std::vector<uint32_t>> cooked_of(max_source + 1);
  for (uint32_t c = 0; c < source_vertex.size(); ++c) cooked_of[source_vertex[c]].push_back(c);

  SourceMorph morph;
  morph.name = name;
  uint32_t used = 0, skipped = 0;
  std::string line;
  int line_no = 0;
  while (std::getline(in, line)) {
    ++line_no;
    if (line.empty() || line[0] == '#') continue;
    std::istringstream ss(line);
    uint32_t index;
    Vec3 d;
    if (!(ss >> index >> d.x >> d.y >> d.z)) continue;
    if (index > max_source) {
      // Not referenced by the cooked faces: either helper geometry dropped by `groups` (fine) or a
      // target made for another base mesh. The second case is caught by the morph-count check below.
      ++skipped;
      continue;
    }
    for (uint32_t c : cooked_of[index]) morph.deltas.push_back({c, d * scale, Vec3{0, 0, 0}});
    ++used;
  }
  if (used == 0 && skipped > 0) {
    error = path + ": none of its vertices are in the base mesh (wrong base mesh?)";
    return false;
  }
  mesh.morphs.push_back(std::move(morph));
  return true;
}

bool import_gltf_mesh(const std::string& path, float scale, SourceMesh& mesh, std::string& error) {
  cgltf_options options{};
  cgltf_data* data = nullptr;
  if (cgltf_parse_file(&options, path.c_str(), &data) != cgltf_result_success) {
    error = "cannot parse glTF " + path;
    return false;
  }
  struct Guard {
    cgltf_data* d;
    ~Guard() { cgltf_free(d); }
  } guard{data};
  if (cgltf_load_buffers(&options, data, path.c_str()) != cgltf_result_success || cgltf_validate(data) != cgltf_result_success) {
    error = "invalid glTF or missing buffers: " + path;
    return false;
  }
  mesh = {};
  for (cgltf_size n = 0; n < data->nodes_count; ++n) {
    const cgltf_node& node = data->nodes[n];
    if (node.mesh == nullptr) continue;
    float world[16];
    cgltf_node_transform_world(&node, world);
    Mat4 m;
    for (int i = 0; i < 16; ++i) m.at(i % 4, i / 4) = world[i];
    const Mat3 nm = transpose(inverse(m.upper3x3()));

    for (cgltf_size p = 0; p < node.mesh->primitives_count; ++p) {
      const cgltf_primitive& prim = node.mesh->primitives[p];
      if (prim.type != cgltf_primitive_type_triangles) continue;
      const cgltf_accessor *pos = nullptr, *nrm = nullptr, *uv = nullptr;
      for (cgltf_size a = 0; a < prim.attributes_count; ++a) {
        const cgltf_attribute& at = prim.attributes[a];
        if (at.type == cgltf_attribute_type_position) pos = at.data;
        if (at.type == cgltf_attribute_type_normal) nrm = at.data;
        if (at.type == cgltf_attribute_type_texcoord && at.index == 0) uv = at.data;
      }
      if (pos == nullptr) continue;
      const uint32_t base = static_cast<uint32_t>(mesh.positions.size());
      for (cgltf_size i = 0; i < pos->count; ++i) {
        float f[3] = {};
        cgltf_accessor_read_float(pos, i, f, 3);
        mesh.positions.push_back(transform_point(m, Vec3{f[0], f[1], f[2]}) * scale);
        if (nrm) {
          cgltf_accessor_read_float(nrm, i, f, 3);
          mesh.normals.push_back(normalize_or(nm * Vec3{f[0], f[1], f[2]}, Vec3::unit_y()));
        }
        float t[2] = {};
        if (uv) cgltf_accessor_read_float(uv, i, t, 2);
        mesh.uvs.push_back({t[0], t[1]});
      }
      const uint32_t first = static_cast<uint32_t>(mesh.indices.size());
      if (prim.indices) {
        for (cgltf_size i = 0; i < prim.indices->count; ++i)
          mesh.indices.push_back(base + static_cast<uint32_t>(cgltf_accessor_read_index(prim.indices, i)));
      } else {
        for (cgltf_size i = 0; i < pos->count; ++i) mesh.indices.push_back(base + static_cast<uint32_t>(i));
      }
      const char* mat = prim.material && prim.material->name ? prim.material->name : "default";
      mesh.submeshes.push_back({first, static_cast<uint32_t>(mesh.indices.size()) - first, mat});
    }
  }
  if (mesh.normals.size() != mesh.positions.size()) mesh.normals.clear();
  if (mesh.positions.empty()) {
    error = path + ": no triangle meshes";
    return false;
  }
  return true;
}

bool import_image(const std::string& path, SourceImage& image, std::string& error) {
  int w = 0, h = 0, comp = 0;
  stbi_uc* px = stbi_load(path.c_str(), &w, &h, &comp, 4);
  if (px == nullptr) {
    error = std::string("cannot load image ") + path + ": " + stbi_failure_reason();
    return false;
  }
  image.width = static_cast<uint32_t>(w);
  image.height = static_cast<uint32_t>(h);
  image.rgba.assign(px, px + size_t{image.width} * image.height * 4);
  stbi_image_free(px);
  return true;
}

}  // namespace kiln::cook
