#include <doctest/doctest.h>
#include <kiln/asset/views.h>
#include <kiln/cook/driver.h>
#include <kiln/cook/importers.h>
#include <kiln/core/file.h>
#include <kiln/core/string_id.h>

#if defined(_MSC_VER)
#pragma warning(push, 0)
#endif
#define STB_IMAGE_WRITE_IMPLEMENTATION
#include <stb_image_write.h>
#if defined(_MSC_VER)
#pragma warning(pop)
#endif

#include <chrono>
#include <cstddef>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <thread>

namespace fs = std::filesystem;
using namespace kiln;

namespace {

struct Workspace {
  fs::path root, src, out;
  Workspace() {
    root = fs::temp_directory_path() / ("kiln_cook_test_" + std::to_string(reinterpret_cast<uintptr_t>(this)));
    std::error_code ec;
    fs::remove_all(root, ec);
    src = root / "source";
    out = root / "cooked";
    fs::create_directories(src / "mh" / "targets" / "face");
    write_grid_obj(src / "mh" / "base.obj", 20);
    for (int i = 0; i < 50; ++i) write_target(src / "mh" / "targets" / "face" / ("t" + std::to_string(i) + ".target"), i, 0.001f);
    write_png(src / "albedo.png");
    write_gltf(src / "prop.gltf");
    write_manifest(0.1);
  }
  ~Workspace() {
    std::error_code ec;
    fs::remove_all(root, ec);
  }

  static void write_grid_obj(const fs::path& p, int n) {
    std::ofstream f(p);
    f << "# grid with a UV seam down the middle\n";
    for (int y = 0; y <= n; ++y)
      for (int x = 0; x <= n; ++x) f << "v " << x << " " << y << " 0\n";
    for (int y = 0; y <= n; ++y)
      for (int x = 0; x <= n; ++x) f << "vt " << float(x) / n << " " << float(y) / n << "\n";
    f << "vt 0.5 0.5\n";  // seam uv
    const int seam_vt = (n + 1) * (n + 1) + 1;
    for (int y = 0; y < n; ++y) {
      if (y == n / 2) f << "usemtl lower\n";
      for (int x = 0; x < n; ++x) {
        const int a = y * (n + 1) + x + 1, b = a + 1, c = a + n + 2, d = a + n + 1;
        const bool seam = x == n / 2;
        f << "f " << a << "/" << (seam ? seam_vt : a) << " " << b << "/" << b << " " << c << "/" << c << " " << d << "/" << d << "\n";
      }
    }
  }
  static void write_target(const fs::path& p, int i, float amount) {
    std::ofstream f(p);
    f << "# morph " << i << "\n";
    for (int v = i; v < 441; v += 7) f << v << " " << amount << " " << -amount * 0.5f << " " << amount * i << "\n";
  }
  static void write_png(const fs::path& p) {
    std::vector<unsigned char> px(32 * 32 * 4);
    for (int i = 0; i < 32 * 32; ++i) {
      px[i * 4] = static_cast<unsigned char>(i % 32 * 8);
      px[i * 4 + 1] = static_cast<unsigned char>(i / 32 * 8);
      px[i * 4 + 2] = 90;
      px[i * 4 + 3] = 255;
    }
    stbi_write_png(p.string().c_str(), 32, 32, 4, px.data(), 32 * 4);
  }
  static void write_gltf(const fs::path& p) {
    // One triangle: 3 positions (36 bytes) + 3 uint16 indices (6 bytes, padded to 8), base64 data URI.
    const float pos[9] = {0, 0, 0, 1, 0, 0, 0, 1, 0};
    const uint16_t idx[4] = {0, 1, 2, 0};
    std::string bin(reinterpret_cast<const char*>(pos), 36);
    bin.append(reinterpret_cast<const char*>(idx), 8);
    static const char* b64 = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string enc;
    for (size_t i = 0; i < bin.size(); i += 3) {
      const uint32_t v = (uint8_t(bin[i]) << 16) | ((i + 1 < bin.size() ? uint8_t(bin[i + 1]) : 0) << 8) |
                         (i + 2 < bin.size() ? uint8_t(bin[i + 2]) : 0);
      enc += b64[(v >> 18) & 63];
      enc += b64[(v >> 12) & 63];
      enc += i + 1 < bin.size() ? b64[(v >> 6) & 63] : '=';
      enc += i + 2 < bin.size() ? b64[v & 63] : '=';
    }
    std::ofstream f(p);
    f << R"({"asset":{"version":"2.0"},"scene":0,"scenes":[{"nodes":[0]}],
"nodes":[{"mesh":0,"translation":[0,0,5]}],
"meshes":[{"primitives":[{"attributes":{"POSITION":0},"indices":1}]}],
"buffers":[{"byteLength":44,"uri":"data:application/octet-stream;base64,)" << enc << R"("}],
"bufferViews":[{"buffer":0,"byteOffset":0,"byteLength":36},{"buffer":0,"byteOffset":36,"byteLength":6}],
"accessors":[{"bufferView":0,"componentType":5126,"count":3,"type":"VEC3","min":[0,0,0],"max":[1,1,0]},
{"bufferView":1,"componentType":5123,"count":3,"type":"SCALAR"}]})";
  }
  void write_manifest(double scale) {
    std::ofstream f(root / "cook.json");
    f << R"({"assets":[
  {"type":"mesh","source":"mh/base.obj","output":"characters/base.kmesh","scale":)" << scale << R"(,"targets_dir":"mh/targets"},
  {"type":"texture","source":"albedo.png","output":"textures/albedo.ktex","kind":"color"},
  {"type":"mesh","source":"prop.gltf","output":"props/prop.kmesh"}
]})";
  }
  cook::CookStats cook() const {
    cook::CookOptions o;
    o.manifest = (root / "cook.json").string();
    o.source_root = src.string();
    o.out_root = out.string();
    return cook::run_cook(o);
  }
  std::vector<uint8_t> read(const char* rel) const {
    core::Blob blob;
    REQUIRE(core::read_file((out / rel).string().c_str(), core::default_allocator(), blob) == core::FileError::None);
    return {blob.data(), blob.data() + blob.size()};
  }
};

void bump_mtime(const fs::path& p) {
  std::this_thread::sleep_for(std::chrono::milliseconds(20));
  fs::last_write_time(p, fs::file_time_type::clock::now());
}

}  // namespace

TEST_CASE("cooker: first run cooks everything; MakeHuman-style mesh gets 50 morph targets") {
  Workspace ws;
  const cook::CookStats s = ws.cook();
  for (const auto& e : s.errors) MESSAGE(e);
  CHECK(s.cooked == 3);
  CHECK(s.failed == 0);

  const auto mesh = ws.read("characters/base.kmesh");
  asset::MeshView mv;
  REQUIRE(mv.open(mesh.data(), mesh.size()));
  CHECK(mv.morphs().count == 50);
  CHECK(mv.find_morph(core::StringId{"face.t7"}.value()) >= 0);
  CHECK(mv.submeshes().count == 2);  // default + "lower"
  CHECK(mv.vertex_count() > 441);   // the UV seam split some vertices
  CHECK(std::fabs(mv.position(mv.vertex_count() - 1).x) <= 2.0f + 1e-3f);  // scale 0.1 applied

  const auto prop = ws.read("props/prop.kmesh");
  asset::MeshView pv;
  REQUIRE(pv.open(prop.data(), prop.size()));
  CHECK(pv.vertex_count() == 3);
  CHECK(pv.position(0).z == doctest::Approx(5.0f).epsilon(1e-3));  // node transform applied

  const auto tex = ws.read("textures/albedo.ktex");
  asset::TextureView tv;
  CHECK(tv.open(tex.data(), tex.size()));

  const auto index = ws.read("index.kidx");
  asset::IndexView iv;
  REQUIRE(iv.open(index.data(), index.size()));
  CHECK(iv.count() == 3);
  CHECK(iv.find(asset::AssetId::from_path("characters/base.kmesh")) != nullptr);
}

TEST_CASE("cooker: a second run with no changes is a no-op") {
  Workspace ws;
  REQUIRE(ws.cook().cooked == 3);
  const auto before = fs::last_write_time(ws.out / "characters/base.kmesh");
  const cook::CookStats s = ws.cook();
  CHECK(s.cooked == 0);
  CHECK(s.skipped == 3);
  CHECK(fs::last_write_time(ws.out / "characters/base.kmesh") == before);
}

TEST_CASE("cooker: touching a file without changing it does not re-cook") {
  Workspace ws;
  REQUIRE(ws.cook().cooked == 3);
  bump_mtime(ws.src / "mh" / "targets" / "face" / "t3.target");
  bump_mtime(ws.src / "albedo.png");
  const cook::CookStats s = ws.cook();
  CHECK(s.cooked == 0);
  CHECK(s.skipped == 3);
}

TEST_CASE("cooker: changing one target re-cooks only that mesh") {
  Workspace ws;
  REQUIRE(ws.cook().cooked == 3);
  Workspace::write_target(ws.src / "mh" / "targets" / "face" / "t3.target", 3, 0.002f);
  const cook::CookStats s = ws.cook();
  CHECK(s.cooked == 1);
  REQUIRE(s.cooked_outputs.size() == 1);
  CHECK(s.cooked_outputs[0] == "characters/base.kmesh");
}

TEST_CASE("cooker: adding a target file re-cooks the mesh") {
  Workspace ws;
  REQUIRE(ws.cook().cooked == 3);
  Workspace::write_target(ws.src / "mh" / "targets" / "face" / "t50.target", 50, 0.001f);
  CHECK(ws.cook().cooked == 1);
  const auto mesh = ws.read("characters/base.kmesh");
  asset::MeshView mv;
  REQUIRE(mv.open(mesh.data(), mesh.size()));
  CHECK(mv.morphs().count == 51);
}

TEST_CASE("cooker: editing an entry's settings re-cooks that entry") {
  Workspace ws;
  REQUIRE(ws.cook().cooked == 3);
  ws.write_manifest(0.2);
  const cook::CookStats s = ws.cook();
  CHECK(s.cooked == 1);
  CHECK(s.skipped == 2);
}

TEST_CASE("cooker: a deleted or tampered output is rebuilt") {
  Workspace ws;
  REQUIRE(ws.cook().cooked == 3);
  fs::remove(ws.out / "textures/albedo.ktex");
  CHECK(ws.cook().cooked == 1);
  {
    std::fstream f(ws.out / "props/prop.kmesh", std::ios::in | std::ios::out | std::ios::binary);
    f.seekp(offsetof(asset::FileHeader, content_hash));
    const char junk[8] = {1, 2, 3, 4, 5, 6, 7, 8};
    f.write(junk, 8);
  }
  CHECK(ws.cook().cooked == 1);
}

TEST_CASE("cooker: --force re-cooks everything") {
  Workspace ws;
  REQUIRE(ws.cook().cooked == 3);
  cook::CookOptions o;
  o.manifest = (ws.root / "cook.json").string();
  o.source_root = ws.src.string();
  o.out_root = ws.out.string();
  o.force = true;
  CHECK(cook::run_cook(o).cooked == 3);
}

TEST_CASE("cooker: a missing source is reported and the rest still cook") {
  Workspace ws;
  fs::remove(ws.src / "albedo.png");
  const cook::CookStats s = ws.cook();
  CHECK(s.failed == 1);
  CHECK(s.cooked == 2);
  REQUIRE(!s.errors.empty());
  CHECK(s.errors[0].find("albedo.png") != std::string::npos);
}

TEST_CASE("obj importer: a target applies to every vertex split from the same OBJ position") {
  Workspace ws;
  cook::SourceMesh mesh;
  std::vector<uint32_t> source_vertex;
  std::string err;
  REQUIRE(cook::import_obj((ws.src / "mh" / "base.obj").string(), 1.0f, mesh, source_vertex, err));
  // Find an OBJ position that became two cooked vertices (the seam).
  std::vector<int> count(441, 0);
  for (uint32_t s : source_vertex) ++count[s];
  int split = -1;
  for (int i = 0; i < 441 && split < 0; ++i)
    if (count[i] > 1) split = i;
  REQUIRE(split >= 0);
  { std::ofstream f(ws.src / "seam.target"); f << split << " 0.01 0 0\n"; }
  REQUIRE(cook::import_target((ws.src / "seam.target").string(), "seam", 1.0f, source_vertex, mesh, err));
  int hits = 0;
  for (const auto& d : mesh.morphs[0].deltas) hits += source_vertex[d.vertex] == static_cast<uint32_t>(split);
  CHECK(hits == count[split]);
}

TEST_CASE("target importer: indices beyond the base mesh are an error") {
  Workspace ws;
  cook::SourceMesh mesh;
  std::vector<uint32_t> source_vertex;
  std::string err;
  REQUIRE(cook::import_obj((ws.src / "mh" / "base.obj").string(), 1.0f, mesh, source_vertex, err));
  { std::ofstream f(ws.src / "bad.target"); f << "99999 0 0 0\n"; }
  CHECK_FALSE(cook::import_target((ws.src / "bad.target").string(), "bad", 1.0f, source_vertex, mesh, err));
  CHECK(err.find("none of its vertices are in the base mesh") != std::string::npos);
}

namespace {
// gzip of "# test\n0 0.1 0 0\n2 0 0.2 0\n" (Python gzip, mtime 0).
const unsigned char kGzTarget[] = {0x1f, 0x8b, 0x08, 0x00, 0x00, 0x00, 0x00, 0x00, 0x02, 0xff, 0x53, 0x56, 0x28, 0x49,
                                   0x2d, 0x2e, 0xe1, 0x32, 0x50, 0x30, 0xd0, 0x33, 0x54, 0x00, 0x92, 0x5c, 0x46, 0x20,
                                   0x52, 0x0f, 0x48, 0x72, 0x01, 0x00, 0x00, 0xb9, 0xec, 0x7e, 0x1b, 0x00, 0x00, 0x00};
}  // namespace

TEST_CASE("gunzip: decodes a gzip stream and rejects corruption") {
  std::string out, err;
  REQUIRE(cook::gunzip(kGzTarget, sizeof(kGzTarget), out, err));
  CHECK(out == "# test\n0 0.1 0 0\n2 0 0.2 0\n");
  unsigned char bad[sizeof(kGzTarget)];
  std::memcpy(bad, kGzTarget, sizeof(bad));
  bad[sizeof(bad) - 6] ^= 0x55;  // CRC
  CHECK_FALSE(cook::gunzip(bad, sizeof(bad), out, err));
  CHECK_FALSE(cook::gunzip(kGzTarget, 5, out, err));
  CHECK(cook::crc32(reinterpret_cast<const unsigned char*>("123456789"), 9) == 0xCBF43926u);  // standard check value
}

TEST_CASE("target importer: .target.gz files work, and targets_dir picks them up") {
  Workspace ws;
  cook::SourceMesh mesh;
  std::vector<uint32_t> source_vertex;
  std::string err;
  REQUIRE(cook::import_obj((ws.src / "mh" / "base.obj").string(), 1.0f, mesh, source_vertex, err));
  { std::ofstream f(ws.src / "mh" / "targets" / "face" / "zipped.target.gz", std::ios::binary); f.write(reinterpret_cast<const char*>(kGzTarget), sizeof(kGzTarget)); }
  REQUIRE(cook::import_target((ws.src / "mh" / "targets" / "face" / "zipped.target.gz").string(), "zipped", 1.0f, source_vertex, mesh, err));
  CHECK(mesh.morphs.back().deltas.size() >= 2);
  // The whole-directory cook now has 51 morphs, one named "face.zipped".
  ws.write_manifest(1.0);
  REQUIRE(ws.cook().failed == 0);
  const std::vector<uint8_t> bytes = ws.read("characters/base.kmesh");
  asset::MeshView view;
  REQUIRE(view.open(bytes.data(), bytes.size()));
  CHECK(view.morphs().count == 51);
  CHECK(view.find_morph(core::StringId{"face.zipped"}.value()) >= 0);
}

TEST_CASE("obj importer: groups keep only the named groups' faces") {
  Workspace ws;
  {
    std::ofstream f(ws.src / "groups.obj");
    f << "v 0 0 0\nv 1 0 0\nv 0 1 0\nv 5 5 5\nv 6 5 5\nv 5 6 5\n"
         "g body\nf 1 2 3\ng helper-tights\nf 4 5 6\n";
  }
  cook::SourceMesh all, body;
  std::vector<uint32_t> sv_all, sv_body;
  std::string err;
  REQUIRE(cook::import_obj((ws.src / "groups.obj").string(), 1.0f, all, sv_all, err));
  REQUIRE(cook::import_obj((ws.src / "groups.obj").string(), 1.0f, body, sv_body, err, {"body"}));
  CHECK(all.indices.size() == 6);
  CHECK(body.indices.size() == 3);
  CHECK(body.positions.size() == 3);
  // A target touching both groups keeps only the body part.
  { std::ofstream f(ws.src / "both.target"); f << "0 0.1 0 0\n4 0.1 0 0\n"; }
  REQUIRE(cook::import_target((ws.src / "both.target").string(), "both", 1.0f, sv_body, body, err));
  CHECK(body.morphs[0].deltas.size() == 1);
}
