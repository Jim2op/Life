#pragma once

#include <kiln/core/allocator.h>

#include <atomic>
#include <cstddef>
#include <cstdint>

namespace kiln::core {

enum class FileError : uint8_t { None, NotFound, AccessDenied, ReadFailed, WriteFailed, OutOfMemory, InvalidPath };
const char* file_error_name(FileError e);

// Owned byte buffer allocated from a specific Allocator. Move-only.
class Blob {
 public:
  Blob() = default;
  Blob(unsigned char* data, size_t size, Allocator* allocator) : data_(data), size_(size), alloc_(allocator) {}
  ~Blob() { reset(); }
  Blob(const Blob&) = delete;
  Blob& operator=(const Blob&) = delete;
  Blob(Blob&& o) noexcept : data_(o.data_), size_(o.size_), alloc_(o.alloc_) { o.data_ = nullptr, o.size_ = 0, o.alloc_ = nullptr; }
  Blob& operator=(Blob&& o) noexcept {
    if (this != &o) {
      reset();
      data_ = o.data_, size_ = o.size_, alloc_ = o.alloc_;
      o.data_ = nullptr, o.size_ = 0, o.alloc_ = nullptr;
    }
    return *this;
  }

  void reset() {
    if (data_ != nullptr && alloc_ != nullptr) alloc_->deallocate(data_, size_);
    data_ = nullptr;
    size_ = 0;
    alloc_ = nullptr;
  }

  const unsigned char* data() const { return data_; }
  unsigned char* data() { return data_; }
  size_t size() const { return size_; }
  bool empty() const { return size_ == 0; }

 private:
  unsigned char* data_ = nullptr;
  size_t size_ = 0;
  Allocator* alloc_ = nullptr;
};

// Paths are UTF-8. Reads the whole file into memory from `allocator`.
FileError read_file(const char* path, Allocator& allocator, Blob& out);

// Writes atomically: writes "<path>.tmp~", flushes, then renames over `path`. A crash mid-write
// leaves the old file intact (important for save files).
FileError write_file(const char* path, const void* data, size_t size);

bool file_exists(const char* path);
int64_t file_size(const char* path);  // -1 if missing
// Last-write time in platform ticks (only meaningful compared with itself); -1 if missing.
int64_t file_write_time(const char* path);

// A caller-owned read request. Keep it alive until is_done(); it may be reused afterwards.
class AsyncReadRequest {
 public:
  static constexpr size_t kMaxPath = 512;
  enum class Status : uint8_t { Idle, Queued, Done, Failed, Cancelled };

  Status status() const { return status_.load(std::memory_order_acquire); }
  bool is_done() const { return status() != Status::Queued; }
  void wait() const;
  FileError error() const { return error_; }
  const Blob& blob() const { return blob_; }
  Blob& blob() { return blob_; }

 private:
  friend class AsyncFileReader;
  std::atomic<Status> status_{Status::Idle};
  FileError error_ = FileError::None;
  Blob blob_;
  Allocator* dest_ = nullptr;
  char path_[kMaxPath] = {};
};

// One background I/O thread draining a bounded FIFO of read requests. The asset streaming manager
// (M3) builds priorities on top of this. submit() never allocates.
class AsyncFileReader {
 public:
  AsyncFileReader() = default;
  ~AsyncFileReader();
  AsyncFileReader(const AsyncFileReader&) = delete;
  AsyncFileReader& operator=(const AsyncFileReader&) = delete;

  bool init(uint32_t queue_capacity, Allocator& allocator = default_allocator());
  // Finishes the request being read, cancels the rest, and stops the thread.
  void shutdown();

  // False if the queue is full, the path is too long, or `request` is already queued.
  bool submit(const char* path, Allocator& destination, AsyncReadRequest& request);

 private:
  struct State;
  State* state_ = nullptr;
  Allocator* alloc_ = nullptr;
};

}  // namespace kiln::core
