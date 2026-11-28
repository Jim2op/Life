#pragma once

// Cook-side builders: turn simple source structs into cooked files (see kiln/asset/format.h).
// Tools-only code (never shipped in the runtime).

#include <kiln/asset/format.h>
#include <kiln/math/math.h>

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace kiln::cook {

using Bytes = std::vector<uint8_t>;

// Payload builder with 16-byte-aligned sections; finish() prepends the FileHeader.
class BlobWriter {
 public:
  explicit BlobWriter(size_t header_struct_size);
  asset::Span add(const void* data, size_t elem_size, size_t count);
  template <typename T>
  asset::Span add(const std::vector<T>& v) {
    return add(v.data(), sizeof(T), v.size());
  }
  void set_header(const void* header_struct, size_t size);  // the per-format header at payload start
  Bytes finish(asset::AssetType type, uint32_t version, uint64_t source_hash) const;

 private:
  Bytes payload_;
};

// ---- Mesh ----
struct SourceMorph {
  std::string name;
  struct Delta {
    uint32_t vertex;
    math::Vec3 position;
    math::Vec3 normal;
  };
  std::vector<Delta> deltas;
};
struct SourceSubmesh {
  uint32_t first_index = 0;
  uint32_t index_count = 0;
  std::string material;
};
struct SourceMesh {
  std::vector<math::Vec3> positions;
  std::vector<math::Vec3> normals;   // generated (smooth) if empty
  std::vector<math::Vec4> tangents;  // generated from UVs if empty (w = handedness)
  std::vector<math::Vec2> uvs;
  std::vector<std::array<uint8_t, 4>> joints;  // empty = not skinned
  std::vector<std::array<float, 4>> weights;
  std::vector<uint32_t> indices;  // triangles
  std::vector<SourceSubmesh> submeshes;  // one covering everything if empty
  std::vector<SourceMorph> morphs;
};
void generate_normals(SourceMesh& m);
void generate_tangents(SourceMesh& m);
Bytes cook_mesh(SourceMesh mesh, uint64_t source_hash);

// ---- Skeleton ----
struct SourceJoint {
  std::string name;
  int32_t parent = -1;  // must precede the joint
  math::Transform rest;
  math::Mat4 inverse_bind;
};
Bytes cook_skeleton(const std::vector<SourceJoint>& joints, uint64_t source_hash);

// ---- Animation clip (uniformly sampled) ----
struct SourceClip {
  uint32_t joint_count = 0;
  uint32_t frame_count = 0;
  float sample_rate = 30.0f;
  bool looping = false;
  bool root_motion = false;
  uint64_t skeleton = 0;
  std::vector<math::Transform> frames;  // frame_count * joint_count, frame-major
};
Bytes cook_anim(const SourceClip& clip, uint64_t source_hash);

// ---- Texture ----
struct SourceImage {
  uint32_t width = 0, height = 0;
  std::vector<uint8_t> rgba;  // 8-bit RGBA, top row first
};
// Encodes to KTX2 with Basis Universal (UASTC for normal/data maps, ETC1S for colour) and mips.
bool cook_texture(const SourceImage& image, asset::TextureKind kind, uint64_t source_hash, Bytes& out, std::string& error);

// ---- Index ----
struct IndexItem {
  std::string path;  // relative to the cooked root
  asset::AssetType type;
  uint64_t size;
  uint64_t content_hash;
};
Bytes cook_index(std::vector<IndexItem> items);

}  // namespace kiln::cook
