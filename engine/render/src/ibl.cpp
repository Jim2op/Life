#include <kiln/core/file.h>
#include <kiln/core/log.h>
#include <kiln/render/ibl.h>
#include <kiln/rhi/uploader.h>

#include <tracy/Tracy.hpp>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>

namespace kiln::render {

using math::Vec3;

namespace {

constexpr float kPi = 3.14159265358979f;

uint16_t to_half(float f) {
  uint32_t x;
  std::memcpy(&x, &f, 4);
  const uint32_t sign = (x >> 16) & 0x8000u;
  int32_t exp = static_cast<int32_t>((x >> 23) & 0xFF) - 127 + 15;
  uint32_t mant = x & 0x7FFFFFu;
  if (exp <= 0) return static_cast<uint16_t>(sign);           // flush tiny values to zero
  if (exp >= 31) return static_cast<uint16_t>(sign | 0x7BFFu);  // clamp to the largest finite half
  mant += 0x1000u;                                           // round to nearest
  if (mant & 0x800000u) {
    mant = 0;
    if (++exp >= 31) return static_cast<uint16_t>(sign | 0x7BFFu);
  }
  return static_cast<uint16_t>(sign | (static_cast<uint32_t>(exp) << 10) | (mant >> 13));
}

// Equirect convention (matches shaders/lit.ps.hlsl): u = atan2(x, -z) / 2pi + 0.5, v = acos(y) / pi.
Vec3 direction(float u, float v) {
  const float phi = (u - 0.5f) * 2.0f * kPi, theta = v * kPi;
  return Vec3{std::sin(theta) * std::sin(phi), std::cos(theta), -std::sin(theta) * std::cos(phi)};
}

// Box-downsamples rgb (w x h) to (dw x dh).
void downsample(const float* src, uint32_t w, uint32_t h, uint32_t dw, uint32_t dh, core::Array<float>& out) {
  out.resize(size_t{dw} * dh * 3);
  for (uint32_t y = 0; y < dh; ++y)
    for (uint32_t x = 0; x < dw; ++x) {
      const uint32_t x0 = x * w / dw, x1 = std::max(x0 + 1, (x + 1) * w / dw);
      const uint32_t y0 = y * h / dh, y1 = std::max(y0 + 1, (y + 1) * h / dh);
      float acc[3] = {0, 0, 0};
      for (uint32_t sy = y0; sy < y1; ++sy)
        for (uint32_t sx = x0; sx < x1; ++sx)
          for (int c = 0; c < 3; ++c) acc[c] += src[(size_t{sy} * w + sx) * 3 + c];
      const float n = static_cast<float>((x1 - x0) * (y1 - y0));
      for (int c = 0; c < 3; ++c) out[(size_t{y} * dw + x) * 3 + c] = acc[c] / n;
    }
}

void sh_basis(Vec3 n, float b[9]) {
  b[0] = 0.282095f;
  b[1] = 0.488603f * n.y;
  b[2] = 0.488603f * n.z;
  b[3] = 0.488603f * n.x;
  b[4] = 1.092548f * n.x * n.y;
  b[5] = 1.092548f * n.y * n.z;
  b[6] = 0.315392f * (3.0f * n.z * n.z - 1.0f);
  b[7] = 1.092548f * n.x * n.z;
  b[8] = 0.546274f * (n.x * n.x - n.y * n.y);
}

}  // namespace

bool load_radiance_hdr(const char* path, core::Array<float>& rgb, uint32_t& width, uint32_t& height) {
  ZoneScopedN("load_radiance_hdr");
  core::Blob blob;
  if (core::read_file(path, core::default_allocator(), blob) != core::FileError::None) {
    KILN_LOG_ERROR("ibl", "cannot read %s", path);
    return false;
  }
  const uint8_t* p = blob.data();
  const uint8_t* end = p + blob.size();
  // Header: lines until an empty one, then "-Y <h> +X <w>".
  auto line = [&](char* buf, size_t cap) {
    size_t n = 0;
    while (p < end && *p != '\n') {
      if (n + 1 < cap) buf[n++] = static_cast<char>(*p);
      ++p;
    }
    if (p < end) ++p;
    buf[n] = '\0';
    return n;
  };
  char buf[256];
  line(buf, sizeof buf);
  if (std::strncmp(buf, "#?", 2) != 0) {
    KILN_LOG_ERROR("ibl", "%s: not a Radiance file", path);
    return false;
  }
  while (p < end && line(buf, sizeof buf) > 0) {
    if (std::strncmp(buf, "FORMAT=", 7) == 0 && std::strcmp(buf + 7, "32-bit_rle_rgbe") != 0) {
      KILN_LOG_ERROR("ibl", "%s: unsupported format %s", path, buf + 7);
      return false;
    }
  }
  line(buf, sizeof buf);
  // "-Y <height> +X <width>" (the standard top-down, left-to-right orientation).
  long h = 0, w = 0;
  {
    char* q = nullptr;
    if (std::strncmp(buf, "-Y ", 3) == 0) {
      h = std::strtol(buf + 3, &q, 10);
      if (q && std::strncmp(q, " +X ", 4) == 0) w = std::strtol(q + 4, nullptr, 10);
    }
  }
  if (w <= 0 || h <= 0 || w > 32768 || h > 32768) {
    KILN_LOG_ERROR("ibl", "%s: unsupported orientation or size '%s'", path, buf);
    return false;
  }
  width = static_cast<uint32_t>(w);
  height = static_cast<uint32_t>(h);
  rgb.resize(size_t{width} * height * 3);
  core::Array<uint8_t> scan;
  scan.resize(size_t{width} * 4);
  for (uint32_t y = 0; y < height; ++y) {
    if (end - p < 4) return false;
    if (p[0] == 2 && p[1] == 2 && ((p[2] << 8) | p[3]) == static_cast<int>(width) && width >= 8 && width < 32768) {
      p += 4;  // new-style RLE: four planar channels
      for (int c = 0; c < 4; ++c)
        for (uint32_t x = 0; x < width;) {
          if (p >= end) return false;
          uint32_t count = *p++;
          if (count > 128) {
            count -= 128;
            if (p >= end || x + count > width) return false;
            const uint8_t v = *p++;
            for (uint32_t k = 0; k < count; ++k) scan[(x++) * 4 + static_cast<uint32_t>(c)] = v;
          } else {
            if (count == 0 || x + count > width || end - p < static_cast<ptrdiff_t>(count)) return false;
            for (uint32_t k = 0; k < count; ++k) scan[(x++) * 4 + static_cast<uint32_t>(c)] = *p++;
          }
        }
    } else {  // flat scanline
      if (end - p < static_cast<ptrdiff_t>(width) * 4) return false;
      std::memcpy(scan.data(), p, size_t{width} * 4);
      p += size_t{width} * 4;
    }
    for (uint32_t x = 0; x < width; ++x) {
      const uint8_t* e = &scan[x * 4];
      const float f = e[3] ? std::ldexp(1.0f, static_cast<int>(e[3]) - 136) : 0.0f;
      for (int c = 0; c < 3; ++c) rgb[(size_t{y} * width + x) * 3 + static_cast<size_t>(c)] = static_cast<float>(e[c]) * f;
    }
  }
  return true;
}

bool prefilter_environment(const float* rgb_in, uint32_t width, uint32_t height, uint32_t max_width, uint32_t levels,
                           EnvironmentData& out, const float* key_azimuth) {
  ZoneScopedN("prefilter_environment");
  if (!rgb_in || width < 8 || height < 4 || levels == 0) return false;
  // Optional rotation about +Y: find the brightest direction, then shift the image's columns so its
  // azimuth becomes `key_azimuth` (an equirect column shift is an exact yaw rotation).
  core::Array<float> rotated;
  const float* rgb = rgb_in;
  if (key_azimuth) {
    core::Array<float> small;
    downsample(rgb_in, width, height, 128, 64, small);
    float best = -1.0f;
    uint32_t bx = 0;
    for (uint32_t i = 0; i < 128u * 64u; ++i) {
      const float lum = 0.2126f * small[i * 3] + 0.7152f * small[i * 3 + 1] + 0.0722f * small[i * 3 + 2];
      if (lum > best) {
        best = lum;
        bx = i % 128u;
      }
    }
    // Column u has azimuth phi = (u - 0.5) * 2pi (atan2(x, -z)); our target is measured from +Z,
    // i.e. phi = azimuth + pi (wrapped).
    const float u_now = (static_cast<float>(bx) + 0.5f) / 128.0f;
    float u_target = (*key_azimuth + kPi) / (2.0f * kPi) + 0.5f;
    u_target -= std::floor(u_target);
    const int shift = static_cast<int>(std::lround((u_target - u_now) * static_cast<float>(width)));
    rotated.resize(size_t{width} * height * 3);
    for (uint32_t y = 0; y < height; ++y)
      for (uint32_t x = 0; x < width; ++x) {
        const uint32_t dx = static_cast<uint32_t>((static_cast<int>(x) + shift % static_cast<int>(width) + static_cast<int>(width)) %
                                                  static_cast<int>(width));
        for (int c = 0; c < 3; ++c)
          rotated[(size_t{y} * width + dx) * 3 + static_cast<size_t>(c)] = rgb_in[(size_t{y} * width + x) * 3 + static_cast<size_t>(c)];
      }
    rgb = rotated.data();
  }
  // Irradiance SH from a 128x64 copy (solid-angle weighted), and the brightest direction.
  {
    core::Array<float> small;
    downsample(rgb, width, height, 128, 64, small);
    float sh[9][3] = {};
    float best = -1.0f;
    for (uint32_t y = 0; y < 64; ++y) {
      const float v = (static_cast<float>(y) + 0.5f) / 64.0f;
      const float dw = (2.0f * kPi / 128.0f) * (kPi / 64.0f) * std::sin(v * kPi);
      for (uint32_t x = 0; x < 128; ++x) {
        const Vec3 d = direction((static_cast<float>(x) + 0.5f) / 128.0f, v);
        float b[9];
        sh_basis(d, b);
        const float* c = &small[(size_t{y} * 128 + x) * 3];
        for (int k = 0; k < 9; ++k)
          for (int ch = 0; ch < 3; ++ch) sh[k][ch] += c[ch] * b[k] * dw;
        const float lum = 0.2126f * c[0] + 0.7152f * c[1] + 0.0722f * c[2];
        if (lum > best) {
          best = lum;
          out.sun_direction = d;
          out.sun_radiance = Vec3{c[0], c[1], c[2]};
        }
      }
    }
    // Convolve with the clamped cosine (Ramamoorthi & Hanrahan) and divide by pi: lambert irradiance / pi.
    const float band[9] = {kPi, 2.0944f, 2.0944f, 2.0944f, 0.785398f, 0.785398f, 0.785398f, 0.785398f, 0.785398f};
    for (int k = 0; k < 9; ++k)
      for (int ch = 0; ch < 3; ++ch) out.sh[k][ch] = sh[k][ch] * band[k] / kPi;
  }
  // Specular levels: level 0 is the environment itself at max_width; level L is blurred with a
  // Phong lobe matching GGX roughness L / (levels - 1), from a small source copy.
  out.width = max_width;
  out.height = max_width / 2;
  out.levels = levels;
  out.level_offset.clear();
  out.level_size.clear();
  out.texels.clear();
  core::Array<float> src_small;
  constexpr uint32_t kSrcW = 64, kSrcH = 32;
  downsample(rgb, width, height, kSrcW, kSrcH, src_small);
  core::Array<Vec3> src_dir;
  core::Array<float> src_w;
  src_dir.resize(kSrcW * kSrcH);
  src_w.resize(kSrcW * kSrcH);
  for (uint32_t y = 0; y < kSrcH; ++y)
    for (uint32_t x = 0; x < kSrcW; ++x) {
      const float v = (static_cast<float>(y) + 0.5f) / kSrcH;
      src_dir[y * kSrcW + x] = direction((static_cast<float>(x) + 0.5f) / kSrcW, v);
      src_w[y * kSrcW + x] = std::sin(v * kPi);
    }
  core::Array<float> level;
  for (uint32_t l = 0; l < levels; ++l) {
    const uint32_t lw = std::max(8u, max_width >> l), lh = std::max(4u, lw / 2);
    if (l == 0) {
      downsample(rgb, width, height, lw, lh, level);
    } else {
      const float r = static_cast<float>(l) / static_cast<float>(levels - 1);
      const float a = std::max(1e-3f, r * r);
      const float exponent = std::max(1.0f, 2.0f / (a * a) - 2.0f);  // Phong exponent ~ GGX alpha
      level.resize(size_t{lw} * lh * 3);
      for (uint32_t y = 0; y < lh; ++y)
        for (uint32_t x = 0; x < lw; ++x) {
          const Vec3 n = direction((static_cast<float>(x) + 0.5f) / lw, (static_cast<float>(y) + 0.5f) / lh);
          float acc[3] = {0, 0, 0}, wsum = 0;
          for (uint32_t s = 0; s < kSrcW * kSrcH; ++s) {
            const float c = math::dot(n, src_dir[s]);
            if (c <= 0.0f) continue;
            const float w = std::pow(c, exponent) * src_w[s];
            for (int ch = 0; ch < 3; ++ch) acc[ch] += src_small[s * 3 + static_cast<uint32_t>(ch)] * w;
            wsum += w;
          }
          for (int ch = 0; ch < 3; ++ch) level[(size_t{y} * lw + x) * 3 + static_cast<size_t>(ch)] = wsum > 0 ? acc[ch] / wsum : 0.0f;
        }
    }
    out.level_offset.push_back(out.texels.size() * 2);
    out.level_size.push_back(size_t{lw} * lh * 8);
    for (size_t i = 0; i < size_t{lw} * lh; ++i) {
      out.texels.push_back(to_half(level[i * 3]));
      out.texels.push_back(to_half(level[i * 3 + 1]));
      out.texels.push_back(to_half(level[i * 3 + 2]));
      out.texels.push_back(to_half(1.0f));
    }
  }
  return true;
}

Vec3 sh_irradiance(const EnvironmentData& env, Vec3 n) {
  float b[9];
  sh_basis(n, b);
  Vec3 r{0, 0, 0};
  for (int k = 0; k < 9; ++k) r += Vec3{env.sh[k][0], env.sh[k][1], env.sh[k][2]} * b[k];
  return Vec3{std::max(0.0f, r.x), std::max(0.0f, r.y), std::max(0.0f, r.z)};
}

bool upload_environment(rhi::Device& device, rhi::BindlessHeap& bindless, const EnvironmentData& d, Environment& out) {
  ZoneScopedN("upload_environment");
  if (!rhi::create_image_2d(device, d.width, d.height, VK_FORMAT_R16G16B16A16_SFLOAT,
                            VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT, out.specular, d.levels))
    return false;
  const void* data[16];
  size_t sizes[16];
  for (uint32_t l = 0; l < d.levels && l < 16; ++l) {
    data[l] = reinterpret_cast<const uint8_t*>(d.texels.data()) + d.level_offset[l];
    sizes[l] = d.level_size[l];
  }
  rhi::Uploader up;
  size_t total = 0;
  for (uint32_t l = 0; l < d.levels; ++l) total += sizes[l] + 16;
  if (!up.init(device, total + (1u << 16)) || !up.upload_image_mips(out.specular, data, sizes) || !up.flush()) return false;
  out.index = bindless.add_sampled_image(out.specular.view);
  out.levels = d.levels;
  std::memcpy(out.sh, d.sh, sizeof(out.sh));
  out.sun_direction = d.sun_direction;
  out.sun_radiance = d.sun_radiance;
  return out.index != rhi::kInvalidBindless;
}

void destroy_environment(rhi::Device& device, rhi::BindlessHeap& bindless, Environment& env) {
  if (env.index != rhi::kInvalidBindless) bindless.remove_sampled_image(env.index);
  env.index = rhi::kInvalidBindless;
  rhi::destroy_image(device, env.specular);
}

}  // namespace kiln::render
