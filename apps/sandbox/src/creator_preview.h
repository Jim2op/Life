#pragma once

// Creator preview (sandbox `--scene creator`): the real character pipeline on screen.
// DNA -> shape solver + body builder (CPU, on DNA change) -> skeleton fitter -> GPU skinning every
// frame with a gentle idle motion -> the mesh pass. Loads the cooked body and rig from the cooked
// MakeHuman folder and the slider catalogues from data/specs.
//
// This is a development view of the character runtime, not the creator app (M12): no UI, keys
// only (R = new random character).

#include <kiln/asset/views.h>
#include <kiln/character/body.h>
#include <kiln/character/fit.h>
#include <kiln/core/file.h>
#include <kiln/render/skinning.h>
#include <kiln/rhi/buffer.h>

#include <cstdint>

namespace kiln::sandbox {

class CreatorPreview {
 public:
  bool init(rhi::Device& device, VkPipelineLayout layout, const char* shader_dir, VkPipelineCache cache,
            const char* cooked_dir, const char* specs_dir);
  void shutdown();

  // Rebuilds the body from DNA (CPU, a few ms) and uploads it as the new rest pose.
  bool set_dna(const character::CharacterDNA& dna);
  // A random, plausible character from `seed` (deterministic).
  void randomize(uint64_t seed);
  const character::CharacterDNA& dna() const { return dna_; }

  // Poses the skeleton for time `t` (seconds) and writes frame slot `frame`'s joints.
  void update(float t, uint32_t frame);
  // Records the skinning compute pass (outside any rendering scope).
  void record(VkCommandBuffer cmd, uint32_t frame) const;

  VkDeviceAddress vertices() const { return skinned_.out.address; }
  VkBuffer index_buffer() const { return indices_.buffer; }
  uint32_t index_count() const { return index_count_; }
  float floor_offset() const { return floor_offset_; }  // lifts the feet onto y = 0
  float height() const { return height_; }

 private:
  rhi::Device* device_ = nullptr;
  core::Blob mesh_blob_, rig_blob_;
  asset::MeshView mesh_;
  asset::RigView rig_;
  character::SliderCatalogue catalogue_;
  character::ShapeModel model_;
  character::BodyBuilder body_;
  character::SkeletonFitter fitter_;
  core::Array<uint64_t> morph_ids_;
  core::Array<uint32_t> weld_;  // vertex -> canonical vertex (seam copies), for smooth normals
  character::CharacterDNA dna_;
  anim::Skeleton skeleton_;
  core::Array<math::Vec3> positions_;
  core::Array<float> weights_;
  core::Array<render::GpuVertex> rest_;
  core::Array<math::Transform> local_, model_pose_;
  core::Array<math::Mat4> matrices_;
  core::Array<float> dual_quats_;
  render::GpuSkinner skinner_;
  render::SkinnedMesh skinned_;
  rhi::Buffer indices_;
  uint32_t index_count_ = 0;
  float floor_offset_ = 0, height_ = 0;
  int32_t neck_ = -1, spine_ = -1, upperarm_l_ = -1, upperarm_r_ = -1, head_ = -1;
};

}  // namespace kiln::sandbox
