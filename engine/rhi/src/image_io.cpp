#include <kiln/core/allocator.h>
#include <kiln/core/file.h>
#include <kiln/core/log.h>
#include <kiln/rhi/image_io.h>

#include <stb_image_write.h>

#include <cstring>

namespace kiln::rhi {

namespace {
struct PngBuffer {
  kiln::core::Allocator* alloc;
  unsigned char* data = nullptr;
  size_t size = 0;
  size_t capacity = 0;
  bool failed = false;
};

void append(void* context, void* bytes, int count) {
  auto* buf = static_cast<PngBuffer*>(context);
  const size_t n = static_cast<size_t>(count);
  if (buf->failed) return;
  if (buf->size + n > buf->capacity) {
    size_t cap = buf->capacity == 0 ? 1 << 16 : buf->capacity * 2;
    while (cap < buf->size + n) cap *= 2;
    auto* grown = static_cast<unsigned char*>(buf->alloc->allocate(cap, 16));
    if (grown == nullptr) {
      buf->failed = true;
      return;
    }
    if (buf->data != nullptr) {
      std::memcpy(grown, buf->data, buf->size);
      buf->alloc->deallocate(buf->data, buf->capacity);
    }
    buf->data = grown;
    buf->capacity = cap;
  }
  std::memcpy(buf->data + buf->size, bytes, n);
  buf->size += n;
}
}  // namespace

bool write_png(const char* path, const uint8_t* rgba, uint32_t width, uint32_t height) {
  PngBuffer buf{&kiln::core::default_allocator()};
  const int ok = stbi_write_png_to_func(&append, &buf, static_cast<int>(width), static_cast<int>(height), 4, rgba,
                                        static_cast<int>(width * 4));
  bool result = ok != 0 && !buf.failed;
  if (result) result = kiln::core::write_file(path, buf.data, buf.size) == kiln::core::FileError::None;
  if (buf.data != nullptr) buf.alloc->deallocate(buf.data, buf.capacity);
  if (!result) KILN_LOG_ERROR("rhi", "failed to write PNG %s", path);
  return result;
}

}  // namespace kiln::rhi
