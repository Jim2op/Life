#include <doctest/doctest.h>
#include <kiln/asset/manager.h>
#include <kiln/asset/views.h>
#include <kiln/cook/cook.h>
#include <kiln/core/file.h>

#include <chrono>
#include <filesystem>
#include <string>
#include <thread>
#include <vector>

namespace fs = std::filesystem;
using namespace kiln;
using asset::AssetId;
using asset::LoadState;
using asset::Priority;

namespace {

cook::Bytes mesh_bytes(float size, uint32_t verts = 3) {
  cook::SourceMesh m;
  for (uint32_t i = 0; i < verts; ++i) m.positions.push_back({size * float(i % 2), size * float(i / 2 % 2), float(i)});
  for (uint32_t i = 0; i + 2 < verts; ++i) m.indices.insert(m.indices.end(), {0, i + 1, i + 2});
  return cook::cook_mesh(m, 0);
}

struct Library {
  fs::path root;
  std::vector<std::string> names;
  explicit Library(int count, uint32_t verts = 3) {
    root = fs::temp_directory_path() / ("kiln_stream_" + std::to_string(reinterpret_cast<uintptr_t>(this)));
    std::error_code ec;
    fs::remove_all(root, ec);
    fs::create_directories(root / "m");
    std::vector<cook::IndexItem> items;
    for (int i = 0; i < count; ++i) {
      const std::string rel = "m/mesh" + std::to_string(i) + ".kmesh";
      const cook::Bytes b = mesh_bytes(1.0f + i, verts);
      REQUIRE(core::write_file((root / rel).string().c_str(), b.data(), b.size()) == core::FileError::None);
      items.push_back({rel, asset::AssetType::Mesh, b.size(), 0});
      names.push_back(rel);
    }
    items.push_back({"m/missing.kmesh", asset::AssetType::Mesh, 0, 0});  // indexed but not on disk
    const cook::Bytes idx = cook::cook_index(items);
    REQUIRE(core::write_file((root / "index.kidx").string().c_str(), idx.data(), idx.size()) == core::FileError::None);
  }
  ~Library() {
    std::error_code ec;
    fs::remove_all(root, ec);
  }
  AssetId id(int i) const { return AssetId::from_path(names[i]); }
};

struct Recorder {
  std::vector<AssetId> loaded;
  std::vector<AssetId> unloaded;
  int busy_us = 0;
  bool fail = false;
  static bool on_load(AssetId id, asset::AssetType, const core::Blob& file, void* user) {
    auto* self = static_cast<Recorder*>(user);
    asset::MeshView mv;
    if (!mv.open(file.data(), file.size())) return false;
    if (self->busy_us > 0) {  // simulate expensive processing (GPU upload prep etc.)
      const auto until = std::chrono::steady_clock::now() + std::chrono::microseconds(self->busy_us);
      while (std::chrono::steady_clock::now() < until) {
      }
    }
    self->loaded.push_back(id);
    return !self->fail;
  }
  static void on_unload(AssetId id, asset::AssetType, void* user) { static_cast<Recorder*>(user)->unloaded.push_back(id); }
  asset::LoaderHooks hooks() { return {&on_load, &on_unload, this}; }
};

template <typename Pred>
bool pump(asset::AssetManager& m, Pred done, int max_frames = 2000) {
  for (int i = 0; i < max_frames; ++i) {
    m.update(2.0);
    if (done()) return true;
    std::this_thread::sleep_for(std::chrono::microseconds(200));
  }
  return false;
}

}  // namespace

TEST_CASE("stream: init needs a valid index") {
  asset::AssetManager m;
  CHECK_FALSE(m.init((fs::temp_directory_path() / "kiln_no_such_dir").string().c_str()));
}

TEST_CASE("stream: a requested mesh loads through its hook") {
  Library lib(3);
  Recorder rec;
  asset::AssetManager m;
  REQUIRE(m.init(lib.root.string().c_str()));
  m.set_loader(asset::AssetType::Mesh, rec.hooks());
  const asset::AssetHandle h = m.request(lib.id(1));
  CHECK(m.state(h) == LoadState::Queued);
  REQUIRE(pump(m, [&] { return m.state(h) == LoadState::Loaded; }));
  REQUIRE(m.data(h) != nullptr);
  asset::MeshView mv;
  CHECK(mv.open(m.data(h)->data(), m.data(h)->size()));
  CHECK(rec.loaded.size() == 1);
  m.release(h);
  m.update(1.0);
  CHECK(rec.unloaded.size() == 1);
  CHECK(m.state(h) == LoadState::Unloaded);
}

TEST_CASE("stream: the same id gives the same handle and is reference counted") {
  Library lib(2);
  Recorder rec;
  asset::AssetManager m;
  REQUIRE(m.init(lib.root.string().c_str()));
  m.set_loader(asset::AssetType::Mesh, rec.hooks());
  const asset::AssetHandle a = m.request(lib.id(0));
  const asset::AssetHandle b = m.request(lib.id(0));
  CHECK(a == b);
  REQUIRE(pump(m, [&] { return m.state(a) == LoadState::Loaded; }));
  CHECK(rec.loaded.size() == 1);  // loaded once
  m.release(a);
  m.update(1.0);
  CHECK(m.state(b) == LoadState::Loaded);  // still referenced
  m.release(b);
  m.update(1.0);
  CHECK(rec.unloaded.size() == 1);
}

TEST_CASE("stream: higher priority requests overtake queued ones") {
  Library lib(8);
  Recorder rec;
  asset::AssetManager m;
  REQUIRE(m.init(lib.root.string().c_str(), /*max_in_flight=*/1));
  m.set_loader(asset::AssetType::Mesh, rec.hooks());
  std::vector<asset::AssetHandle> hs;
  for (int i = 0; i < 6; ++i) hs.push_back(m.request(lib.id(i), Priority::Low));
  m.update(2.0);  // mesh0 is now in flight
  hs.push_back(m.request(lib.id(6), Priority::Critical));
  hs.push_back(m.request(lib.id(7), Priority::High));
  REQUIRE(pump(m, [&] { return rec.loaded.size() == 8; }));
  CHECK(rec.loaded[0] == lib.id(0));  // already in flight before the critical request
  CHECK(rec.loaded[1] == lib.id(6));  // critical
  CHECK(rec.loaded[2] == lib.id(7));  // high
  CHECK(rec.loaded[3] == lib.id(1));  // then the lows in request order
  CHECK(rec.loaded[7] == lib.id(5));
}

TEST_CASE("stream: re-requesting at a higher priority upgrades a queued asset") {
  Library lib(4);
  Recorder rec;
  asset::AssetManager m;
  REQUIRE(m.init(lib.root.string().c_str(), 1));
  m.set_loader(asset::AssetType::Mesh, rec.hooks());
  for (int i = 0; i < 4; ++i) m.request(lib.id(i), Priority::Background);
  m.update(2.0);
  m.request(lib.id(3), Priority::Critical);
  REQUIRE(pump(m, [&] { return rec.loaded.size() == 4; }));
  CHECK(rec.loaded[1] == lib.id(3));
}

TEST_CASE("stream: unknown, missing and rejected assets fail cleanly") {
  Library lib(1);
  Recorder rec;
  asset::AssetManager m;
  REQUIRE(m.init(lib.root.string().c_str()));
  m.set_loader(asset::AssetType::Mesh, rec.hooks());
  const asset::AssetHandle unknown = m.request(AssetId::from_path("nope.kmesh"));
  CHECK(m.state(unknown) == LoadState::Failed);
  const asset::AssetHandle missing = m.request(AssetId::from_path("m/missing.kmesh"));
  REQUIRE(pump(m, [&] { return m.state(missing) == LoadState::Failed; }));
  rec.fail = true;
  const asset::AssetHandle rejected = m.request(lib.id(0));
  REQUIRE(pump(m, [&] { return m.state(rejected) == LoadState::Failed; }));
  CHECK(m.data(rejected) == nullptr);
}

TEST_CASE("stream: processing respects the per-frame budget (no hitches)") {
  Library lib(40);
  Recorder rec;
  asset::AssetManager m;
  REQUIRE(m.init(lib.root.string().c_str(), 8));
  rec.busy_us = 600;  // each load costs 0.6 ms of main-thread work
  m.set_loader(asset::AssetType::Mesh, rec.hooks());
  for (int i = 0; i < 40; ++i) m.request(lib.id(i));
  double worst_ms = 0;
  int frames = 0;
  while (rec.loaded.size() < 40 && frames < 5000) {
    const auto t0 = std::chrono::steady_clock::now();
    m.update(2.0);
    worst_ms = std::max(worst_ms, std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count());
    ++frames;
    std::this_thread::sleep_for(std::chrono::microseconds(500));
  }
  MESSAGE("40 assets streamed over " << frames << " frames, worst update " << worst_ms << " ms (budget 2 ms)");
  CHECK(rec.loaded.size() == 40);
  CHECK(worst_ms < 2.0 + 0.6 + 0.5);  // budget + one item that crosses it + scheduling slack
  CHECK(frames > 10);                  // the work really was spread out
}

TEST_CASE("stream: hot reload passes changed files to the hook again") {
  Library lib(2);
  Recorder rec;
  asset::AssetManager m;
  REQUIRE(m.init(lib.root.string().c_str()));
  m.set_hot_reload(true, 0.0);  // poll every update
  m.set_loader(asset::AssetType::Mesh, rec.hooks());
  const asset::AssetHandle h = m.request(lib.id(0));
  REQUIRE(pump(m, [&] { return m.state(h) == LoadState::Loaded; }));
  const uint64_t before = reinterpret_cast<const asset::FileHeader*>(m.data(h)->data())->content_hash;

  std::this_thread::sleep_for(std::chrono::milliseconds(30));
  const cook::Bytes changed = mesh_bytes(9.0f, 5);
  REQUIRE(core::write_file((lib.root / lib.names[0]).string().c_str(), changed.data(), changed.size()) == core::FileError::None);
  REQUIRE(pump(m, [&] { return m.stats().reloads == 1; }));
  CHECK(rec.loaded.size() == 2);
  CHECK(m.state(h) == LoadState::Loaded);
  const uint64_t after = reinterpret_cast<const asset::FileHeader*>(m.data(h)->data())->content_hash;
  CHECK(after != before);
  asset::MeshView mv;
  REQUIRE(mv.open(m.data(h)->data(), m.data(h)->size()));
  CHECK(mv.vertex_count() == 5);
  // No change -> no further reloads.
  for (int i = 0; i < 20; ++i) m.update(1.0);
  CHECK(m.stats().reloads == 1);
}

TEST_CASE("stream: shutdown with reads still in flight is safe") {
  Library lib(30, 2000);
  asset::AssetManager m;
  REQUIRE(m.init(lib.root.string().c_str(), 8));
  for (int i = 0; i < 30; ++i) m.request(lib.id(i));
  m.update(0.1);
  m.shutdown();
}
