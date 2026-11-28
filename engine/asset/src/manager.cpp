#include <kiln/asset/manager.h>
#include <kiln/core/assert.h>
#include <kiln/core/log.h>

#include <tracy/Tracy.hpp>

#include <chrono>
#include <cstdio>
#include <cstring>
#include <new>

namespace kiln::asset {

struct AssetRecord {
  AssetId id;
  AssetType type = AssetType::Unknown;
  LoadState state = LoadState::Unloaded;
  Priority priority = Priority::Normal;
  uint32_t refs = 0;
  uint64_t seq = 0;
  int64_t write_time = -1;
  core::Blob blob;     // current data (Loaded)
  core::Blob pending;  // freshly read bytes waiting for the loader
  bool in_flight = false;
  bool in_processing = false;
  bool reload_queued = false;  // hot reload: waiting for a read slot
  bool reloading = false;      // hot reload: read in flight or waiting for the loader
};

struct AssetManager::InFlight {
  core::AsyncReadRequest request;
  AssetHandle handle;
  bool used = false;
};

namespace {
uint64_t now_ticks() {
  return static_cast<uint64_t>(std::chrono::steady_clock::now().time_since_epoch().count());
}
double ticks_to_ms(uint64_t t) {
  using period = std::chrono::steady_clock::period;
  return static_cast<double>(t) * 1000.0 * period::num / period::den;
}
bool better(const AssetRecord& a, const AssetRecord& b) {  // higher priority first, then FIFO
  return a.priority != b.priority ? a.priority < b.priority : a.seq < b.seq;
}
}  // namespace

AssetManager::AssetManager() = default;
AssetManager::~AssetManager() { shutdown(); }

bool AssetManager::init(const char* cooked_root, uint32_t max_in_flight, core::Allocator& allocator) {
  ZoneScoped;
  KILN_ASSERT_MSG(records_ == nullptr, "AssetManager::init called twice");
  alloc_ = &allocator;
  const size_t len = std::strlen(cooked_root);
  if (len + 1 >= kMaxRoot) return false;
  std::memcpy(root_, cooked_root, len + 1);

  char path[kMaxRoot + 32];
  std::snprintf(path, sizeof(path), "%s/index.kidx", root_);
  if (core::read_file(path, allocator, index_blob_) != core::FileError::None ||
      !index_.open(index_blob_.data(), index_blob_.size())) {
    KILN_LOG_ERROR("asset", "missing or invalid asset index %s", path);
    return false;
  }
  max_in_flight_ = max_in_flight == 0 ? 1 : max_in_flight;
  if (!reader_.init(max_in_flight_ * 2, allocator)) return false;

  records_ = new (allocator.allocate(sizeof(*records_), alignof(core::HandlePool<AssetRecord>)))
      core::HandlePool<AssetRecord>(allocator);
  by_id_ = new (allocator.allocate(sizeof(*by_id_), alignof(core::HashMap<uint64_t, AssetHandle>)))
      core::HashMap<uint64_t, AssetHandle>(allocator);
  processing_ = new (allocator.allocate(sizeof(*processing_), alignof(core::Array<AssetHandle>)))
      core::Array<AssetHandle>(allocator);
  in_flight_ = static_cast<InFlight*>(allocator.allocate(sizeof(InFlight) * max_in_flight_, alignof(InFlight)));
  for (uint32_t i = 0; i < max_in_flight_; ++i) new (&in_flight_[i]) InFlight();
  last_poll_ticks_ = now_ticks();
  KILN_LOG_INFO("asset", "asset index: %u entries in %s", index_.count(), root_);
  return true;
}

void AssetManager::shutdown() {
  if (records_ == nullptr) return;
  reader_.shutdown();  // cancels queued reads, finishes the current one
  records_->for_each([&](AssetHandle, AssetRecord& r) {
    const LoaderHooks& h = hooks_[static_cast<uint32_t>(r.type) & 7];
    if (r.state == LoadState::Loaded && h.on_unload) h.on_unload(r.id, r.type, h.user);
  });
  for (uint32_t i = 0; i < max_in_flight_; ++i) in_flight_[i].~InFlight();
  alloc_->deallocate(in_flight_, sizeof(InFlight) * max_in_flight_);
  using HandleArray = core::Array<AssetHandle>;
  processing_->~HandleArray();
  alloc_->deallocate(processing_, sizeof(*processing_));
  by_id_->~HashMap();
  alloc_->deallocate(by_id_, sizeof(*by_id_));
  records_->~HandlePool();
  alloc_->deallocate(records_, sizeof(*records_));
  records_ = nullptr;
  by_id_ = nullptr;
  processing_ = nullptr;
  in_flight_ = nullptr;
  index_blob_.reset();
}

void AssetManager::set_loader(AssetType type, const LoaderHooks& hooks) { hooks_[static_cast<uint32_t>(type) & 7] = hooks; }

bool AssetManager::known(AssetId id) const { return index_.find(id) != nullptr; }

bool AssetManager::build_path(AssetId id, char* out, size_t size) const {
  const IndexEntry* e = index_.find(id);
  if (e == nullptr) return false;
  const int n = std::snprintf(out, size, "%s/%s", root_, index_.path(*e));
  return n > 0 && static_cast<size_t>(n) < size;
}

AssetHandle AssetManager::request(AssetId id, Priority priority) {
  if (AssetHandle* existing = by_id_->find(id.value)) {
    AssetRecord* r = records_->get(*existing);
    ++r->refs;
    if (priority < r->priority) r->priority = priority;  // upgrade; never downgrade
    return *existing;
  }
  AssetRecord rec;
  rec.id = id;
  rec.refs = 1;
  rec.priority = priority;
  rec.seq = sequence_++;
  const IndexEntry* e = index_.find(id);
  if (e != nullptr) {
    rec.type = e->type;
    rec.state = LoadState::Queued;
  } else {
    rec.state = LoadState::Failed;
    KILN_LOG_WARN("asset", "request for unknown asset %016llx", static_cast<unsigned long long>(id.value));
  }
  const AssetHandle h = records_->create(static_cast<AssetRecord&&>(rec));
  by_id_->insert(id.value, h);
  return h;
}

void AssetManager::release(AssetHandle handle) {
  AssetRecord* r = records_->get(handle);
  KILN_ASSERT_MSG(r != nullptr && r->refs > 0, "release of an unknown or already released asset");
  if (r != nullptr && r->refs > 0) --r->refs;
}

LoadState AssetManager::state(AssetHandle handle) const {
  const AssetRecord* r = records_->get(handle);
  return r ? r->state : LoadState::Unloaded;
}

const core::Blob* AssetManager::data(AssetHandle handle) const {
  const AssetRecord* r = records_->get(handle);
  return r && r->state == LoadState::Loaded ? &r->blob : nullptr;
}

void AssetManager::set_hot_reload(bool enabled, double poll_seconds) {
  hot_reload_ = enabled;
  poll_seconds_ = poll_seconds;
}

StreamStats AssetManager::stats() const {
  StreamStats s;
  s.reloads = reloads_;
  records_->for_each([&](AssetHandle, AssetRecord& r) {
    s.queued += r.state == LoadState::Queued;
    s.in_flight += r.in_flight;
    s.processing += r.in_processing;
    if (r.state == LoadState::Loaded) {
      ++s.loaded;
      s.loaded_bytes += r.blob.size();
    }
  });
  return s;
}

void AssetManager::update(double budget_ms) {
  ZoneScoped;
  const uint64_t start = now_ticks();
  if (hot_reload_ && ticks_to_ms(start - last_poll_ticks_) >= poll_seconds_ * 1000.0) {
    last_poll_ticks_ = start;
    poll_hot_reload();
  }
  collect_reads();
  process(budget_ms, start);
  unload_released();
  start_reads();
}

void AssetManager::poll_hot_reload() {
  ZoneScoped;
  char path[kMaxRoot + core::AsyncReadRequest::kMaxPath];
  records_->for_each([&](AssetHandle, AssetRecord& r) {
    if (r.state != LoadState::Loaded || r.reloading || r.reload_queued) return;
    if (!build_path(r.id, path, sizeof(path))) return;
    const int64_t t = core::file_write_time(path);
    if (t >= 0 && t != r.write_time) {
      r.write_time = t;
      r.reload_queued = true;
      r.seq = sequence_++;
    }
  });
}

void AssetManager::start_reads() {
  char path[kMaxRoot + core::AsyncReadRequest::kMaxPath];
  for (uint32_t slot = 0; slot < max_in_flight_; ++slot) {
    if (in_flight_[slot].used) continue;
    // Highest-priority waiting asset: queued loads, or hot reloads (treated as High).
    AssetHandle best{};
    AssetRecord* best_rec = nullptr;
    records_->for_each([&](AssetHandle h, AssetRecord& r) {
      const bool wants = (r.state == LoadState::Queued && !r.in_flight) || (r.reload_queued && !r.reloading);
      if (!wants || r.refs == 0) return;
      if (best_rec == nullptr || better(r, *best_rec)) {
        best = h;
        best_rec = &r;
      }
    });
    if (best_rec == nullptr) return;
    if (!build_path(best_rec->id, path, sizeof(path)) ||
        !reader_.submit(path, *alloc_, in_flight_[slot].request)) {
      best_rec->state = LoadState::Failed;
      best_rec->reload_queued = false;
      continue;
    }
    in_flight_[slot].used = true;
    in_flight_[slot].handle = best;
    best_rec->in_flight = true;
    if (best_rec->reload_queued) {
      best_rec->reload_queued = false;
      best_rec->reloading = true;
    } else {
      best_rec->state = LoadState::Loading;
    }
  }
}

void AssetManager::collect_reads() {
  char path[kMaxRoot + core::AsyncReadRequest::kMaxPath];
  for (uint32_t slot = 0; slot < max_in_flight_; ++slot) {
    InFlight& f = in_flight_[slot];
    if (!f.used || !f.request.is_done()) continue;
    f.used = false;
    AssetRecord* r = records_->get(f.handle);
    if (r == nullptr) continue;
    r->in_flight = false;
    if (f.request.status() == core::AsyncReadRequest::Status::Done) {
      r->pending = static_cast<core::Blob&&>(f.request.blob());
      if (!r->reloading) r->state = LoadState::Processing;
      r->in_processing = true;
      processing_->push_back(f.handle);
      if (build_path(r->id, path, sizeof(path))) r->write_time = core::file_write_time(path);
    } else {
      KILN_LOG_ERROR("asset", "read failed: %016llx (%s)", static_cast<unsigned long long>(r->id.value),
                     core::file_error_name(f.request.error()));
      if (r->reloading) r->reloading = false;  // keep the old data
      else r->state = LoadState::Failed;
    }
  }
}

void AssetManager::process(double budget_ms, uint64_t start) {
  bool first = true;
  while (!processing_->empty()) {
    if (!first && ticks_to_ms(now_ticks() - start) >= budget_ms) break;  // at least one per frame
    first = false;
    size_t best = 0;
    for (size_t i = 1; i < processing_->size(); ++i) {
      const AssetRecord* a = records_->get((*processing_)[i]);
      const AssetRecord* b = records_->get((*processing_)[best]);
      if (a && b && better(*a, *b)) best = i;
    }
    const AssetHandle h = (*processing_)[best];
    processing_->erase(best);  // keeps FIFO order for equal priorities
    AssetRecord* r = records_->get(h);
    if (r == nullptr) continue;
    r->in_processing = false;
    ZoneScopedN("Asset load hook");
    const LoaderHooks& hooks = hooks_[static_cast<uint32_t>(r->type) & 7];
    const bool ok = hooks.on_load == nullptr || hooks.on_load(r->id, r->type, r->pending, hooks.user);
    if (r->reloading) {
      r->reloading = false;
      if (ok) {
        r->blob = static_cast<core::Blob&&>(r->pending);  // frees the old bytes
        ++reloads_;
        KILN_LOG_INFO("asset", "hot-reloaded %016llx", static_cast<unsigned long long>(r->id.value));
      } else {
        r->pending.reset();
      }
      continue;
    }
    if (ok) {
      r->blob = static_cast<core::Blob&&>(r->pending);
      r->state = LoadState::Loaded;
    } else {
      r->pending.reset();
      r->state = LoadState::Failed;
    }
  }
}

void AssetManager::unload_released() {
  // Collect first: destroying while iterating the pool is not allowed.
  AssetHandle dead[64];
  uint32_t n = 0;
  records_->for_each([&](AssetHandle h, AssetRecord& r) {
    if (r.refs == 0 && !r.in_flight && !r.in_processing && n < 64) dead[n++] = h;
  });
  for (uint32_t i = 0; i < n; ++i) {
    AssetRecord* r = records_->get(dead[i]);
    const LoaderHooks& hooks = hooks_[static_cast<uint32_t>(r->type) & 7];
    if (r->state == LoadState::Loaded && hooks.on_unload) hooks.on_unload(r->id, r->type, hooks.user);
    by_id_->erase(r->id.value);
    records_->destroy(dead[i]);
  }
}

}  // namespace kiln::asset
