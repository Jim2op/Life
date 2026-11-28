#pragma once

#include <kiln/core/array.h>

#include <cstdint>

namespace kiln::rhi {

// Writes 8-bit RGBA pixels (row-major, top row first) as a PNG. Paths are UTF-8.
bool write_png(const char* path, const uint8_t* rgba, uint32_t width, uint32_t height);

// Reads a PNG as 8-bit RGBA (top row first).
bool read_png(const char* path, core::Array<uint8_t>& rgba, uint32_t& width, uint32_t& height);

// Golden-image comparison: mean absolute difference per channel (0..255) and the share of pixels
// where any channel differs by more than `pixel_threshold`. False if the sizes differ.
struct ImageDiff {
  double mean_abs = 0.0;
  double over_fraction = 0.0;
};
bool compare_rgba(const uint8_t* a, const uint8_t* b, uint32_t width, uint32_t height, int pixel_threshold, ImageDiff& out);

}  // namespace kiln::rhi
