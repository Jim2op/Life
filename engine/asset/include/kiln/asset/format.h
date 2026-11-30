#pragma once

// Cooked binary formats. Every cooked file is: FileHeader, then a payload of 16-byte-aligned
// sections addressed by Span offsets (relative to the payload start). Files are little-endian and
// read in place: no parsing, no copies, GPU-ready vertex data. Bump the version constant (and add
// a migration in the cooker) when a layout changes.

#include <kiln/asset/asset_id.h>

#include <cstddef>
#include <cstdint>

namespace kiln::asset {

inline constexpr uint32_t kMagic = 0x4E4C494Bu;  // "KILN"

struct FileHeader {
  uint32_t magic;
  AssetType type;
  uint32_t version;
  uint32_t header_size;   // sizeof(FileHeader), for forward compatibility
  uint64_t payload_size;
  uint64_t content_hash;  // xxh64 of the payload
  uint64_t source_hash;   // hash of the sources + cook settings that produced this file
  uint64_t reserved;
};
static_assert(sizeof(FileHeader) == 48);

struct Span {
  uint32_t offset;  // bytes from the payload start
  uint32_t count;   // elements
};

// Validates magic, type, version, sizes and (optionally) the content hash.
// On success `payload` points at the first payload byte.
bool validate(const void* data, size_t size, AssetType type, uint32_t version, bool check_hash,
              const FileHeader** header, const unsigned char** payload);

// ---- Mesh (.kmesh) ----------------------------------------------------------------------------
inline constexpr uint32_t kMeshVersion = 1;

enum MeshFlags : uint32_t { kMeshSkinned = 1u << 0, kMeshMorphs = 1u << 1, kMeshIndex32 = 1u << 2 };

struct PackedPosition {  // unorm16 inside the mesh AABB (≈0.03 mm over 2 m)
  uint16_t x, y, z, pad;
};
struct PackedFrame {  // octahedral-encoded normal and tangent (snorm16 x2 each)
  int16_t normal[2];
  int16_t tangent[2];  // tangent handedness lives in PackedUv::sign
};
struct PackedUv {
  uint16_t u, v;  // half floats
};
struct PackedSkin {
  uint8_t joints[4];
  uint8_t weights[4];  // unorm8, sum = 255
};
struct Submesh {
  uint32_t first_index;
  uint32_t index_count;
  uint64_t material;  // StringId value
};
struct MorphTarget {
  uint64_t name;  // StringId value
  uint32_t first_delta;
  uint32_t delta_count;
  float position_scale;  // dpos = snorm16 / 32767 * scale
  float normal_scale;
};
struct MorphDelta {  // sparse: only vertices the target moves
  uint32_t vertex;
  int16_t dpos[3];
  int16_t dnrm[3];
};
static_assert(sizeof(MorphDelta) == 16);

struct MeshHeader {
  uint32_t vertex_count;
  uint32_t index_count;
  uint32_t flags;
  uint32_t pad;
  float aabb_min[3];
  float aabb_max[3];
  float tangent_sign_unused[2];
  Span positions;   // PackedPosition
  Span frames;      // PackedFrame
  Span uvs;         // PackedUv
  Span tangent_w;   // int8 per vertex (+1/-1), padded
  Span skin;        // PackedSkin (if kMeshSkinned)
  Span indices;     // uint16 or uint32 (kMeshIndex32)
  Span submeshes;   // Submesh
  Span morphs;      // MorphTarget (if kMeshMorphs)
  Span deltas;      // MorphDelta
};

// ---- Skeleton (.kskel) ------------------------------------------------------------------------
inline constexpr uint32_t kSkeletonVersion = 1;

struct JointPose {
  float translation[3];
  float rotation[4];  // quaternion x, y, z, w
  float scale[3];
};
struct SkeletonHeader {
  uint32_t joint_count;
  uint32_t pad;
  Span parents;      // int16, -1 for roots; parents always precede children
  Span names;        // uint64 StringId values
  Span rest;         // JointPose (local)
  Span inverse_bind; // float[16] column-major per joint
  Span name_text;    // char, NUL-separated joint names (debug, tools)
};

// ---- Animation clip (.kanim) ------------------------------------------------------------------
inline constexpr uint32_t kAnimVersion = 1;

enum AnimFlags : uint32_t { kAnimRootMotion = 1u << 0, kAnimLooping = 1u << 1 };

struct AnimHeader {
  uint32_t joint_count;
  uint32_t frame_count;  // uniformly sampled
  float sample_rate;     // frames per second
  float duration;        // seconds
  uint32_t flags;
  uint32_t pad;
  uint64_t skeleton;     // AssetId value of the skeleton it was cooked against
  Span rotations;        // int16[4] per joint per frame (snorm, normalised on read), frame-major
  Span translations;     // float[3] per joint per frame
  Span scales;           // float[3] per joint per frame
};

// ---- Texture (.ktex) --------------------------------------------------------------------------
inline constexpr uint32_t kTextureVersion = 1;

enum class TextureKind : uint32_t { Color = 0, Normal = 1, Data = 2 };  // sRGB colour, normal map, linear data

struct TextureHeader {
  uint32_t width;
  uint32_t height;
  uint32_t mip_count;
  TextureKind kind;
  uint32_t vk_format;  // format after transcoding hint (e.g. BC7); 0 = decide at load
  uint32_t pad;
  Span ktx2;           // the KTX2 (Basis-supercompressed) file bytes
};

// ---- Proxy fit (.kfit) ------------------------------------------------------------------------
// Binds every vertex of a proxy mesh (hair cards, brows, lashes: MakeHuman .mhclo proxies) to the
// body mesh it was made for, so it follows any shaped body (sub-plan 01 M10):
//   position = sum(weight[i] * body[i]) + offset * scale,
// where scale (per axis) = |body[a].axis - body[b].axis| / base distance (scale_body[axis] = a, b).
// Vertex k of the fit is vertex k of the proxy's cooked .kmesh; body indices are cooked body vertices.
inline constexpr uint32_t kFitVersion = 1;

struct FitBinding {
  uint32_t body[3];
  float weight[3];
  float offset[3];  // metres, on the base body
};
static_assert(sizeof(FitBinding) == 36);

struct FitHeader {
  uint32_t vertex_count;       // proxy vertices (= bindings.count)
  uint32_t body_vertex_count;  // the body mesh it binds to (checked at load)
  uint32_t scale_body[3][2];   // per axis x, y, z: two body vertices
  float scale_base[3];         // their distance along that axis on the base body (metres)
  uint32_t pad;
  Span bindings;               // FitBinding
};

// ---- Rig landmarks (.krig) --------------------------------------------------------------------
// Cooked from data/specs/skeleton_spec.json + the MakeHuman base mesh and targets (sub-plan 01 M8).
// Every joint (and socket) position is a fixed linear combination of base-mesh vertices, so its
// position on any shaped body is base + sum(morph_weight * delta): the skeleton fitter evaluates
// that per character. Rest rotations are identity in model space (rig contract).
inline constexpr uint32_t kRigVersion = 1;

enum RigJointFlags : uint32_t { kRigTwist = 1u << 0, kRigJiggle = 1u << 1 };

struct RigJoint {
  uint64_t name;      // StringId value
  int32_t parent;     // -1 for the root; parents precede children
  uint32_t flags;     // RigJointFlags
  float base[3];      // model-space position on the unmorphed base mesh (metres)
  uint32_t first_delta;
  uint32_t delta_count;
  uint32_t pad;
};
static_assert(sizeof(RigJoint) == 40);

struct RigSocket {
  uint64_t name;  // StringId value
  uint32_t joint; // joint it attaches to
  float base[3];  // model-space position on the base mesh
  uint32_t first_delta;
  uint32_t delta_count;
};
static_assert(sizeof(RigSocket) == 32);

struct RigDelta {
  uint64_t morph;  // StringId of the morph target name (same names as the .kmesh morphs)
  float d[3];      // position change at weight 1 (metres)
  uint32_t pad;
};
static_assert(sizeof(RigDelta) == 24);

struct RigHeader {
  uint32_t joint_count;
  uint32_t socket_count;
  Span joints;     // RigJoint
  Span sockets;    // RigSocket
  Span deltas;     // RigDelta
  Span name_text;  // char: joint names then socket names, NUL-separated
  Span facs;       // uint64 StringIds of the FACS shape names, in spec order
};

// ---- Asset index (index.kidx) -----------------------------------------------------------------
inline constexpr uint32_t kIndexVersion = 1;

struct IndexEntry {
  uint64_t id;
  AssetType type;
  uint32_t path_offset;  // into path_text
  uint64_t size;         // cooked file size in bytes
  uint64_t content_hash;
};
struct IndexHeader {
  uint32_t entry_count;
  uint32_t pad;
  Span entries;    // IndexEntry, sorted by id
  Span path_text;  // char, NUL-terminated relative paths
};

}  // namespace kiln::asset
