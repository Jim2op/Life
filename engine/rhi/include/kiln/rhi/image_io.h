#pragma once

#include <cstdint>

namespace kiln::rhi {

// Writes 8-bit RGBA pixels (row-major, top row first) as a PNG. Paths are UTF-8.
bool write_png(const char* path, const uint8_t* rgba, uint32_t width, uint32_t height);

}  // namespace kiln::rhi
