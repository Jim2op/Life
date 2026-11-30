#pragma once

// Creator preview (sandbox `--scene creator`): the real character pipeline on screen.
// DNA -> shape solver + body builder (CPU, on DNA change) -> skeleton fitter -> GPU skinning every
// frame with a gentle idle motion -> the mesh pass. Loads the cooked body and rig from the cooked
// MakeHuman folder and the slider catalogues from data/specs.
//
// This is a development view of the character runtime, not the creator app (M12): no UI, keys
// only (R = new random character, O = next outfit).

#include <kiln/asset/views.h>
#include <kiln/character/body.h>
#include <kiln/character/fit.h>
#include <kiln/character/garment.h>
#include <kiln/character/jiggle.h>
#include <kiln/core/file.h>
#include <kiln/render/skinning.h>
#include <kiln/rhi/buffer.h>

#include <cstdint>
#include <memory>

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
  // Skin colour from the DNA's melanin and hemoglobin (character::skin_albedo).
  math::Vec3 skin_tone() const;

  // Poses the skeleton for time `t` (seconds) and writes frame slot `frame`'s joints.
  void update(float t, uint32_t frame);
  // Records the skinning compute pass (outside any rendering scope).
  void record(VkCommandBuffer cmd, uint32_t frame) const;

  // Outfit: garment ids from data/defs/garments.json (unknown ids are skipped with a warning). The
  // modesty base clothes (briefs; a sports top on female bodies) are always added underneath.
  bool set_outfit(const char* const* ids, uint32_t count);
  void next_outfit();  // cycles a few preset outfits

  struct GarmentDraw {
    VkDeviceAddress vertices;
    VkBuffer indices;
    uint32_t index_count;
    float color[3];
    float roughness;
    const char* texture;  // cooked path or ""
    float uv_scale;
    const char* normal_map;
    const char* rough_map;
    uint32_t material;  // lit.ps material, or 3 for hair.ps cards (drawn in two passes)
  };
  // Every fabric texture the garment library uses (cooked paths), for the scene to stream.
  uint32_t texture_count() const;
  const char* texture_path(uint32_t i) const;
  static constexpr uint32_t kMaxGarments = 8;
  uint32_t garment_count() const { return worn_count_; }
  bool wearing(std::string_view id) const {
    for (uint32_t g = 0; g < worn_count_; ++g)
      if (worn_[g].def && worn_[g].def->id.view() == id) return true;
    return false;
  }
  GarmentDraw garment_draw(uint32_t i) const;

  // Head parts: eyeballs (rigid on the eye joints) and fitted proxies (hair, brows, lashes: they
  // follow the shaped body through their .kfit binding, M10).
  static constexpr uint32_t kMaxParts = 4;
  static constexpr uint32_t kIrisCount = 8;
  static constexpr uint32_t kHairStyleCount = 6;
  uint32_t part_count() const { return part_count_; }
  GarmentDraw part_draw(uint32_t i) const;
  void next_hair();  // cycles the hairstyles (and bald)
  static const char* hair_style(uint32_t i);  // i < kHairStyleCount
  void set_hair_style(const char* style);     // a style name, or "none" (bald)
  const char* hair_loaded() const { return hair_loaded_; }

  // Dev panel access (sandbox GUI): the garment library and the current request.
  const core::Array<character::GarmentDef>& garment_library() const { return garment_defs_; }
  bool requested(std::string_view id) const;
  void toggle_garment(std::string_view id);
  // Base (modesty) clothes on or off (user request 2026-11-30: a dev toggle; on by default).
  void set_base_clothes(bool on) { base_clothes_ = on; apply_outfit(); }
  bool base_clothes() const { return base_clothes_; }
  // Jiggle (soft-tissue springs) on/off, and a test hop that makes it visible (dev GUI).
  void set_jiggle(bool on) { jiggle_on_ = on; }
  bool jiggle() const { return jiggle_on_; }
  void set_hop(bool on) { hop_ = on; }
  bool hop() const { return hop_; }  // adds or removes it from the requested outfit
  // Colour-only DNA fields (skin tone, eyes, hair colour) are read every frame: edit them in place
  // without rebuilding the body.
  character::CharacterDNA& appearance() { return dna_; }

  VkDeviceAddress vertices() const { return skinned_.out.address; }
  VkBuffer index_buffer() const { return indices_.buffer; }
  uint32_t index_count() const { return visible_index_count_; }
  float floor_offset() const { return floor_offset_; }  // lifts the feet onto y = 0
  float height() const { return height_; }
  math::Vec3 eye_centre() const;  // model space, between the fitted eye joints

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
  // Soft-tissue jiggle (M7b) on the rig's jiggle bones, rebuilt with the body.
  std::unique_ptr<character::JiggleSystem> jiggle_;
  character::JiggleHandle jiggle_handle_ = 0;
  int32_t jiggle_bone_[static_cast<int>(character::JiggleRegion::Count)];
  bool jiggle_on_ = true, hop_ = false;
  float last_t_ = -1.0f;
  void setup_jiggle();
  core::Array<math::Mat4> matrices_;
  core::Array<float> dual_quats_;
  render::GpuSkinner skinner_;
  render::SkinnedMesh skinned_;
  rhi::Buffer indices_;  // body triangles still visible under the outfit (host-visible, rewritten on outfit change)
  uint32_t index_count_ = 0, visible_index_count_ = 0;
  struct Worn {
    const character::GarmentDef* def = nullptr;
    character::GarmentMesh mesh;
    render::SkinnedMesh skinned;
    rhi::Buffer indices;
    uint32_t index_count = 0;
    core::Array<asset::PackedSkin> skin;
    core::Array<render::GpuVertex> rest;
  };
  void refit_garments();
  void update_visibility();
  character::GarmentBody garment_body_;
  core::Array<character::GarmentDef> garment_defs_;
  Worn worn_[kMaxGarments];
  uint32_t worn_count_ = 0;
  uint32_t outfit_index_ = 0;
  core::Array<character::DnaId> requested_;  // the outfit as asked for (without modesty pieces)
  bool female_ = false;                      // modesty set currently applied
  bool outfit_applied_ = false;
  bool base_clothes_ = true;
  bool apply_outfit();
  core::Array<math::Vec3> normals_;
  core::Array<math::Vec3> gpos_, gnrm_;
  core::Array<float> floor_;  // per body vertex: how far the garments fitted so far reach (layering)
  float floor_offset_ = 0, height_ = 0;
  int32_t neck_ = -1, spine_ = -1, upperarm_l_ = -1, upperarm_r_ = -1, head_ = -1;

  // A rigid part: a cooked mesh whose vertices are each bound to one joint. `anchor[v]` is the
  // vertex's offset from that joint in the source mesh, so the part follows the fitted skeleton.
  struct Part {
    core::Blob blob;
    asset::MeshView mesh;
    core::Array<math::Vec3> anchor;
    core::Array<uint32_t> joint;
    core::Array<asset::PackedSkin> skin;
    core::Array<render::GpuVertex> rest;
    render::SkinnedMesh skinned;
    rhi::Buffer indices;
    uint32_t index_count = 0;
    float roughness = 0.5f;
    uint32_t material = 0;
    bool sphere_normals = false;  // normals from the part's centre (eyeballs: the cornea's shape)
    // Fitted proxies (hair, brows, lashes).
    enum class Kind : uint8_t { Eyes, Hair, Brows, Lashes } kind = Kind::Eyes;
    core::Blob fit_blob;
    asset::FitView fit;
    core::Array<uint32_t> weld;  // identity (cards have no seams to weld)
    core::Array<uint32_t> tris;  // triangle indices (for normals)
    char texture[64] = {};
  };
  bool load_eyes(const char* cooked_dir);
  bool load_fitted(Part::Kind kind, const char* name, const char* texture);
  void unload_part(uint32_t i);
  bool create_part(Part& p, const uint32_t* indices, uint32_t index_count);
  void place_parts(const math::Vec3* joints);
  bool apply_hair();  // (re)loads the hair, brows and lashes for the DNA
  const char* cooked_dir_ = "";
  const char* hair_loaded_ = nullptr;  // style currently loaded (nullptr = none)
  bool brows_female_ = false;
  uint32_t fixed_parts_ = 0;  // parts that never change (the eyes); fitted parts come after them
  Part parts_[kMaxParts];
  uint32_t part_count_ = 0;
  core::Array<math::Vec3> joint_pos_;
};

}  // namespace kiln::sandbox
