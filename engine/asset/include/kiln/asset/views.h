#pragma once

// Zero-copy readers over cooked files. open() validates the header and that every section lies
// inside the payload, so later accessors can't read out of bounds.

#include <kiln/asset/format.h>
#include <kiln/math/math.h>

namespace kiln::asset {

template <typename T>
struct ArrayView {
  const T* data = nullptr;
  uint32_t count = 0;
  const T& operator[](uint32_t i) const { return data[i]; }
  const T* begin() const { return data; }
  const T* end() const { return data + count; }
  bool empty() const { return count == 0; }
};

class MeshView {
 public:
  bool open(const void* data, size_t size, bool check_hash = true);
  const MeshHeader& header() const { return *h_; }
  uint32_t vertex_count() const { return h_->vertex_count; }
  uint32_t index_count() const { return h_->index_count; }
  bool skinned() const { return (h_->flags & kMeshSkinned) != 0; }

  ArrayView<PackedPosition> positions() const { return get<PackedPosition>(h_->positions); }
  ArrayView<PackedFrame> frames() const { return get<PackedFrame>(h_->frames); }
  ArrayView<PackedUv> uvs() const { return get<PackedUv>(h_->uvs); }
  ArrayView<int8_t> tangent_w() const { return get<int8_t>(h_->tangent_w); }
  ArrayView<PackedSkin> skin() const { return get<PackedSkin>(h_->skin); }
  ArrayView<Submesh> submeshes() const { return get<Submesh>(h_->submeshes); }
  ArrayView<MorphTarget> morphs() const { return get<MorphTarget>(h_->morphs); }
  ArrayView<MorphDelta> deltas() const { return get<MorphDelta>(h_->deltas); }
  const void* index_data() const { return payload_ + h_->indices.offset; }
  uint32_t index(uint32_t i) const;

  // Decoded attributes (tools, tests, CPU skinning fallbacks; the GPU decodes in shaders).
  math::Vec3 position(uint32_t v) const;
  math::Vec3 normal(uint32_t v) const;
  math::Vec2 uv(uint32_t v) const;
  // Index of the morph target with this name, or -1.
  int32_t find_morph(uint64_t name) const;
  math::Vec3 delta_position(const MorphTarget& t, const MorphDelta& d) const;

 private:
  template <typename T>
  ArrayView<T> get(Span s) const {
    return {reinterpret_cast<const T*>(payload_ + s.offset), s.count};
  }
  const MeshHeader* h_ = nullptr;
  const unsigned char* payload_ = nullptr;
};

class SkeletonView {
 public:
  bool open(const void* data, size_t size, bool check_hash = true);
  uint32_t joint_count() const { return h_->joint_count; }
  ArrayView<int16_t> parents() const { return get<int16_t>(h_->parents); }
  ArrayView<uint64_t> names() const { return get<uint64_t>(h_->names); }
  ArrayView<JointPose> rest() const { return get<JointPose>(h_->rest); }
  const float* inverse_bind(uint32_t joint) const;
  const char* name_text(uint32_t joint) const;  // NUL-terminated
  int32_t find_joint(uint64_t name) const;

 private:
  template <typename T>
  ArrayView<T> get(Span s) const {
    return {reinterpret_cast<const T*>(payload_ + s.offset), s.count};
  }
  const SkeletonHeader* h_ = nullptr;
  const unsigned char* payload_ = nullptr;
};

class AnimView {
 public:
  bool open(const void* data, size_t size, bool check_hash = true);
  const AnimHeader& header() const { return *h_; }
  // Local pose of `joint` at `frame` (clamped). Rotation is renormalised.
  math::Quat rotation(uint32_t frame, uint32_t joint) const;
  math::Vec3 translation(uint32_t frame, uint32_t joint) const;
  math::Vec3 scale(uint32_t frame, uint32_t joint) const;

 private:
  const AnimHeader* h_ = nullptr;
  const unsigned char* payload_ = nullptr;
};

class TextureView {
 public:
  bool open(const void* data, size_t size, bool check_hash = true);
  const TextureHeader& header() const { return *h_; }
  ArrayView<unsigned char> ktx2() const {
    return {payload_ + h_->ktx2.offset, h_->ktx2.count};
  }

 private:
  const TextureHeader* h_ = nullptr;
  const unsigned char* payload_ = nullptr;
};

class RigView {
 public:
  bool open(const void* data, size_t size, bool check_hash = true);
  uint32_t joint_count() const { return h_->joint_count; }
  uint32_t socket_count() const { return h_->socket_count; }
  ArrayView<RigJoint> joints() const { return get<RigJoint>(h_->joints); }
  ArrayView<RigSocket> sockets() const { return get<RigSocket>(h_->sockets); }
  ArrayView<RigDelta> deltas() const { return get<RigDelta>(h_->deltas); }
  ArrayView<uint64_t> facs() const { return get<uint64_t>(h_->facs); }
  // NUL-terminated names in order: joints 0..n-1, then sockets.
  const char* joint_name(uint32_t joint) const;
  const char* socket_name(uint32_t socket) const;
  int32_t find_joint(uint64_t name) const;

 private:
  template <typename T>
  ArrayView<T> get(Span s) const {
    return {reinterpret_cast<const T*>(payload_ + s.offset), s.count};
  }
  const char* nth_name(uint32_t i) const;
  const RigHeader* h_ = nullptr;
  const unsigned char* payload_ = nullptr;
};

class FitView {
 public:
  bool open(const void* data, size_t size, bool check_hash = true);
  uint32_t vertex_count() const { return h_->vertex_count; }
  uint32_t body_vertex_count() const { return h_->body_vertex_count; }
  const FitHeader& header() const { return *h_; }
  ArrayView<FitBinding> bindings() const { return {reinterpret_cast<const FitBinding*>(payload_ + h_->bindings.offset), h_->bindings.count}; }

 private:
  const FitHeader* h_ = nullptr;
  const unsigned char* payload_ = nullptr;
};

class IndexView {
 public:
  bool open(const void* data, size_t size, bool check_hash = true);
  uint32_t count() const { return h_->entry_count; }
  const IndexEntry& entry(uint32_t i) const { return entries()[i]; }
  // Binary search by id; nullptr if absent.
  const IndexEntry* find(AssetId id) const;
  const char* path(const IndexEntry& e) const { return reinterpret_cast<const char*>(payload_ + h_->path_text.offset) + e.path_offset; }

 private:
  ArrayView<IndexEntry> entries() const {
    return {reinterpret_cast<const IndexEntry*>(payload_ + h_->entries.offset), h_->entries.count};
  }
  const IndexHeader* h_ = nullptr;
  const unsigned char* payload_ = nullptr;
};

}  // namespace kiln::asset
