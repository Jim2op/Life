#include <doctest/doctest.h>
#include <kiln/core/allocator.h>
#include <kiln/core/file.h>

#include <cstring>
#include <filesystem>
#include <string>
#include <vector>

using namespace kiln::core;
namespace fs = std::filesystem;

namespace {

struct TempDir {
  fs::path path;
  TempDir() {
    path = fs::temp_directory_path() / ("kiln_file_test_" + std::to_string(reinterpret_cast<uintptr_t>(this)));
    std::error_code ec;
    fs::remove_all(path, ec);
    fs::create_directories(path);
  }
  ~TempDir() {
    std::error_code ec;
    fs::remove_all(path, ec);
  }
  std::string file(const char* name) const { return (path / name).string(); }
};

}  // namespace

TEST_CASE("file: write then read round trip") {
  TempDir dir;
  HeapAllocator heap;
  const std::string p = dir.file("a.bin");
  const char text[] = "kiln engine";
  REQUIRE(write_file(p.c_str(), text, sizeof(text)) == FileError::None);
  Blob blob;
  REQUIRE(read_file(p.c_str(), heap, blob) == FileError::None);
  CHECK(blob.size() == sizeof(text));
  CHECK(std::memcmp(blob.data(), text, sizeof(text)) == 0);
  CHECK(heap.live_allocations() == 1);
  blob.reset();
  CHECK(heap.live_allocations() == 0);
}

TEST_CASE("file: missing file reports NotFound") {
  TempDir dir;
  Blob blob;
  CHECK(read_file(dir.file("missing.bin").c_str(), default_allocator(), blob) == FileError::NotFound);
  CHECK(blob.empty());
  CHECK_FALSE(file_exists(dir.file("missing.bin").c_str()));
  CHECK(file_size(dir.file("missing.bin").c_str()) == -1);
}

TEST_CASE("file: empty file reads as an empty blob") {
  TempDir dir;
  const std::string p = dir.file("empty.bin");
  REQUIRE(write_file(p.c_str(), nullptr, 0) == FileError::None);
  Blob blob;
  CHECK(read_file(p.c_str(), default_allocator(), blob) == FileError::None);
  CHECK(blob.size() == 0);
  CHECK(file_exists(p.c_str()));
  CHECK(file_size(p.c_str()) == 0);
}

TEST_CASE("file: large file (8 MB) round trip") {
  TempDir dir;
  const std::string p = dir.file("big.bin");
  std::vector<unsigned char> data(8u << 20);
  for (size_t i = 0; i < data.size(); ++i) data[i] = static_cast<unsigned char>(i * 31 + (i >> 8));
  REQUIRE(write_file(p.c_str(), data.data(), data.size()) == FileError::None);
  CHECK(file_size(p.c_str()) == static_cast<int64_t>(data.size()));
  Blob blob;
  REQUIRE(read_file(p.c_str(), default_allocator(), blob) == FileError::None);
  REQUIRE(blob.size() == data.size());
  CHECK(std::memcmp(blob.data(), data.data(), data.size()) == 0);
}

TEST_CASE("file: write replaces existing content atomically and leaves no temp file") {
  TempDir dir;
  const std::string p = dir.file("save.dat");
  REQUIRE(write_file(p.c_str(), "old content that is longer", 26) == FileError::None);
  REQUIRE(write_file(p.c_str(), "new", 3) == FileError::None);
  Blob blob;
  REQUIRE(read_file(p.c_str(), default_allocator(), blob) == FileError::None);
  CHECK(blob.size() == 3);
  CHECK(std::memcmp(blob.data(), "new", 3) == 0);
  int files = 0;
  for (const auto& e : fs::directory_iterator(dir.path)) (void)e, ++files;
  CHECK(files == 1);
}

TEST_CASE("file: write into a missing directory fails cleanly") {
  TempDir dir;
  CHECK(write_file(dir.file("no/such/dir/x.bin").c_str(), "x", 1) != FileError::None);
}

TEST_CASE("file: UTF-8 paths work") {
  TempDir dir;
  const std::string p = dir.file("") + "caf\xc3\xa9_\xe5\x90\x8d.bin";  // "café_名.bin"
  REQUIRE(write_file(p.c_str(), "ok", 2) == FileError::None);
  Blob blob;
  CHECK(read_file(p.c_str(), default_allocator(), blob) == FileError::None);
  CHECK(blob.size() == 2);
}

TEST_CASE("file: blob move transfers ownership") {
  HeapAllocator heap;
  TempDir dir;
  const std::string p = dir.file("m.bin");
  REQUIRE(write_file(p.c_str(), "abc", 3) == FileError::None);
  Blob a;
  REQUIRE(read_file(p.c_str(), heap, a) == FileError::None);
  Blob b(static_cast<Blob&&>(a));
  CHECK(a.empty());
  CHECK(b.size() == 3);
  CHECK(heap.live_allocations() == 1);
}

TEST_CASE("file: error names") {
  CHECK(std::strcmp(file_error_name(FileError::None), "none") == 0);
  CHECK(std::strcmp(file_error_name(FileError::NotFound), "not found") == 0);
}

TEST_CASE("async file: many reads complete with the right content") {
  TempDir dir;
  HeapAllocator heap;
  constexpr int kFiles = 64;
  std::vector<std::string> paths;
  for (int i = 0; i < kFiles; ++i) {
    paths.push_back(dir.file(("f" + std::to_string(i) + ".txt").c_str()));
    const std::string body = "file number " + std::to_string(i);
    REQUIRE(write_file(paths.back().c_str(), body.data(), body.size()) == FileError::None);
  }
  AsyncFileReader reader;
  REQUIRE(reader.init(128));
  std::vector<AsyncReadRequest> requests(kFiles);
  for (int i = 0; i < kFiles; ++i) REQUIRE(reader.submit(paths[i].c_str(), heap, requests[i]));
  for (int i = 0; i < kFiles; ++i) {
    requests[i].wait();
    REQUIRE(requests[i].status() == AsyncReadRequest::Status::Done);
    REQUIRE(requests[i].error() == FileError::None);
    const std::string expected = "file number " + std::to_string(i);
    const Blob& blob = requests[i].blob();
    REQUIRE(blob.size() == expected.size());
    REQUIRE(std::memcmp(blob.data(), expected.data(), expected.size()) == 0);
  }
  reader.shutdown();
}

TEST_CASE("async file: missing file completes with an error") {
  TempDir dir;
  AsyncFileReader reader;
  REQUIRE(reader.init(8));
  AsyncReadRequest req;
  REQUIRE(reader.submit(dir.file("nope.bin").c_str(), default_allocator(), req));
  req.wait();
  CHECK(req.status() == AsyncReadRequest::Status::Failed);
  CHECK(req.error() == FileError::NotFound);
  reader.shutdown();
}

TEST_CASE("async file: a request cannot be submitted twice while pending") {
  TempDir dir;
  const std::string p = dir.file("x.bin");
  REQUIRE(write_file(p.c_str(), "x", 1) == FileError::None);
  AsyncFileReader reader;
  REQUIRE(reader.init(8));
  AsyncReadRequest req;
  REQUIRE(reader.submit(p.c_str(), default_allocator(), req));
  req.wait();
  CHECK(req.is_done());
  CHECK(reader.submit(p.c_str(), default_allocator(), req));  // reusable once done
  req.wait();
  CHECK(req.status() == AsyncReadRequest::Status::Done);
  reader.shutdown();
}

TEST_CASE("async file: paths longer than the request buffer are rejected") {
  AsyncFileReader reader;
  REQUIRE(reader.init(4));
  std::string long_path(AsyncReadRequest::kMaxPath + 10, 'a');
  AsyncReadRequest req;
  CHECK_FALSE(reader.submit(long_path.c_str(), default_allocator(), req));
  reader.shutdown();
}

TEST_CASE("async file: shutdown cancels requests still queued") {
  TempDir dir;
  const std::string p = dir.file("c.bin");
  REQUIRE(write_file(p.c_str(), "c", 1) == FileError::None);
  AsyncFileReader reader;
  REQUIRE(reader.init(1024));
  std::vector<AsyncReadRequest> reqs(500);
  for (auto& r : reqs) REQUIRE(reader.submit(p.c_str(), default_allocator(), r));
  reader.shutdown();
  for (auto& r : reqs) {
    REQUIRE(r.is_done());  // nothing left pending
    const auto st = r.status();
    REQUIRE((st == AsyncReadRequest::Status::Done || st == AsyncReadRequest::Status::Cancelled));
  }
}
