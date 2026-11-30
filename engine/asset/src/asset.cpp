#include <kiln/asset/asset_id.h>
#include <kiln/asset/format.h>
#include <kiln/asset/packing.h>
#include <kiln/asset/views.h>
#include <kiln/core/hash.h>

#include <cmath>
#include <cstring>

namespace kiln::asset {

// ---- ids ---------------------------------------------------------------------------------------

const char* asset_type_name(AssetType t) {
  switch (t) {
    case AssetType::Mesh: return "mesh";
    case AssetType::Texture: return "texture";
    case AssetType::Skeleton: return "skeleton";
    case AssetType::AnimClip: return "anim";
    case AssetType::Index: return "index";
    case AssetType::Rig: return "rig";
    case AssetType::Fit: return "fit";
    default: return "unknown";
  }
}

AssetId AssetId::from_path(std::string_view path) {
  uint64_t h = 0xcbf29ce484222325ull;
  for (char c : path) {
    if (c == '\\') c = '/';
    if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    h ^= static_cast<uint8_t>(c);
    h *= 0x100000001b3ull;
  }
  return AssetId{h == 0 ? 1 : h};
}

// ---- header validation -------------------------------------------------------------------------

bool validate(const void* data, size_t size, AssetType type, uint32_t version, bool check_hash,
              const FileHeader** header, const unsigned char** payload) {
  if (data == nullptr || size < sizeof(FileHeader)) return false;
  const auto* h = static_cast<const FileHeader*>(data);
  if (h->magic != kMagic || h->type != type || h->version != version || h->header_size != sizeof(FileHeader)) return false;
  if (h->payload_size != size - sizeof(FileHeader)) return false;
  const auto* p = static_cast<const unsigned char*>(data) + sizeof(FileHeader);
  if (check_hash && core::xxh64(p, h->payload_size, 0) != h->content_hash) return false;
  *header = h;
  *payload = p;
  return true;
}

namespace {

bool span_ok(Span s, size_t elem, size_t payload_size) {
  if (s.count == 0) return true;
  if (s.offset % 16 != 0) return false;
  return s.offset <= payload_size && uint64_t{s.count} * elem <= payload_size - s.offset;
}

template <typename H>
bool open_header(const void* data, size_t size, AssetType type, uint32_t version, bool check_hash, const H*& h,
                 const unsigned char*& payload) {
  const FileHeader* fh = nullptr;
  if (!validate(data, size, type, version, check_hash, &fh, &payload)) return false;
  if (fh->payload_size < sizeof(H)) return false;
  h = reinterpret_cast<const H*>(payload);
  return true;
}

}  // namespace

// ---- packing -----------------------------------------------------------------------------------

uint16_t float_to_half(float f) {
  uint32_t x;
  std::memcpy(&x, &f, 4);
  const uint32_t sign = (x >> 16) & 0x8000u;
  int32_t exp = static_cast<int32_t>((x >> 23) & 0xFF) - 127 + 15;
  uint32_t mant = x & 0x7FFFFFu;
  if (((x >> 23) & 0xFF) == 0xFF) return static_cast<uint16_t>(sign | 0x7C00u | (mant ? 0x200u : 0));  // inf/nan
  if (exp >= 31) return static_cast<uint16_t>(sign | 0x7C00u);                                         // overflow
  if (exp <= 0) {                                                                                       // subnormal / zero
    if (exp < -10) return static_cast<uint16_t>(sign);
    mant |= 0x800000u;
    const uint32_t shift = static_cast<uint32_t>(14 - exp);
    uint32_t half = mant >> shift;
    if ((mant >> (shift - 1)) & 1u) ++half;  // round
    return static_cast<uint16_t>(sign | half);
  }
  uint32_t half = sign | (static_cast<uint32_t>(exp) << 10) | (mant >> 13);
  if (mant & 0x1000u) ++half;  // round to nearest
  return static_cast<uint16_t>(half);
}

float half_to_float(uint16_t h) {
  const uint32_t sign = (h & 0x8000u) << 16;
  const uint32_t exp = (h >> 10) & 0x1F;
  uint32_t mant = h & 0x3FFu;
  uint32_t x;
  if (exp == 0) {
    if (mant == 0) {
      x = sign;
    } else {  // subnormal
      int e = -1;
      do {
        ++e;
        mant <<= 1;
      } while ((mant & 0x400u) == 0);
      x = sign | (static_cast<uint32_t>(127 - 15 - e) << 23) | ((mant & 0x3FFu) << 13);
    }
  } else if (exp == 31) {
    x = sign | 0x7F800000u | (mant << 13);
  } else {
    x = sign | ((exp - 15 + 127) << 23) | (mant << 13);
  }
  float f;
  std::memcpy(&f, &x, 4);
  return f;
}

void encode_octahedral(math::Vec3 n, int16_t out[2]) {
  const float l1 = std::fabs(n.x) + std::fabs(n.y) + std::fabs(n.z);
  float x = n.x / l1, y = n.y / l1;
  if (n.z < 0.0f) {
    const float ox = (1.0f - std::fabs(y)) * (x >= 0.0f ? 1.0f : -1.0f);
    const float oy = (1.0f - std::fabs(x)) * (y >= 0.0f ? 1.0f : -1.0f);
    x = ox;
    y = oy;
  }
  out[0] = to_snorm16(x);
  out[1] = to_snorm16(y);
}

math::Vec3 decode_octahedral(const int16_t in[2]) {
  const float x = from_snorm16(in[0]), y = from_snorm16(in[1]);
  math::Vec3 n{x, y, 1.0f - std::fabs(x) - std::fabs(y)};
  const float t = n.z < 0.0f ? -n.z : 0.0f;
  n.x += n.x >= 0.0f ? -t : t;
  n.y += n.y >= 0.0f ? -t : t;
  return math::normalize(n);
}

// ---- MeshView ----------------------------------------------------------------------------------

bool MeshView::open(const void* data, size_t size, bool check_hash) {
  const MeshHeader* h = nullptr;
  const unsigned char* p = nullptr;
  if (!open_header(data, size, AssetType::Mesh, kMeshVersion, check_hash, h, p)) return false;
  const size_t ps = static_cast<const FileHeader*>(data)->payload_size;
  const uint32_t v = h->vertex_count;
  const size_t index_size = (h->flags & kMeshIndex32) ? 4 : 2;
  if (!span_ok(h->positions, sizeof(PackedPosition), ps) || h->positions.count != v) return false;
  if (!span_ok(h->frames, sizeof(PackedFrame), ps) || h->frames.count != v) return false;
  if (!span_ok(h->uvs, sizeof(PackedUv), ps) || (h->uvs.count != v && h->uvs.count != 0)) return false;
  if (!span_ok(h->tangent_w, 1, ps) || (h->tangent_w.count != v && h->tangent_w.count != 0)) return false;
  if (!span_ok(h->skin, sizeof(PackedSkin), ps) || ((h->flags & kMeshSkinned) && h->skin.count != v)) return false;
  if (!span_ok(h->indices, index_size, ps) || h->indices.count != h->index_count) return false;
  if (!span_ok(h->submeshes, sizeof(Submesh), ps) || !span_ok(h->morphs, sizeof(MorphTarget), ps) ||
      !span_ok(h->deltas, sizeof(MorphDelta), ps))
    return false;
  h_ = h;
  payload_ = p;
  // Semantic checks: indices and morph deltas must reference real vertices.
  for (uint32_t i = 0; i < h->index_count; ++i) {
    if (index(i) >= v) return false;
  }
  for (const MorphTarget& t : morphs()) {
    if (uint64_t{t.first_delta} + t.delta_count > h->deltas.count) return false;
  }
  for (const MorphDelta& d : deltas()) {
    if (d.vertex >= v) return false;
  }
  for (const Submesh& s : submeshes()) {
    if (uint64_t{s.first_index} + s.index_count > h->index_count) return false;
  }
  return true;
}

uint32_t MeshView::index(uint32_t i) const {
  if (h_->flags & kMeshIndex32) return reinterpret_cast<const uint32_t*>(index_data())[i];
  return reinterpret_cast<const uint16_t*>(index_data())[i];
}

math::Vec3 MeshView::position(uint32_t v) const {
  const PackedPosition& p = positions()[v];
  const math::Vec3 lo{h_->aabb_min[0], h_->aabb_min[1], h_->aabb_min[2]};
  const math::Vec3 hi{h_->aabb_max[0], h_->aabb_max[1], h_->aabb_max[2]};
  return lo + (hi - lo) * math::Vec3{from_unorm16(p.x), from_unorm16(p.y), from_unorm16(p.z)};
}

math::Vec3 MeshView::normal(uint32_t v) const { return decode_octahedral(frames()[v].normal); }

math::Vec2 MeshView::uv(uint32_t v) const {
  const PackedUv& t = uvs()[v];
  return {half_to_float(t.u), half_to_float(t.v)};
}

int32_t MeshView::find_morph(uint64_t name) const {
  const ArrayView<MorphTarget> m = morphs();
  for (uint32_t i = 0; i < m.count; ++i) {
    if (m[i].name == name) return static_cast<int32_t>(i);
  }
  return -1;
}

math::Vec3 MeshView::delta_position(const MorphTarget& t, const MorphDelta& d) const {
  return math::Vec3{from_snorm16(d.dpos[0]), from_snorm16(d.dpos[1]), from_snorm16(d.dpos[2])} * t.position_scale;
}

// ---- SkeletonView ------------------------------------------------------------------------------

bool SkeletonView::open(const void* data, size_t size, bool check_hash) {
  const SkeletonHeader* h = nullptr;
  const unsigned char* p = nullptr;
  if (!open_header(data, size, AssetType::Skeleton, kSkeletonVersion, check_hash, h, p)) return false;
  const size_t ps = static_cast<const FileHeader*>(data)->payload_size;
  const uint32_t n = h->joint_count;
  if (!span_ok(h->parents, 2, ps) || h->parents.count != n || !span_ok(h->names, 8, ps) || h->names.count != n ||
      !span_ok(h->rest, sizeof(JointPose), ps) || h->rest.count != n || !span_ok(h->inverse_bind, 64, ps) ||
      h->inverse_bind.count != n || !span_ok(h->name_text, 1, ps))
    return false;
  h_ = h;
  payload_ = p;
  for (uint32_t j = 0; j < n; ++j) {
    const int16_t parent = parents()[j];
    if (parent >= static_cast<int32_t>(j) || parent < -1) return false;  // parents precede children
  }
  return true;
}

const float* SkeletonView::inverse_bind(uint32_t joint) const {
  return reinterpret_cast<const float*>(payload_ + h_->inverse_bind.offset) + joint * 16;
}

const char* SkeletonView::name_text(uint32_t joint) const {
  const char* text = reinterpret_cast<const char*>(payload_ + h_->name_text.offset);
  const char* end = text + h_->name_text.count;
  for (uint32_t j = 0; j < joint && text < end; ++j) text += std::strlen(text) + 1;
  return text < end ? text : "";
}

int32_t SkeletonView::find_joint(uint64_t name) const {
  const ArrayView<uint64_t> n = names();
  for (uint32_t i = 0; i < n.count; ++i) {
    if (n[i] == name) return static_cast<int32_t>(i);
  }
  return -1;
}

// ---- AnimView ----------------------------------------------------------------------------------

bool AnimView::open(const void* data, size_t size, bool check_hash) {
  const AnimHeader* h = nullptr;
  const unsigned char* p = nullptr;
  if (!open_header(data, size, AssetType::AnimClip, kAnimVersion, check_hash, h, p)) return false;
  const size_t ps = static_cast<const FileHeader*>(data)->payload_size;
  const uint64_t n = uint64_t{h->joint_count} * h->frame_count;
  if (h->frame_count == 0 || !span_ok(h->rotations, 8, ps) || h->rotations.count != n ||
      !span_ok(h->translations, 12, ps) || h->translations.count != n || !span_ok(h->scales, 12, ps) ||
      h->scales.count != n)
    return false;
  h_ = h;
  payload_ = p;
  return true;
}

math::Quat AnimView::rotation(uint32_t frame, uint32_t joint) const {
  if (frame >= h_->frame_count) frame = h_->frame_count - 1;
  const int16_t* q = reinterpret_cast<const int16_t*>(payload_ + h_->rotations.offset) +
                     (size_t{frame} * h_->joint_count + joint) * 4;
  return math::normalize(math::Quat{from_snorm16(q[0]), from_snorm16(q[1]), from_snorm16(q[2]), from_snorm16(q[3])});
}

math::Vec3 AnimView::translation(uint32_t frame, uint32_t joint) const {
  if (frame >= h_->frame_count) frame = h_->frame_count - 1;
  const float* t = reinterpret_cast<const float*>(payload_ + h_->translations.offset) +
                   (size_t{frame} * h_->joint_count + joint) * 3;
  return {t[0], t[1], t[2]};
}

math::Vec3 AnimView::scale(uint32_t frame, uint32_t joint) const {
  if (frame >= h_->frame_count) frame = h_->frame_count - 1;
  const float* s = reinterpret_cast<const float*>(payload_ + h_->scales.offset) + (size_t{frame} * h_->joint_count + joint) * 3;
  return {s[0], s[1], s[2]};
}

// ---- TextureView / IndexView -------------------------------------------------------------------

bool TextureView::open(const void* data, size_t size, bool check_hash) {
  const TextureHeader* h = nullptr;
  const unsigned char* p = nullptr;
  if (!open_header(data, size, AssetType::Texture, kTextureVersion, check_hash, h, p)) return false;
  const size_t ps = static_cast<const FileHeader*>(data)->payload_size;
  if (!span_ok(h->ktx2, 1, ps) || h->ktx2.count < 12) return false;
  static const unsigned char kKtx2Magic[12] = {0xAB, 'K', 'T', 'X', ' ', '2', '0', 0xBB, '\r', '\n', 0x1A, '\n'};
  if (std::memcmp(p + h->ktx2.offset, kKtx2Magic, 12) != 0) return false;
  h_ = h;
  payload_ = p;
  return true;
}

bool RigView::open(const void* data, size_t size, bool check_hash) {
  const RigHeader* h = nullptr;
  const unsigned char* p = nullptr;
  if (!open_header(data, size, AssetType::Rig, kRigVersion, check_hash, h, p)) return false;
  const size_t ps = static_cast<const FileHeader*>(data)->payload_size;
  if (!span_ok(h->joints, sizeof(RigJoint), ps) || h->joints.count != h->joint_count ||
      !span_ok(h->sockets, sizeof(RigSocket), ps) || h->sockets.count != h->socket_count ||
      !span_ok(h->deltas, sizeof(RigDelta), ps) || !span_ok(h->name_text, 1, ps) || !span_ok(h->facs, 8, ps))
    return false;
  h_ = h;
  payload_ = p;
  const uint32_t nd = h->deltas.count;
  for (uint32_t j = 0; j < h->joint_count; ++j) {
    const RigJoint& rj = joints()[j];
    if (rj.parent >= static_cast<int32_t>(j) || rj.parent < -1) return false;  // parents precede children
    if (rj.first_delta > nd || rj.delta_count > nd - rj.first_delta) return false;
  }
  for (uint32_t s = 0; s < h->socket_count; ++s) {
    const RigSocket& rs = sockets()[s];
    if (rs.joint >= h->joint_count || rs.first_delta > nd || rs.delta_count > nd - rs.first_delta) return false;
  }
  return true;
}

bool FitView::open(const void* data, size_t size, bool check_hash) {
  const FitHeader* h = nullptr;
  const unsigned char* p = nullptr;
  if (!open_header(data, size, AssetType::Fit, kFitVersion, check_hash, h, p)) return false;
  const size_t ps = static_cast<const FileHeader*>(data)->payload_size;
  if (!span_ok(h->bindings, sizeof(FitBinding), ps) || h->bindings.count != h->vertex_count) return false;
  for (int a = 0; a < 3; ++a)
    if (h->scale_body[a][0] >= h->body_vertex_count || h->scale_body[a][1] >= h->body_vertex_count || !(h->scale_base[a] > 0.0f))
      return false;
  const FitBinding* b = reinterpret_cast<const FitBinding*>(p + h->bindings.offset);
  for (uint32_t v = 0; v < h->vertex_count; ++v)
    for (int k = 0; k < 3; ++k)
      if (b[v].body[k] >= h->body_vertex_count) return false;
  h_ = h;
  payload_ = p;
  return true;
}

const char* RigView::nth_name(uint32_t i) const {
  const char* text = reinterpret_cast<const char*>(payload_ + h_->name_text.offset);
  const char* end = text + h_->name_text.count;
  for (uint32_t j = 0; j < i && text < end; ++j) text += std::strlen(text) + 1;
  return text < end ? text : "";
}
const char* RigView::joint_name(uint32_t joint) const { return nth_name(joint); }
const char* RigView::socket_name(uint32_t socket) const { return nth_name(h_->joint_count + socket); }

int32_t RigView::find_joint(uint64_t name) const {
  for (uint32_t j = 0; j < h_->joint_count; ++j)
    if (joints()[j].name == name) return static_cast<int32_t>(j);
  return -1;
}

bool IndexView::open(const void* data, size_t size, bool check_hash) {
  const IndexHeader* h = nullptr;
  const unsigned char* p = nullptr;
  if (!open_header(data, size, AssetType::Index, kIndexVersion, check_hash, h, p)) return false;
  const size_t ps = static_cast<const FileHeader*>(data)->payload_size;
  if (!span_ok(h->entries, sizeof(IndexEntry), ps) || h->entries.count != h->entry_count || !span_ok(h->path_text, 1, ps))
    return false;
  h_ = h;
  payload_ = p;
  for (const IndexEntry& e : entries()) {
    if (e.path_offset >= h->path_text.count) return false;
  }
  return true;
}

const IndexEntry* IndexView::find(AssetId id) const {
  const ArrayView<IndexEntry> e = entries();
  uint32_t lo = 0, hi = e.count;
  while (lo < hi) {
    const uint32_t mid = (lo + hi) / 2;
    if (e[mid].id < id.value) lo = mid + 1;
    else hi = mid;
  }
  return lo < e.count && e[lo].id == id.value ? &e[lo] : nullptr;
}

}  // namespace kiln::asset
