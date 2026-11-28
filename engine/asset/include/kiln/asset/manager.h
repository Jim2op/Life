#pragma once

#include <kiln/asset/asset_id.h>
#include <kiln/asset/views.h>
#include <kiln/core/array.h>
#include <kiln/core/file.h>
#include <kiln/core/handle.h>
#include <kiln/core/hash_map.h>

#include <cstdint>

namespace kiln::asset {

enum class Priority : uint8_t { Critical = 0, High = 1, Normal = 2, Low = 3, Background = 4 };
enum class LoadState : uint8_t { Unloaded, Queued, Loading, Processing, Loaded, Failed };

// Per-type hooks, run on the thread that calls update(). on_load receives the whole cooked file;
// the blob stays alive (and unchanged) until on_unload, so loaders may keep views into it. On hot
// reload on_load is called again with the new bytes; the old blob is freed right after.
struct LoaderHooks {
  bool (*on_load)(AssetId id, AssetType type, const core::Blob& file, void* user) = nullptr;
  void (*on_unload)(AssetId id, AssetType type, void* user) = nullptr;
  void* user = nullptr;
};

struct AssetRecord;  // internal
using AssetHandle = core::Handle<AssetRecord>;

struct StreamStats {
  uint32_t queued = 0;
  uint32_t in_flight = 0;
  uint32_t processing = 0;
  uint32_t loaded = 0;
  uint64_t loaded_bytes = 0;
  uint32_t reloads = 0;
};

// Asynchronous, prioritised asset streaming over the cooked index.
//  - request() is cheap and never blocks; the same id returns the same handle (reference counted).
//  - At most `max_in_flight` reads run at once, always the highest-priority queued assets first.
//  - update(budget_ms) runs completed loads through the type hooks until the budget is used up
//    (at least one per call), so streaming never causes a long frame.
//  - Hot reload (debug tools): changed cooked files are re-read and passed to on_load again.
class AssetManager {
 public:
  static constexpr uint32_t kMaxRoot = 400;

  AssetManager();
  ~AssetManager();
  AssetManager(const AssetManager&) = delete;
  AssetManager& operator=(const AssetManager&) = delete;

  // Loads <cooked_root>/index.kidx. Fails if it is missing or invalid.
  bool init(const char* cooked_root, uint32_t max_in_flight = 8, core::Allocator& allocator = core::default_allocator());
  void shutdown();

  void set_loader(AssetType type, const LoaderHooks& hooks);

  AssetHandle request(AssetId id, Priority priority = Priority::Normal);
  void release(AssetHandle handle);  // unloads in update() once nothing holds it

  LoadState state(AssetHandle handle) const;
  const core::Blob* data(AssetHandle handle) const;  // non-null when Loaded
  bool known(AssetId id) const;                      // listed in the index

  void update(double budget_ms);

  void set_hot_reload(bool enabled, double poll_seconds = 0.5);
  StreamStats stats() const;

 private:
  struct InFlight;
  bool build_path(AssetId id, char* out, size_t size) const;
  void poll_hot_reload();
  void start_reads();
  void collect_reads();
  void process(double budget_ms, uint64_t start_ticks);
  void unload_released();

  core::Allocator* alloc_ = nullptr;
  char root_[kMaxRoot] = {};
  core::Blob index_blob_;
  IndexView index_;
  core::AsyncFileReader reader_;
  core::HandlePool<AssetRecord>* records_ = nullptr;
  core::HashMap<uint64_t, AssetHandle>* by_id_ = nullptr;
  InFlight* in_flight_ = nullptr;
  uint32_t max_in_flight_ = 0;
  core::Array<AssetHandle>* processing_ = nullptr;
  LoaderHooks hooks_[8];
  bool hot_reload_ = false;
  double poll_seconds_ = 0.5;
  uint64_t last_poll_ticks_ = 0;
  uint32_t reloads_ = 0;
  uint64_t sequence_ = 0;  // FIFO order within a priority
};

}  // namespace kiln::asset
