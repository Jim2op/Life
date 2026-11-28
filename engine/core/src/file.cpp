#include <kiln/core/assert.h>
#include <kiln/core/file.h>

#include <tracy/Tracy.hpp>

#include <condition_variable>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <new>
#include <thread>

#if defined(_WIN32)
#include <windows.h>
#else
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace kiln::core {

const char* file_error_name(FileError e) {
  switch (e) {
    case FileError::None: return "none";
    case FileError::NotFound: return "not found";
    case FileError::AccessDenied: return "access denied";
    case FileError::ReadFailed: return "read failed";
    case FileError::WriteFailed: return "write failed";
    case FileError::OutOfMemory: return "out of memory";
    case FileError::InvalidPath: return "invalid path";
  }
  return "?";
}

#if defined(_WIN32)

namespace {

constexpr int kMaxWidePath = 1024;

// UTF-8 -> UTF-16 into a stack buffer (no heap). Returns false if it doesn't fit.
bool widen(const char* utf8, wchar_t (&out)[kMaxWidePath]) {
  const int n = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, utf8, -1, out, kMaxWidePath);
  return n > 0;
}

FileError map_error(DWORD code, FileError fallback) {
  switch (code) {
    case ERROR_FILE_NOT_FOUND:
    case ERROR_PATH_NOT_FOUND: return FileError::NotFound;
    case ERROR_ACCESS_DENIED:
    case ERROR_SHARING_VIOLATION: return FileError::AccessDenied;
    case ERROR_INVALID_NAME: return FileError::InvalidPath;
    default: return fallback;
  }
}

}  // namespace

FileError read_file(const char* path, Allocator& allocator, Blob& out) {
  ZoneScoped;
  out.reset();
  wchar_t wpath[kMaxWidePath];
  if (!widen(path, wpath)) return FileError::InvalidPath;
  HANDLE h = CreateFileW(wpath, GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                         FILE_ATTRIBUTE_NORMAL | FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
  if (h == INVALID_HANDLE_VALUE) return map_error(GetLastError(), FileError::ReadFailed);

  LARGE_INTEGER size;
  if (!GetFileSizeEx(h, &size)) {
    CloseHandle(h);
    return FileError::ReadFailed;
  }
  const size_t total = static_cast<size_t>(size.QuadPart);
  if (total == 0) {
    CloseHandle(h);
    return FileError::None;
  }
  auto* data = static_cast<unsigned char*>(allocator.allocate(total, 16));
  if (data == nullptr) {
    CloseHandle(h);
    return FileError::OutOfMemory;
  }
  size_t done = 0;
  while (done < total) {
    const DWORD chunk = static_cast<DWORD>(total - done > (1u << 30) ? (1u << 30) : total - done);
    DWORD got = 0;
    if (!ReadFile(h, data + done, chunk, &got, nullptr) || got == 0) {
      CloseHandle(h);
      allocator.deallocate(data, total);
      return FileError::ReadFailed;
    }
    done += got;
  }
  CloseHandle(h);
  out = Blob(data, total, &allocator);
  return FileError::None;
}

FileError write_file(const char* path, const void* data, size_t size) {
  ZoneScoped;
  wchar_t wpath[kMaxWidePath];
  wchar_t wtmp[kMaxWidePath];
  if (!widen(path, wpath)) return FileError::InvalidPath;
  const size_t len = wcslen(wpath);
  if (len + 6 >= kMaxWidePath) return FileError::InvalidPath;
  std::memcpy(wtmp, wpath, len * sizeof(wchar_t));
  std::memcpy(wtmp + len, L".tmp~", 6 * sizeof(wchar_t));

  HANDLE h = CreateFileW(wtmp, GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (h == INVALID_HANDLE_VALUE) return map_error(GetLastError(), FileError::WriteFailed);
  const auto* bytes = static_cast<const unsigned char*>(data);
  size_t done = 0;
  bool ok = true;
  while (ok && done < size) {
    const DWORD chunk = static_cast<DWORD>(size - done > (1u << 30) ? (1u << 30) : size - done);
    DWORD wrote = 0;
    ok = WriteFile(h, bytes + done, chunk, &wrote, nullptr) && wrote == chunk;
    done += wrote;
  }
  ok = ok && FlushFileBuffers(h);
  CloseHandle(h);
  if (!ok || !MoveFileExW(wtmp, wpath, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
    DeleteFileW(wtmp);
    return FileError::WriteFailed;
  }
  return FileError::None;
}

bool file_exists(const char* path) {
  wchar_t wpath[kMaxWidePath];
  return widen(path, wpath) && GetFileAttributesW(wpath) != INVALID_FILE_ATTRIBUTES;
}

int64_t file_size(const char* path) {
  wchar_t wpath[kMaxWidePath];
  WIN32_FILE_ATTRIBUTE_DATA info;
  if (!widen(path, wpath) || !GetFileAttributesExW(wpath, GetFileExInfoStandard, &info)) return -1;
  return (static_cast<int64_t>(info.nFileSizeHigh) << 32) | info.nFileSizeLow;
}

int64_t file_write_time(const char* path) {
  wchar_t wpath[kMaxWidePath];
  WIN32_FILE_ATTRIBUTE_DATA info;
  if (!widen(path, wpath) || !GetFileAttributesExW(wpath, GetFileExInfoStandard, &info)) return -1;
  return (static_cast<int64_t>(info.ftLastWriteTime.dwHighDateTime) << 32) | info.ftLastWriteTime.dwLowDateTime;
}

#else  // POSIX fallback (headless Linux server)

FileError read_file(const char* path, Allocator& allocator, Blob& out) {
  ZoneScoped;
  out.reset();
  std::FILE* f = std::fopen(path, "rb");
  if (f == nullptr) return FileError::NotFound;
  std::fseek(f, 0, SEEK_END);
  const long end = std::ftell(f);
  std::fseek(f, 0, SEEK_SET);
  if (end <= 0) {
    std::fclose(f);
    return end == 0 ? FileError::None : FileError::ReadFailed;
  }
  const size_t total = static_cast<size_t>(end);
  auto* data = static_cast<unsigned char*>(allocator.allocate(total, 16));
  if (data == nullptr) {
    std::fclose(f);
    return FileError::OutOfMemory;
  }
  const bool ok = std::fread(data, 1, total, f) == total;
  std::fclose(f);
  if (!ok) {
    allocator.deallocate(data, total);
    return FileError::ReadFailed;
  }
  out = Blob(data, total, &allocator);
  return FileError::None;
}

FileError write_file(const char* path, const void* data, size_t size) {
  char tmp[1024];
  if (std::snprintf(tmp, sizeof(tmp), "%s.tmp~", path) >= static_cast<int>(sizeof(tmp))) return FileError::InvalidPath;
  std::FILE* f = std::fopen(tmp, "wb");
  if (f == nullptr) return FileError::WriteFailed;
  bool ok = size == 0 || std::fwrite(data, 1, size, f) == size;
  ok = ok && std::fflush(f) == 0 && ::fsync(::fileno(f)) == 0;  // on disk before the rename
  if (std::fclose(f) != 0 || !ok || std::rename(tmp, path) != 0) {
    std::remove(tmp);
    return FileError::WriteFailed;
  }
  return FileError::None;
}

bool file_exists(const char* path) {
  std::FILE* f = std::fopen(path, "rb");
  if (f != nullptr) std::fclose(f);
  return f != nullptr;
}

int64_t file_write_time(const char* path) {
  struct stat st;
  if (::stat(path, &st) != 0) return -1;
  return static_cast<int64_t>(st.st_mtime);
}

int64_t file_size(const char* path) {
  std::FILE* f = std::fopen(path, "rb");
  if (f == nullptr) return -1;
  std::fseek(f, 0, SEEK_END);
  const long end = std::ftell(f);
  std::fclose(f);
  return end;
}

#endif

// ---- Async reader -----------------------------------------------------------------------------

void AsyncReadRequest::wait() const {
  Status s = status_.load(std::memory_order_acquire);
  while (s == Status::Queued) {
    status_.wait(s, std::memory_order_acquire);
    s = status_.load(std::memory_order_acquire);
  }
}

struct AsyncFileReader::State {
  std::mutex mutex;
  std::condition_variable cv;
  AsyncReadRequest** ring = nullptr;
  uint32_t capacity = 0;
  uint32_t head = 0;
  uint32_t count = 0;
  bool stop = false;
  std::thread thread;
};

namespace {
void finish(AsyncReadRequest::Status s, std::atomic<AsyncReadRequest::Status>& status) {
  status.store(s, std::memory_order_release);
  status.notify_all();
}
}  // namespace

AsyncFileReader::~AsyncFileReader() { shutdown(); }

bool AsyncFileReader::init(uint32_t queue_capacity, Allocator& allocator) {
  KILN_ASSERT_MSG(state_ == nullptr, "AsyncFileReader::init called twice");
  alloc_ = &allocator;
  void* mem = allocator.allocate(sizeof(State), alignof(State));
  if (mem == nullptr) return false;
  state_ = new (mem) State();
  state_->capacity = queue_capacity == 0 ? 1 : queue_capacity;
  state_->ring = static_cast<AsyncReadRequest**>(
      allocator.allocate(sizeof(AsyncReadRequest*) * state_->capacity, alignof(AsyncReadRequest*)));
  if (state_->ring == nullptr) return false;

  State* s = state_;
  s->thread = std::thread([s] {
    tracy::SetThreadName("File I/O");
    for (;;) {
      AsyncReadRequest* req = nullptr;
      {
        std::unique_lock lock(s->mutex);
        s->cv.wait(lock, [s] { return s->stop || s->count > 0; });
        if (s->stop) return;
        req = s->ring[s->head];
        s->head = (s->head + 1) % s->capacity;
        --s->count;
      }
      ZoneScopedN("Async read");
      req->error_ = read_file(req->path_, *req->dest_, req->blob_);
      finish(req->error_ == FileError::None ? AsyncReadRequest::Status::Done : AsyncReadRequest::Status::Failed,
             req->status_);
    }
  });
  return true;
}

void AsyncFileReader::shutdown() {
  if (state_ == nullptr) return;
  {
    std::lock_guard lock(state_->mutex);
    state_->stop = true;
  }
  state_->cv.notify_all();
  if (state_->thread.joinable()) state_->thread.join();
  // Cancel everything that never started.
  while (state_->count > 0) {
    AsyncReadRequest* req = state_->ring[state_->head];
    state_->head = (state_->head + 1) % state_->capacity;
    --state_->count;
    finish(AsyncReadRequest::Status::Cancelled, req->status_);
  }
  if (state_->ring != nullptr) alloc_->deallocate(state_->ring, sizeof(AsyncReadRequest*) * state_->capacity);
  state_->~State();
  alloc_->deallocate(state_, sizeof(State));
  state_ = nullptr;
}

bool AsyncFileReader::submit(const char* path, Allocator& destination, AsyncReadRequest& request) {
  KILN_ASSERT(state_ != nullptr);
  if (request.status() == AsyncReadRequest::Status::Queued) return false;
  const size_t len = std::strlen(path);
  if (len >= AsyncReadRequest::kMaxPath) return false;

  std::lock_guard lock(state_->mutex);
  if (state_->stop || state_->count == state_->capacity) return false;
  request.blob_.reset();
  request.error_ = FileError::None;
  request.dest_ = &destination;
  std::memcpy(request.path_, path, len + 1);
  request.status_.store(AsyncReadRequest::Status::Queued, std::memory_order_release);
  state_->ring[(state_->head + state_->count) % state_->capacity] = &request;
  ++state_->count;
  state_->cv.notify_one();
  return true;
}

}  // namespace kiln::core
