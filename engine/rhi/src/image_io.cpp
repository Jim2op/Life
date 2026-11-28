#include <kiln/core/allocator.h>
#include <kiln/core/file.h>
#include <kiln/core/log.h>
#include <kiln/rhi/image_io.h>

#include <stb_image.h>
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

bool read_png(const char* path, core::Array<uint8_t>& rgba, uint32_t& width, uint32_t& height) {
  core::Blob blob;
  if (core::read_file(path, core::default_allocator(), blob) != core::FileError::None) {
    KILN_LOG_ERROR("rhi", "cannot read PNG %s", path);
    return false;
  }
  int w = 0, h = 0, comp = 0;
  stbi_uc* px = stbi_load_from_memory(blob.data(), static_cast<int>(blob.size()), &w, &h, &comp, 4);
  if (px == nullptr) {
    KILN_LOG_ERROR("rhi", "not a PNG: %s", path);
    return false;
  }
  width = static_cast<uint32_t>(w);
  height = static_cast<uint32_t>(h);
  rgba.resize(size_t{width} * height * 4);
  std::memcpy(rgba.data(), px, rgba.size());
  stbi_image_free(px);
  return true;
}

bool compare_rgba(const uint8_t* a, const uint8_t* b, uint32_t width, uint32_t height, int pixel_threshold, ImageDiff& out) {
  const size_t pixels = size_t{width} * height;
  if (pixels == 0) return false;
  uint64_t sum = 0, over = 0;
  for (size_t i = 0; i < pixels; ++i) {
    int worst = 0;
    for (int c = 0; c < 3; ++c) {  // alpha is always 255 in screenshots
      const int d = a[i * 4 + c] > b[i * 4 + c] ? a[i * 4 + c] - b[i * 4 + c] : b[i * 4 + c] - a[i * 4 + c];
      sum += static_cast<uint64_t>(d);
      worst = d > worst ? d : worst;
    }
    if (worst > pixel_threshold) ++over;
  }
  out.mean_abs = static_cast<double>(sum) / static_cast<double>(pixels * 3);
  out.over_fraction = static_cast<double>(over) / static_cast<double>(pixels);
  return true;
}

}  // namespace kiln::rhi
