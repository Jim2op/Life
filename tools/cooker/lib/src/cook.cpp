#include <kiln/asset/packing.h>
#include <kiln/cook/cook.h>
#include <kiln/core/hash.h>
#include <kiln/core/string_id.h>

#include <ktx.h>

#include <algorithm>
#include <cmath>
#include <cstring>

namespace kiln::cook {

using namespace kiln::math;

// ---- BlobWriter --------------------------------------------------------------------------------

BlobWriter::BlobWriter(size_t header_struct_size) { payload_.resize((header_struct_size + 15) & ~size_t{15}, 0); }

asset::Span BlobWriter::add(const void* data, size_t elem_size, size_t count) {
  const size_t offset = payload_.size();
  const size_t bytes = elem_size * count;
  payload_.resize((offset + bytes + 15) & ~size_t{15}, 0);
  if (bytes) std::memcpy(payload_.data() + offset, data, bytes);
  return {static_cast<uint32_t>(offset), static_cast<uint32_t>(count)};
}

void BlobWriter::set_header(const void* header_struct, size_t size) { std::memcpy(payload_.data(), header_struct, size); }

Bytes BlobWriter::finish(asset::AssetType type, uint32_t version, uint64_t source_hash) const {
  asset::FileHeader h{};
  h.magic = asset::kMagic;
  h.type = type;
  h.version = version;
  h.header_size = sizeof(asset::FileHeader);
  h.payload_size = payload_.size();
  h.content_hash = core::xxh64(payload_.data(), payload_.size(), 0);
  h.source_hash = source_hash;
  Bytes out(sizeof(h) + payload_.size());
  std::memcpy(out.data(), &h, sizeof(h));
  std::memcpy(out.data() + sizeof(h), payload_.data(), payload_.size());
  return out;
}

// ---- Mesh --------------------------------------------------------------------------------------

void generate_normals(SourceMesh& m) {
  m.normals.assign(m.positions.size(), Vec3{0, 0, 0});
  for (size_t t = 0; t + 2 < m.indices.size(); t += 3) {
    const uint32_t a = m.indices[t], b = m.indices[t + 1], c = m.indices[t + 2];
    const Vec3 n = cross(m.positions[b] - m.positions[a], m.positions[c] - m.positions[a]);  // area-weighted
    m.normals[a] += n;
    m.normals[b] += n;
    m.normals[c] += n;
  }
  for (Vec3& n : m.normals) n = normalize_or(n, Vec3::unit_y());
}

void generate_tangents(SourceMesh& m) {
  const size_t n = m.positions.size();
  std::vector<Vec3> tan(n, Vec3{0, 0, 0}), bit(n, Vec3{0, 0, 0});
  if (m.uvs.size() == n) {
    for (size_t t = 0; t + 2 < m.indices.size(); t += 3) {
      const uint32_t i0 = m.indices[t], i1 = m.indices[t + 1], i2 = m.indices[t + 2];
      const Vec3 e1 = m.positions[i1] - m.positions[i0], e2 = m.positions[i2] - m.positions[i0];
      const Vec2 d1 = m.uvs[i1] - m.uvs[i0], d2 = m.uvs[i2] - m.uvs[i0];
      const float det = d1.x * d2.y - d2.x * d1.y;
      if (std::fabs(det) < 1e-12f) continue;
      const float r = 1.0f / det;
      const Vec3 sdir = (e1 * d2.y - e2 * d1.y) * r;
      const Vec3 tdir = (e2 * d1.x - e1 * d2.x) * r;
      for (uint32_t i : {i0, i1, i2}) {
        tan[i] += sdir;
        bit[i] += tdir;
      }
    }
  }
  m.tangents.resize(n);
  for (size_t i = 0; i < n; ++i) {
    const Vec3 nn = m.normals[i];
    Vec3 t = tan[i] - nn * dot(nn, tan[i]);  // Gram-Schmidt
    t = length_sq(t) > 1e-20f ? normalize(t) : any_orthogonal(nn);
    const float w = dot(cross(nn, t), bit[i]) < 0.0f ? -1.0f : 1.0f;
    m.tangents[i] = Vec4{t, w};
  }
}

Bytes cook_mesh(SourceMesh m, uint64_t source_hash) {
  const uint32_t vcount = static_cast<uint32_t>(m.positions.size());
  if (m.normals.size() != vcount) generate_normals(m);
  if (m.tangents.size() != vcount) generate_tangents(m);
  if (m.submeshes.empty()) m.submeshes.push_back({0, static_cast<uint32_t>(m.indices.size()), "default"});

  AABB box = AABB::empty();
  for (const Vec3& p : m.positions) box.expand(p);
  for (int a = 0; a < 3; ++a) {  // avoid zero-size extents on flat meshes
    if (box.max[a] - box.min[a] < 1e-6f) box.max[a] = box.min[a] + 1e-6f;
  }
  const Vec3 extent = box.max - box.min;

  std::vector<asset::PackedPosition> pos(vcount);
  std::vector<asset::PackedFrame> frames(vcount);
  std::vector<asset::PackedUv> uvs(m.uvs.size() == vcount ? vcount : 0);
  std::vector<int8_t> tw(vcount);
  for (uint32_t v = 0; v < vcount; ++v) {
    const Vec3 q = (m.positions[v] - box.min) / extent;
    pos[v] = {asset::to_unorm16(q.x), asset::to_unorm16(q.y), asset::to_unorm16(q.z), 0};
    asset::encode_octahedral(m.normals[v], frames[v].normal);
    asset::encode_octahedral(m.tangents[v].xyz(), frames[v].tangent);
    tw[v] = m.tangents[v].w < 0 ? -1 : 1;
    if (!uvs.empty()) uvs[v] = {asset::float_to_half(m.uvs[v].x), asset::float_to_half(m.uvs[v].y)};
  }

  std::vector<asset::PackedSkin> skin;
  if (m.joints.size() == vcount && m.weights.size() == vcount) {
    skin.resize(vcount);
    for (uint32_t v = 0; v < vcount; ++v) {
      float w[4];
      float sum = 0;
      for (int k = 0; k < 4; ++k) sum += w[k] = std::max(0.0f, m.weights[v][k]);
      if (sum <= 0) w[0] = sum = 1;
      int total = 0, largest = 0;
      for (int k = 0; k < 4; ++k) {
        skin[v].joints[k] = m.joints[v][k];
        skin[v].weights[k] = static_cast<uint8_t>(std::lround(w[k] / sum * 255.0f));
        total += skin[v].weights[k];
        if (skin[v].weights[k] > skin[v].weights[largest]) largest = k;
      }
      skin[v].weights[largest] = static_cast<uint8_t>(skin[v].weights[largest] + (255 - total));  // exact sum 255
    }
  }

  std::vector<asset::MorphTarget> targets;
  std::vector<asset::MorphDelta> deltas;
  for (const SourceMorph& sm : m.morphs) {
    float ps = 1e-9f, ns = 1e-9f;
    for (const auto& d : sm.deltas) {
      for (int a = 0; a < 3; ++a) {
        ps = std::max(ps, std::fabs(d.position[a]));
        ns = std::max(ns, std::fabs(d.normal[a]));
      }
    }
    asset::MorphTarget t{core::StringId{sm.name}.value(), static_cast<uint32_t>(deltas.size()), 0, ps, ns};
    std::vector<SourceMorph::Delta> sorted = sm.deltas;
    std::sort(sorted.begin(), sorted.end(), [](const auto& a, const auto& b) { return a.vertex < b.vertex; });
    for (const auto& d : sorted) {
      if (length_sq(d.position) == 0 && length_sq(d.normal) == 0) continue;  // sparse
      asset::MorphDelta md{};
      md.vertex = d.vertex;
      for (int a = 0; a < 3; ++a) {
        md.dpos[a] = asset::to_snorm16(d.position[a] / ps);
        md.dnrm[a] = asset::to_snorm16(d.normal[a] / ns);
      }
      deltas.push_back(md);
    }
    t.delta_count = static_cast<uint32_t>(deltas.size()) - t.first_delta;
    targets.push_back(t);
  }

  std::vector<asset::Submesh> subs;
  for (const SourceSubmesh& s : m.submeshes) subs.push_back({s.first_index, s.index_count, core::StringId{s.material}.value()});

  asset::MeshHeader h{};
  h.vertex_count = vcount;
  h.index_count = static_cast<uint32_t>(m.indices.size());
  h.flags = (skin.empty() ? 0u : asset::kMeshSkinned) | (targets.empty() ? 0u : asset::kMeshMorphs);
  for (int a = 0; a < 3; ++a) {
    h.aabb_min[a] = box.min[a];
    h.aabb_max[a] = box.max[a];
  }
  BlobWriter w(sizeof(h));
  h.positions = w.add(pos);
  h.frames = w.add(frames);
  h.uvs = w.add(uvs);
  h.tangent_w = w.add(tw);
  h.skin = w.add(skin);
  if (vcount > 65535) {
    h.flags |= asset::kMeshIndex32;
    h.indices = w.add(m.indices);
  } else {
    std::vector<uint16_t> idx16(m.indices.begin(), m.indices.end());
    h.indices = w.add(idx16);
  }
  h.submeshes = w.add(subs);
  h.morphs = w.add(targets);
  h.deltas = w.add(deltas);
  w.set_header(&h, sizeof(h));
  return w.finish(asset::AssetType::Mesh, asset::kMeshVersion, source_hash);
}

// ---- Skeleton ----------------------------------------------------------------------------------

Bytes cook_skeleton(const std::vector<SourceJoint>& joints, uint64_t source_hash) {
  std::vector<int16_t> parents;
  std::vector<uint64_t> names;
  std::vector<asset::JointPose> rest;
  std::vector<float> inv;
  std::string text;
  for (const SourceJoint& j : joints) {
    parents.push_back(static_cast<int16_t>(j.parent));
    names.push_back(core::StringId{j.name}.value());
    const Transform& t = j.rest;
    rest.push_back({{t.translation.x, t.translation.y, t.translation.z},
                    {t.rotation.x, t.rotation.y, t.rotation.z, t.rotation.w},
                    {t.scale.x, t.scale.y, t.scale.z}});
    for (int c = 0; c < 4; ++c)
      for (int r = 0; r < 4; ++r) inv.push_back(j.inverse_bind.at(r, c));
    text += j.name;
    text.push_back('\0');
  }
  asset::SkeletonHeader h{};
  h.joint_count = static_cast<uint32_t>(joints.size());
  BlobWriter w(sizeof(h));
  h.parents = w.add(parents);
  h.names = w.add(names);
  h.rest = w.add(rest);
  h.inverse_bind = w.add(inv.data(), 64, joints.size());
  h.name_text = w.add(text.data(), 1, text.size());
  w.set_header(&h, sizeof(h));
  return w.finish(asset::AssetType::Skeleton, asset::kSkeletonVersion, source_hash);
}

// ---- Animation ---------------------------------------------------------------------------------

Bytes cook_anim(const SourceClip& c, uint64_t source_hash) {
  const size_t n = size_t{c.joint_count} * c.frame_count;
  std::vector<int16_t> rot(n * 4);
  std::vector<float> tr(n * 3), sc(n * 3);
  for (size_t i = 0; i < n; ++i) {
    Quat q = normalize(c.frames[i].rotation);
    if (q.w < 0) q = {-q.x, -q.y, -q.z, -q.w};  // canonical hemisphere
    rot[i * 4 + 0] = asset::to_snorm16(q.x);
    rot[i * 4 + 1] = asset::to_snorm16(q.y);
    rot[i * 4 + 2] = asset::to_snorm16(q.z);
    rot[i * 4 + 3] = asset::to_snorm16(q.w);
    for (int a = 0; a < 3; ++a) {
      tr[i * 3 + a] = c.frames[i].translation[a];
      sc[i * 3 + a] = c.frames[i].scale[a];
    }
  }
  asset::AnimHeader h{};
  h.joint_count = c.joint_count;
  h.frame_count = c.frame_count;
  h.sample_rate = c.sample_rate;
  h.duration = c.frame_count > 1 ? static_cast<float>(c.frame_count - 1) / c.sample_rate : 0.0f;
  h.flags = (c.looping ? asset::kAnimLooping : 0u) | (c.root_motion ? asset::kAnimRootMotion : 0u);
  h.skeleton = c.skeleton;
  BlobWriter w(sizeof(h));
  h.rotations = w.add(rot.data(), 8, n);
  h.translations = w.add(tr.data(), 12, n);
  h.scales = w.add(sc.data(), 12, n);
  w.set_header(&h, sizeof(h));
  return w.finish(asset::AssetType::AnimClip, asset::kAnimVersion, source_hash);
}

// ---- Texture -----------------------------------------------------------------------------------

bool cook_texture(const SourceImage& img, asset::TextureKind kind, uint64_t source_hash, Bytes& out, std::string& error) {
  if (img.width == 0 || img.height == 0 || img.rgba.size() != size_t{img.width} * img.height * 4) {
    error = "bad image dimensions";
    return false;
  }
  uint32_t mips = 1;
  while ((std::max(img.width, img.height) >> mips) > 0) ++mips;

  ktxTextureCreateInfo ci{};
  ci.vkFormat = kind == asset::TextureKind::Color ? 43u /*VK_FORMAT_R8G8B8A8_SRGB*/ : 37u /*VK_FORMAT_R8G8B8A8_UNORM*/;
  ci.baseWidth = img.width;
  ci.baseHeight = img.height;
  ci.baseDepth = 1;
  ci.numDimensions = 2;
  ci.numLevels = mips;
  ci.numLayers = 1;
  ci.numFaces = 1;
  ci.generateMipmaps = KTX_FALSE;
  ktxTexture2* tex = nullptr;
  if (ktxTexture2_Create(&ci, KTX_TEXTURE_CREATE_ALLOC_STORAGE, &tex) != KTX_SUCCESS) {
    error = "ktxTexture2_Create failed";
    return false;
  }
  // Box-filtered mip chain (sRGB-unaware for now; good enough for M3, revisit with the material pipeline).
  std::vector<uint8_t> level = img.rgba;
  uint32_t w = img.width, h = img.height;
  for (uint32_t m = 0; m < mips; ++m) {
    ktxTexture_SetImageFromMemory(ktxTexture(tex), m, 0, 0, level.data(), level.size());
    if (m + 1 == mips) break;
    const uint32_t nw = std::max(1u, w / 2), nh = std::max(1u, h / 2);
    std::vector<uint8_t> next(size_t{nw} * nh * 4);
    for (uint32_t y = 0; y < nh; ++y)
      for (uint32_t x = 0; x < nw; ++x)
        for (int c = 0; c < 4; ++c) {
          const uint32_t x0 = std::min(x * 2, w - 1), x1 = std::min(x * 2 + 1, w - 1);
          const uint32_t y0 = std::min(y * 2, h - 1), y1 = std::min(y * 2 + 1, h - 1);
          const uint32_t sum = level[(y0 * w + x0) * 4 + c] + level[(y0 * w + x1) * 4 + c] + level[(y1 * w + x0) * 4 + c] +
                               level[(y1 * w + x1) * 4 + c];
          next[(size_t{y} * nw + x) * 4 + c] = static_cast<uint8_t>((sum + 2) / 4);
        }
    level.swap(next);
    w = nw;
    h = nh;
  }
  ktxBasisParams params{};
  params.structSize = sizeof(params);
  params.uastc = kind != asset::TextureKind::Color ? KTX_TRUE : KTX_FALSE;
  params.threadCount = 1;  // deterministic output
  params.qualityLevel = 128;
  params.compressionLevel = 2;
  if (ktxTexture2_CompressBasisEx(tex, &params) != KTX_SUCCESS) {
    ktxTexture_Destroy(ktxTexture(tex));
    error = "Basis compression failed";
    return false;
  }
  ktx_uint8_t* bytes = nullptr;
  ktx_size_t size = 0;
  const KTX_error_code wr = ktxTexture_WriteToMemory(ktxTexture(tex), &bytes, &size);
  ktxTexture_Destroy(ktxTexture(tex));
  if (wr != KTX_SUCCESS) {
    error = "KTX2 write failed";
    return false;
  }
  asset::TextureHeader th{};
  th.width = img.width;
  th.height = img.height;
  th.mip_count = mips;
  th.kind = kind;
  BlobWriter bw(sizeof(th));
  th.ktx2 = bw.add(bytes, 1, size);
  bw.set_header(&th, sizeof(th));
  std::free(bytes);
  out = bw.finish(asset::AssetType::Texture, asset::kTextureVersion, source_hash);
  return true;
}

// ---- Index -------------------------------------------------------------------------------------

Bytes cook_index(std::vector<IndexItem> items) {
  std::vector<asset::IndexEntry> entries;
  std::string text;
  for (const IndexItem& it : items) {
    entries.push_back({asset::AssetId::from_path(it.path).value, it.type, static_cast<uint32_t>(text.size()), it.size,
                       it.content_hash});
    text += it.path;
    text.push_back('\0');
  }
  std::sort(entries.begin(), entries.end(), [](const auto& a, const auto& b) { return a.id < b.id; });
  asset::IndexHeader h{};
  h.entry_count = static_cast<uint32_t>(entries.size());
  BlobWriter w(sizeof(h));
  h.entries = w.add(entries);
  h.path_text = w.add(text.data(), 1, text.size());
  w.set_header(&h, sizeof(h));
  return w.finish(asset::AssetType::Index, asset::kIndexVersion, 0);
}

}  // namespace kiln::cook
