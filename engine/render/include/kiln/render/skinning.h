#pragma once

// GPU morph targets + skinning (sub-plan 01 M5): a compute pass (shaders/skin.cs.hlsl) that writes
// a skinned vertex buffer the mesh pass draws. Client-only (render module).
//
// Per character:
//   - rest vertices: the shaped body (character::BodyBuilder output, rebuilt on the CPU when the
//     DNA changes) -> set_rest()
//   - skin: 4 joints + 4 unorm8 weights per vertex (cooked .kmesh)
//   - optional morph targets (expressions): stored vertex-major, so each GPU thread reads only its
//     own vertex's deltas (no atomics, deterministic); weights per frame -> set_morph_weights()
//   - joints: per frame, linear-blend matrices or dual quaternions -> set_pose_*()
// record() dispatches the pass and adds the barrier that makes the output visible to vertex shaders.
// Upload buffers are per frame in flight, so the CPU can write frame N+1 while the GPU reads frame N.

#include <kiln/asset/format.h>
#include <kiln/core/array.h>
#include <kiln/math/math.h>
#include <kiln/render/gpu_assets.h>
#include <kiln/rhi/buffer.h>
#include <kiln/rhi/pipeline.h>

#include <cstdint>

namespace kiln::render {

enum class SkinMode : uint32_t { Linear = 0, DualQuaternion = 1 };

struct SkinnedMesh {
  static constexpr uint32_t kFrames = 3;  // frames in flight
  rhi::Buffer rest;                       // GpuVertex[] (host-visible: rewritten on DNA change)
  rhi::Buffer skin;                       // uint2 per vertex (GPU only)
  rhi::Buffer morph_ranges, morph_entries;  // vertex-major morph deltas (GPU only), optional
  rhi::Buffer joints[kFrames];            // per-frame joint data (host-visible)
  rhi::Buffer morph_weights[kFrames];     // per-frame float2 per target (host-visible), optional
  rhi::Buffer out;                        // GpuVertex[] skinned (GPU only; vertex shaders read it)
  core::Array<float> morph_scales;        // per target: position_scale, normal_scale (cooked)
  uint32_t vertex_count = 0, joint_count = 0, target_count = 0;
};

struct SkinMeshDesc {
  const GpuVertex* rest = nullptr;          // vertex_count entries
  const asset::PackedSkin* skin = nullptr;  // vertex_count entries
  uint32_t vertex_count = 0;
  uint32_t joint_count = 0;
  // Optional morph targets in cooked (target-major, sparse) form; reorganised vertex-major.
  const asset::MorphTarget* targets = nullptr;
  const asset::MorphDelta* deltas = nullptr;
  uint32_t target_count = 0;
};

class GpuSkinner {
 public:
  // `shader_dir` holds skin.cs.spv. Uses the bindless pipeline layout (push constants only).
  bool init(rhi::Device& device, VkPipelineLayout layout, const char* shader_dir, VkPipelineCache cache = VK_NULL_HANDLE);
  void shutdown();

  bool create(const SkinMeshDesc& desc, SkinnedMesh& out);
  void destroy(SkinnedMesh& mesh);

  // CPU writes (host-visible buffers). `frame` = frame-in-flight index (0..kFrames-1).
  void set_rest(SkinnedMesh& mesh, const GpuVertex* rest);
  void set_pose_linear(SkinnedMesh& mesh, uint32_t frame, const math::Mat4* skinning_matrices);
  // real and dual parts per joint (anim::DualQuat layout: real x,y,z,w then dual x,y,z,w).
  void set_pose_dual_quat(SkinnedMesh& mesh, uint32_t frame, const float* real_dual_pairs);
  void set_morph_weights(SkinnedMesh& mesh, uint32_t frame, const float* weights);  // target_count floats

  // Dispatch + barrier (compute write -> vertex shader read). Morphs apply when `morphs` is true.
  void record(VkCommandBuffer cmd, const SkinnedMesh& mesh, uint32_t frame, SkinMode mode, bool morphs) const;

 private:
  bool create_impl(const SkinMeshDesc& desc, SkinnedMesh& out);
  rhi::Device* device_ = nullptr;
  VkPipelineLayout layout_ = VK_NULL_HANDLE;
  VkPipeline pipeline_ = VK_NULL_HANDLE;
};

}  // namespace kiln::render
