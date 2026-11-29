#pragma once

// Image-based lighting (sub-plan 01 M9). Client-only.
//
// An HDRI (equirectangular Radiance .hdr) becomes:
//   - irradiance as 9 spherical-harmonic coefficients (diffuse light from every direction),
//   - a small pre-filtered specular map: one RGBA16F equirect image whose mip level L holds the
//     environment blurred for roughness L / (levels - 1) (Phong-lobe approximation of GGX), sampled
//     with one texture read per pixel. Cheap on every GPU tier and on mobile.
// Prefiltering runs on the CPU at load (tens of ms in release). Cooking it ahead is later work.

#include <kiln/core/array.h>
#include <kiln/math/math.h>
#include <kiln/rhi/bindless.h>
#include <kiln/rhi/image.h>

#include <cstdint>

namespace kiln::render {

// Radiance RGBE .hdr (new-style RLE and flat scanlines). RGB floats, top row first. No library.
bool load_radiance_hdr(const char* path, core::Array<float>& rgb, uint32_t& width, uint32_t& height);

struct EnvironmentData {
  float sh[9][3] = {};             // irradiance SH (already convolved with the cosine lobe, divided by pi)
  uint32_t width = 0, height = 0;  // level 0
  uint32_t levels = 0;
  core::Array<uint16_t> texels;    // RGBA16F, all levels back to back
  core::Array<size_t> level_offset, level_size;  // in bytes into texels
  math::Vec3 sun_direction{0, 1, 0};  // brightest direction (towards the light), for the shadow light
  math::Vec3 sun_radiance{0, 0, 0};   // its average radiance (the shader's key light)
};

// `max_width`: level-0 width (power of two, height = width / 2). `levels`: specular roughness levels.
// `key_azimuth` (radians, optional): rotates the environment about the vertical axis so its
// brightest light comes from that horizontal direction (0 = +Z, the side the character faces).
bool prefilter_environment(const float* rgb, uint32_t width, uint32_t height, uint32_t max_width, uint32_t levels,
                           EnvironmentData& out, const float* key_azimuth = nullptr);

// Evaluates the irradiance SH in direction n (unit), for tests and CPU lighting.
math::Vec3 sh_irradiance(const EnvironmentData& env, math::Vec3 n);

struct Environment {
  rhi::Image specular;
  rhi::BindlessIndex index = rhi::kInvalidBindless;
  uint32_t levels = 0;
  float sh[9][3] = {};
  math::Vec3 sun_direction{0, 1, 0};
  math::Vec3 sun_radiance{0, 0, 0};
};
bool upload_environment(rhi::Device& device, rhi::BindlessHeap& bindless, const EnvironmentData& data, Environment& out);
void destroy_environment(rhi::Device& device, rhi::BindlessHeap& bindless, Environment& env);

}  // namespace kiln::render
