#include <kiln/core/log.h>
#include <kiln/render/skinning.h>

#include <tracy/Tracy.hpp>

#include <cstdio>
#include <cstring>

namespace kiln::render {

namespace {

constexpr VkBufferUsageFlags kStorage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT;

struct SkinPush {
  uint64_t rest, skin, joints, out_vertices, morph_ranges, morph_entries, morph_weights;
  uint32_t vertex_count, mode;
};
static_assert(sizeof(SkinPush) == 64);

// GPU-only buffer filled once through a staging copy (load time).
bool upload_gpu_buffer(rhi::Device& device, const void* data, size_t size, VkBufferUsageFlags usage, rhi::Buffer& out) {
  if (!rhi::create_buffer(device, size, usage | VK_BUFFER_USAGE_TRANSFER_DST_BIT, rhi::MemoryUsage::GpuOnly, out)) return false;
  rhi::Buffer staging;
  if (!rhi::create_buffer(device, size, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, rhi::MemoryUsage::Upload, staging)) return false;
  std::memcpy(staging.mapped, data, size);
  rhi::flush_buffer(device, staging);
  const bool ok = device.immediate([&](VkCommandBuffer cmd) {
    const VkBufferCopy copy{0, 0, size};
    vkCmdCopyBuffer(cmd, staging.buffer, out.buffer, 1, &copy);
  });
  rhi::destroy_buffer(device, staging);
  return ok;
}

}  // namespace

bool GpuSkinner::init(rhi::Device& device, VkPipelineLayout layout, const char* shader_dir, VkPipelineCache cache) {
  device_ = &device;
  layout_ = layout;
  char path[600];
  std::snprintf(path, sizeof(path), "%s/skin.cs.spv", shader_dir);
  core::Array<uint32_t> code;
  if (!rhi::load_spirv(path, code)) return false;
  pipeline_ = rhi::create_compute_pipeline(device, layout, rhi::shader_bytes(code), cache, "skin + morph");
  return pipeline_ != VK_NULL_HANDLE;
}

void GpuSkinner::shutdown() {
  if (device_) rhi::destroy_pipeline(*device_, pipeline_);
  device_ = nullptr;
}

bool GpuSkinner::create(const SkinMeshDesc& d, SkinnedMesh& m) {
  if (create_impl(d, m)) return true;
  destroy(m);  // free whatever was created before the failure
  return false;
}

bool GpuSkinner::create_impl(const SkinMeshDesc& d, SkinnedMesh& m) {
  ZoneScopedN("GpuSkinner::create");
  if (!device_ || !d.rest || !d.skin || d.vertex_count == 0 || d.joint_count == 0 || d.joint_count > 256) return false;
  rhi::Device& dev = *device_;
  m.vertex_count = d.vertex_count;
  m.joint_count = d.joint_count;
  m.target_count = 0;
  const size_t vbytes = size_t{d.vertex_count} * sizeof(GpuVertex);
  if (!rhi::create_buffer(dev, vbytes, kStorage, rhi::MemoryUsage::Upload, m.rest)) return false;
  set_rest(m, d.rest);
  static_assert(sizeof(asset::PackedSkin) == 8);
  if (!upload_gpu_buffer(dev, d.skin, size_t{d.vertex_count} * 8, kStorage, m.skin)) return false;
  // TRANSFER_SRC: tests and debug tools read the skinned result back.
  if (!rhi::create_buffer(dev, vbytes, kStorage | VK_BUFFER_USAGE_TRANSFER_SRC_BIT, rhi::MemoryUsage::GpuOnly, m.out))
    return false;
  for (uint32_t f = 0; f < SkinnedMesh::kFrames; ++f)
    if (!rhi::create_buffer(dev, size_t{d.joint_count} * 48, kStorage, rhi::MemoryUsage::Upload, m.joints[f])) return false;

  if (d.targets && d.deltas && d.target_count > 0) {
    // Vertex-major: count per vertex, prefix sums, then fill (targets in order: deterministic).
    core::Array<uint32_t> ranges;  // (first, count) per vertex
    ranges.resize(size_t{d.vertex_count} * 2);
    for (uint32_t& r : ranges) r = 0;
    uint32_t total = 0;
    for (uint32_t t = 0; t < d.target_count; ++t)
      for (uint32_t k = 0; k < d.targets[t].delta_count; ++k) {
        const uint32_t v = d.deltas[d.targets[t].first_delta + k].vertex;
        if (v < d.vertex_count) {
          ++ranges[v * 2 + 1];
          ++total;
        }
      }
    uint32_t run = 0;
    for (uint32_t v = 0; v < d.vertex_count; ++v) {
      ranges[v * 2] = run;
      run += ranges[v * 2 + 1];
      ranges[v * 2 + 1] = 0;  // reused as the fill cursor
    }
    core::Array<uint32_t> entries;
    entries.resize(size_t{total} * 4);
    for (uint32_t t = 0; t < d.target_count; ++t)
      for (uint32_t k = 0; k < d.targets[t].delta_count; ++k) {
        const asset::MorphDelta& md = d.deltas[d.targets[t].first_delta + k];
        if (md.vertex >= d.vertex_count) continue;
        const uint32_t slot = ranges[md.vertex * 2] + ranges[md.vertex * 2 + 1]++;
        auto u16 = [](int16_t x) { return static_cast<uint32_t>(static_cast<uint16_t>(x)); };
        entries[slot * 4 + 0] = t;
        entries[slot * 4 + 1] = u16(md.dpos[0]) | (u16(md.dpos[1]) << 16);
        entries[slot * 4 + 2] = u16(md.dpos[2]) | (u16(md.dnrm[0]) << 16);
        entries[slot * 4 + 3] = u16(md.dnrm[1]) | (u16(md.dnrm[2]) << 16);
      }
    if (total > 0) {
      if (!upload_gpu_buffer(dev, ranges.data(), ranges.size() * 4, kStorage, m.morph_ranges) ||
          !upload_gpu_buffer(dev, entries.data(), entries.size() * 4, kStorage, m.morph_entries))
        return false;
      m.target_count = d.target_count;
      m.morph_scales.resize(size_t{d.target_count} * 2);
      for (uint32_t t = 0; t < d.target_count; ++t) {
        m.morph_scales[t * 2] = d.targets[t].position_scale;
        m.morph_scales[t * 2 + 1] = d.targets[t].normal_scale;
      }
      for (uint32_t f = 0; f < SkinnedMesh::kFrames; ++f) {
        if (!rhi::create_buffer(dev, size_t{d.target_count} * 8, kStorage, rhi::MemoryUsage::Upload, m.morph_weights[f]))
          return false;
        std::memset(m.morph_weights[f].mapped, 0, size_t{d.target_count} * 8);
        rhi::flush_buffer(dev, m.morph_weights[f]);
      }
    }
  }
  return true;
}

void GpuSkinner::destroy(SkinnedMesh& m) {
  if (!device_) return;
  rhi::Device& dev = *device_;
  rhi::destroy_buffer(dev, m.rest);
  rhi::destroy_buffer(dev, m.skin);
  rhi::destroy_buffer(dev, m.morph_ranges);
  rhi::destroy_buffer(dev, m.morph_entries);
  rhi::destroy_buffer(dev, m.out);
  for (uint32_t f = 0; f < SkinnedMesh::kFrames; ++f) {
    rhi::destroy_buffer(dev, m.joints[f]);
    rhi::destroy_buffer(dev, m.morph_weights[f]);
  }
  m.morph_scales.clear();
  m.vertex_count = m.joint_count = m.target_count = 0;
}

void GpuSkinner::set_rest(SkinnedMesh& m, const GpuVertex* rest) {
  std::memcpy(m.rest.mapped, rest, size_t{m.vertex_count} * sizeof(GpuVertex));
  rhi::flush_buffer(*device_, m.rest);
}

void GpuSkinner::set_pose_linear(SkinnedMesh& m, uint32_t frame, const math::Mat4* mats) {
  float* dst = static_cast<float*>(m.joints[frame].mapped);
  for (uint32_t j = 0; j < m.joint_count; ++j) {
    // Column-major Mat4 -> 3 rows (x, y, z) of float4.
    const math::Mat4& a = mats[j];
    for (int r = 0; r < 3; ++r) {
      dst[j * 12 + r * 4 + 0] = a.cols[0][r];
      dst[j * 12 + r * 4 + 1] = a.cols[1][r];
      dst[j * 12 + r * 4 + 2] = a.cols[2][r];
      dst[j * 12 + r * 4 + 3] = a.cols[3][r];
    }
  }
  rhi::flush_buffer(*device_, m.joints[frame]);
}

void GpuSkinner::set_pose_dual_quat(SkinnedMesh& m, uint32_t frame, const float* real_dual) {
  std::memcpy(m.joints[frame].mapped, real_dual, size_t{m.joint_count} * 32);
  rhi::flush_buffer(*device_, m.joints[frame]);
}

void GpuSkinner::set_morph_weights(SkinnedMesh& m, uint32_t frame, const float* w) {
  if (m.target_count == 0) return;
  float* dst = static_cast<float*>(m.morph_weights[frame].mapped);
  for (uint32_t t = 0; t < m.target_count; ++t) {
    dst[t * 2] = w[t] * m.morph_scales[t * 2];
    dst[t * 2 + 1] = w[t] * m.morph_scales[t * 2 + 1];
  }
  rhi::flush_buffer(*device_, m.morph_weights[frame]);
}

void GpuSkinner::record(VkCommandBuffer cmd, const SkinnedMesh& m, uint32_t frame, SkinMode mode, bool morphs) const {
  ZoneScopedN("GpuSkinner::record");
  SkinPush push{};
  push.rest = m.rest.address;
  push.skin = m.skin.address;
  push.joints = m.joints[frame].address;
  push.out_vertices = m.out.address;
  if (morphs && m.target_count > 0) {
    push.morph_ranges = m.morph_ranges.address;
    push.morph_entries = m.morph_entries.address;
    push.morph_weights = m.morph_weights[frame].address;
  }
  push.vertex_count = m.vertex_count;
  push.mode = static_cast<uint32_t>(mode);
  // Write-after-read: the previous frame's draws may still read `out` in their vertex shaders.
  VkMemoryBarrier2 before{VK_STRUCTURE_TYPE_MEMORY_BARRIER_2};
  before.srcStageMask = VK_PIPELINE_STAGE_2_VERTEX_SHADER_BIT;
  before.srcAccessMask = 0;
  before.dstStageMask = VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT;
  before.dstAccessMask = 0;
  VkDependencyInfo dep0{VK_STRUCTURE_TYPE_DEPENDENCY_INFO};
  dep0.memoryBarrierCount = 1;
  dep0.pMemoryBarriers = &before;
  vkCmdPipelineBarrier2(cmd, &dep0);
  vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, pipeline_);
  vkCmdPushConstants(cmd, layout_, VK_SHADER_STAGE_ALL, 0, sizeof(push), &push);
  vkCmdDispatch(cmd, (m.vertex_count + 63) / 64, 1, 1);
  // The mesh pass reads the output through its device address in the vertex shader; a later
  // dispatch (next frame) overwrites it, so order both ways.
  VkMemoryBarrier2 b{VK_STRUCTURE_TYPE_MEMORY_BARRIER_2};
  b.srcStageMask = VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT;
  b.srcAccessMask = VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT;
  b.dstStageMask = VK_PIPELINE_STAGE_2_VERTEX_SHADER_BIT | VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT;
  b.dstAccessMask = VK_ACCESS_2_SHADER_STORAGE_READ_BIT;
  VkDependencyInfo dep{VK_STRUCTURE_TYPE_DEPENDENCY_INFO};
  dep.memoryBarrierCount = 1;
  dep.pMemoryBarriers = &b;
  vkCmdPipelineBarrier2(cmd, &dep);
}

}  // namespace kiln::render
