#pragma once

// Encode/decode helpers shared by the cooker (encode) and the runtime (decode).

#include <kiln/math/math.h>

#include <cstdint>

namespace kiln::asset {

uint16_t float_to_half(float f);
float half_to_float(uint16_t h);

// Octahedral unit-vector encoding into two snorm16 values (error < 0.01 degrees).
void encode_octahedral(math::Vec3 n, int16_t out[2]);
math::Vec3 decode_octahedral(const int16_t in[2]);

inline int16_t to_snorm16(float v) {
  const float c = v < -1.0f ? -1.0f : (v > 1.0f ? 1.0f : v);
  return static_cast<int16_t>(c >= 0 ? c * 32767.0f + 0.5f : c * 32767.0f - 0.5f);
}
inline float from_snorm16(int16_t v) {
  const float f = static_cast<float>(v) / 32767.0f;
  return f < -1.0f ? -1.0f : f;
}
inline uint16_t to_unorm16(float v) {
  const float c = v < 0.0f ? 0.0f : (v > 1.0f ? 1.0f : v);
  return static_cast<uint16_t>(c * 65535.0f + 0.5f);
}
inline float from_unorm16(uint16_t v) { return static_cast<float>(v) / 65535.0f; }

}  // namespace kiln::asset
