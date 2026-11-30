#include "scenes.h"

#include <kiln/asset/views.h>
#include <kiln/core/file.h>
#include <kiln/rhi/uploader.h>

#include <cmath>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace kiln::sandbox {

using namespace math;

namespace {

// Must match shaders/mesh.hlsli (scalar layout).
struct GpuVertex {
  float position[3];
  float normal[3];
  float uv[2];
};
static_assert(sizeof(GpuVertex) == 32);
struct GpuInstance {
  float offset[3];
  float roughness;
  float rotation[4];
  float scale[3];
  float metallic;
  float base_color[3];
  uint32_t texture;
  float uv_scale;
  uint32_t normal_texture;  // lit.ps: tangent-space normal map
  uint32_t rough_texture;   // lit.ps: roughness map (R)
  uint32_t material;        // lit.ps: 0 default, 1 skin, 2 cloth
};
static_assert(sizeof(GpuInstance) == 80);  // shaders/mesh.hlsli stride
struct MeshPush {
  float view_proj[16];
  uint64_t vertices;
  uint64_t instances;
  float camera_pos[3];
  uint32_t sampler_index;
  float sun_dir[3];
  float exposure;
  uint64_t frame;  // lit.ps FrameData address (0 for mesh.ps)
};
static_assert(sizeof(MeshPush) <= rhi::BindlessHeap::kPushConstantBytes);
static_assert(offsetof(MeshPush, vertices) == 64 && offsetof(MeshPush, camera_pos) == 80 && offsetof(MeshPush, sun_dir) == 96);

GpuInstance make_instance(Vec3 offset, Quat rotation, Vec3 scale, Vec3 color, float roughness, float metallic,
                          uint32_t texture = rhi::kInvalidBindless, float uv_scale = 1.0f,
                          uint32_t normal_texture = rhi::kInvalidBindless, uint32_t rough_texture = rhi::kInvalidBindless,
                          uint32_t material = 0) {
  GpuInstance g{};
  g.normal_texture = normal_texture;
  g.rough_texture = rough_texture;
  g.material = material;
  g.offset[0] = offset.x, g.offset[1] = offset.y, g.offset[2] = offset.z;
  g.rotation[0] = rotation.x, g.rotation[1] = rotation.y, g.rotation[2] = rotation.z, g.rotation[3] = rotation.w;
  g.scale[0] = scale.x, g.scale[1] = scale.y, g.scale[2] = scale.z;
  g.base_color[0] = color.x, g.base_color[1] = color.y, g.base_color[2] = color.z;
  g.roughness = roughness;
  g.metallic = metallic;
  g.texture = texture;
  g.uv_scale = uv_scale;
  return g;
}

void add_vertex(core::Array<GpuVertex>& out, Vec3 p, Vec3 n, float u, float v) {
  out.push_back({{p.x, p.y, p.z}, {n.x, n.y, n.z}, {u, v}});
}

// Capsule along Y (core from -half_height to +half_height, plus radius); half_height 0 = sphere.
// Counter-clockwise outward faces. Vertices are relative to the draw (indices start at 0).
void build_capsule(float radius, float half_height, uint32_t rings, uint32_t segments, core::Array<GpuVertex>& v,
                   core::Array<uint32_t>& idx) {
  const uint32_t base = static_cast<uint32_t>(v.size());
  const uint32_t first = static_cast<uint32_t>(idx.size());
  for (uint32_t r = 0; r <= rings; ++r) {
    const float theta = kPi * static_cast<float>(r) / static_cast<float>(rings);
    const float shift = r <= rings / 2 ? half_height : -half_height;  // top hemisphere up, bottom down
    for (uint32_t s = 0; s <= segments; ++s) {
      const float phi = kTwoPi * static_cast<float>(s) / static_cast<float>(segments);
      const Vec3 n{std::sin(theta) * std::cos(phi), std::cos(theta), -std::sin(theta) * std::sin(phi)};
      add_vertex(v, n * radius + Vec3{0, shift, 0}, n, static_cast<float>(s) / static_cast<float>(segments),
                 static_cast<float>(r) / static_cast<float>(rings));
    }
  }
  for (uint32_t r = 0; r < rings; ++r)
    for (uint32_t s = 0; s < segments; ++s) {
      const uint32_t a = r * (segments + 1) + s, b = a + segments + 1;
      idx.push_back(a), idx.push_back(b), idx.push_back(a + 1);
      idx.push_back(a + 1), idx.push_back(b), idx.push_back(b + 1);
    }
  (void)base, (void)first;
}

// Box with rounded-looking normals off (flat faces), half extents `h`.
void build_box(Vec3 h, core::Array<GpuVertex>& v, core::Array<uint32_t>& idx) {
  const Vec3 normals[6] = {{1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1}};
  for (const Vec3& n : normals) {
    const Vec3 t = std::fabs(n.y) > 0.5f ? Vec3{1, 0, 0} : Vec3{0, 1, 0};
    const Vec3 b = cross(n, t);
    const uint32_t start = static_cast<uint32_t>(v.size());
    const float su[4] = {-1, 1, 1, -1}, sv[4] = {-1, -1, 1, 1};
    for (int i = 0; i < 4; ++i) {
      const Vec3 p = n + t * su[i] + b * sv[i];
      add_vertex(v, {p.x * h.x, p.y * h.y, p.z * h.z}, n, su[i] * 0.5f + 0.5f, sv[i] * 0.5f + 0.5f);
    }
    // t x b = n for this basis, so (0,1,2) is counter-clockwise seen from outside.
    const uint32_t q[6] = {0, 1, 2, 0, 2, 3};
    for (uint32_t i : q) idx.push_back(start + i);
  }
}

void build_plane(float half, core::Array<GpuVertex>& v, core::Array<uint32_t>& idx) {
  const Vec3 up{0, 1, 0};
  add_vertex(v, {-half, 0, -half}, up, 0, 0);
  add_vertex(v, {-half, 0, half}, up, 0, 1);
  add_vertex(v, {half, 0, half}, up, 1, 1);
  add_vertex(v, {half, 0, -half}, up, 1, 0);
  const uint32_t q[6] = {0, 1, 2, 0, 2, 3};
  for (uint32_t i : q) idx.push_back(i);
}

// Decodes a cooked mesh into the sandbox vertex layout (the real renderer decodes on the GPU, M5+).
bool load_cooked_mesh(const char* path, core::Array<GpuVertex>& v, core::Array<uint32_t>& idx, Vec3& size, Vec3& center) {
  core::Blob blob;
  if (core::read_file(path, core::default_allocator(), blob) != core::FileError::None) {
    KILN_LOG_ERROR("sandbox", "mesh %s: cannot read", path);
    return false;
  }
  asset::MeshView mesh;
  if (!mesh.open(blob.data(), blob.size())) {
    KILN_LOG_ERROR("sandbox", "mesh %s: not a valid cooked mesh", path);
    return false;
  }
  const bool has_uv = !mesh.uvs().empty();
  for (uint32_t i = 0; i < mesh.vertex_count(); ++i) {
    const Vec2 uv = has_uv ? mesh.uv(i) : Vec2{0, 0};
    add_vertex(v, mesh.position(i), mesh.normal(i), uv.x, uv.y);
  }
  for (uint32_t i = 0; i < mesh.index_count(); ++i) idx.push_back(mesh.index(i));
  const asset::MeshHeader& h = mesh.header();
  size = {h.aabb_max[0] - h.aabb_min[0], h.aabb_max[1] - h.aabb_min[1], h.aabb_max[2] - h.aabb_min[2]};
  center = {0.5f * (h.aabb_max[0] + h.aabb_min[0]), h.aabb_min[1], 0.5f * (h.aabb_max[2] + h.aabb_min[2])};
  return true;
}

// Accumulates per-draw geometry into one vertex/index buffer pair. Each draw's indices are relative
// to its own vertex range; the shader gets that range's device address.
struct GeometryBuilder {
  core::Array<GpuVertex> verts;
  core::Array<uint32_t> idx;
  uint32_t v0 = 0, i0 = 0;
  void begin() {
    v0 = static_cast<uint32_t>(verts.size());
    i0 = static_cast<uint32_t>(idx.size());
  }
  // Re-bases helper output that used absolute vertex numbers: not needed (builders emit relative).
  uint32_t index_count() const { return static_cast<uint32_t>(idx.size()) - i0; }
};

}  // namespace

bool parse_scene(std::string_view name, SceneKind& out) {
  if (name == "clear") out = SceneKind::Clear;
  else if (name == "triangle") out = SceneKind::Triangle;
  else if (name == "pbr") out = SceneKind::Pbr;
  else if (name == "character") out = SceneKind::Character;
  else if (name == "body") out = SceneKind::Body;
  else if (name == "creator") out = SceneKind::Creator;
  else return false;
  return true;
}

bool Scene::load_shader_pair(const char* name, rhi::ShaderBytes* vs, rhi::ShaderBytes* ps) {
  char path[600];
  std::snprintf(path, sizeof(path), "%s/%s.vs.spv", shader_dir_, name);
  if (!rhi::load_spirv(path, vs_code_)) return false;
  std::snprintf(path, sizeof(path), "%s/%s.ps.spv", shader_dir_, name);
  if (!rhi::load_spirv(path, ps_code_)) return false;
  *vs = rhi::shader_bytes(vs_code_);
  *ps = rhi::shader_bytes(ps_code_);
  return true;
}

bool Scene::init(const SceneInit& init, SceneKind kind) {
  device_ = init.device;
  bindless_ = init.bindless;
  character_ = init.character;
  creator_ = init.creator;
  gpu_ = init.gpu;
  body_mesh_ = init.body_mesh;
  body_texture_ = init.body_texture;
  kind_ = kind;
  shader_dir_ = init.shader_dir != nullptr ? init.shader_dir : ".";
  if (kind == SceneKind::Clear) return true;
  if (kind == SceneKind::Character && character_ == nullptr) return false;
  if (kind == SceneKind::Body && gpu_ == nullptr) return false;
  if (kind == SceneKind::Creator && (gpu_ == nullptr || creator_ == nullptr)) return false;
  rhi::GraphicsPipelineDesc pd;
  pd.color_format = init.color_format;
  if (kind == SceneKind::Triangle) {
    if (!load_shader_pair("triangle", &pd.vs, &pd.ps)) return false;
    pd.cull = VK_CULL_MODE_NONE;
    pd.name = "triangle";
  } else {
    if (!load_shader_pair("mesh", &pd.vs, &pd.ps)) return false;
    if (kind == SceneKind::Creator) {  // the lit pass (M9): same vertex shader, lit.ps
      char path[600];
      std::snprintf(path, sizeof(path), "%s/lit.ps.spv", shader_dir_);
      if (!rhi::load_spirv(path, ps_code_)) return false;
      pd.ps = rhi::shader_bytes(ps_code_);
      if (!init_lighting(init.hdri_dir)) return false;
    }
    pd.depth_format = init.depth_format;
    pd.depth_test = pd.depth_write = true;
    pd.name = "pbr mesh";
    if (!build_meshes(init)) return false;
  }
  pipeline_ = rhi::create_graphics_pipeline(*device_, bindless_->layout(), pd, init.cache);
  if (pipeline_ != VK_NULL_HANDLE && kind == SceneKind::Creator) {  // hair cards (M10): two-sided, two passes
    char path[600];
    std::snprintf(path, sizeof(path), "%s/hair.ps.spv", shader_dir_);
    if (!rhi::load_spirv(path, hair_ps_code_)) return false;
    rhi::GraphicsPipelineDesc hd = pd;
    hd.ps = rhi::shader_bytes(hair_ps_code_);
    hd.cull = VK_CULL_MODE_NONE;
    hd.name = "hair cards";
    hair_pipeline_ = rhi::create_graphics_pipeline(*device_, bindless_->layout(), hd, init.cache);
    hd.depth_write = false;
    hd.blend = rhi::BlendMode::Alpha;
    hd.name = "hair fringe";
    hair_blend_pipeline_ = rhi::create_graphics_pipeline(*device_, bindless_->layout(), hd, init.cache);
    if (hair_pipeline_ == VK_NULL_HANDLE || hair_blend_pipeline_ == VK_NULL_HANDLE) return false;
  }
  return pipeline_ != VK_NULL_HANDLE;
}

bool Scene::build_meshes(const SceneInit& init) {
  GeometryBuilder g;
  core::Array<GpuInstance> inst;
  auto add_draw = [&](uint32_t first_instance, uint32_t instance_count, bool dynamic) {
    draws_[draw_count_++] = {g.i0, g.index_count(), g.v0 * 32u, first_instance, instance_count, dynamic};
  };
  const Quat id = Quat::identity();

  // Ground: a large plane with the checker texture from the bindless heap (every scene with depth).
  {
    constexpr uint32_t kSize = 256;
    core::Array<uint8_t> px;
    px.resize(kSize * kSize * 4);
    for (uint32_t y = 0; y < kSize; ++y)
      for (uint32_t x = 0; x < kSize; ++x) {
        const bool a = ((x / 32) + (y / 32)) % 2 == 0;
        uint8_t* p = &px[(y * kSize + x) * 4];
        p[0] = a ? 200 : 60, p[1] = a ? 200 : 64, p[2] = a ? 196 : 70, p[3] = 255;
      }
    if (!rhi::create_image_2d(*device_, kSize, kSize, VK_FORMAT_R8G8B8A8_SRGB,
                              VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT, checker_))
      return false;
    rhi::Uploader up;
    if (!up.init(*device_, 1u << 20) || !up.upload_image(checker_, px.data(), px.size()) || !up.flush()) return false;
    checker_index_ = bindless_->add_sampled_image(checker_.view);
    g.begin();
    build_plane(1.0f, g.verts, g.idx);
    const float half = kind_ == SceneKind::Pbr ? 4.0f : 10.0f;
    add_draw(static_cast<uint32_t>(inst.size()), 1, false);
    inst.push_back(make_instance({0, 0, 0}, id, {half, 1, half}, {1, 1, 1}, 0.7f, 0.0f, checker_index_, kind_ == SceneKind::Pbr ? 8.0f : half * 0.5f));
  }

  if (kind_ == SceneKind::Pbr) {
    // Sphere grid: roughness across; dielectric red plastic (bottom row), copper-like metal (top row).
    g.begin();
    build_capsule(1.0f, 0.0f, 32, 48, g.verts, g.idx);
    add_draw(static_cast<uint32_t>(inst.size()), 10, false);
    for (int row = 0; row < 2; ++row)
      for (int col = 0; col < 5; ++col) {
        const Vec3 pos{-1.6f + 0.8f * static_cast<float>(col), 0.55f + 0.8f * static_cast<float>(row), 0.0f};
        const Vec3 color = row == 1 ? Vec3{0.95f, 0.64f, 0.54f} : Vec3{0.70f, 0.08f, 0.06f};
        inst.push_back(make_instance(pos, id, {0.32f, 0.32f, 0.32f}, color, 0.08f + 0.23f * static_cast<float>(col),
                                     row == 1 ? 1.0f : 0.0f));
      }
    // The cooked test mesh (glTF -> cooker -> .kmesh), in front of the spheres.
    if (init.mesh_path != nullptr && init.mesh_path[0] != '\0') {
      g.begin();
      Vec3 size{1, 1, 1}, center{0, 0, 0};
      if (!load_cooked_mesh(init.mesh_path, g.verts, g.idx, size, center)) return false;
      const float s = 0.7f / max(size.x, max(size.y, size.z));
      add_draw(static_cast<uint32_t>(inst.size()), 1, false);
      inst.push_back(make_instance(Vec3{0, 0, 0.9f} - center * s, id, {s, s, s}, {0.85f, 0.85f, 0.8f}, 0.35f, 0.0f));
    }
  } else if (kind_ == SceneKind::Body || kind_ == SceneKind::Creator) {
    // The body: one instance in the per-frame buffer (its texture index can change on hot reload),
    // plus one per worn garment in the creator scene.
    dynamic_count_ = kind_ == SceneKind::Creator ? 1 + CreatorPreview::kMaxGarments + 2 * CreatorPreview::kMaxParts : 1;
    if (!rhi::create_buffer(*device_, size_t{kSlots} * dynamic_count_ * sizeof(GpuInstance),
                            VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT,
                            rhi::MemoryUsage::Upload, dynamic_))
      return false;
  } else if (kind_ == SceneKind::Character) {
    // One mesh per body part, sized exactly like its physics shape; poses come every frame.
    dynamic_count_ = character_->part_count();
    for (uint32_t p = 0; p < dynamic_count_; ++p) {
      const physics::ShapeDesc& sh = character_->part_shape(p);
      g.begin();
      if (sh.type == physics::ShapeType::Box) build_box(sh.half_extents, g.verts, g.idx);
      else build_capsule(sh.radius, sh.type == physics::ShapeType::Capsule ? sh.half_height : 0.0f, 16, 24, g.verts, g.idx);
      add_draw(p, 1, true);
    }
    const size_t bytes = size_t{kSlots} * dynamic_count_ * sizeof(GpuInstance);
    if (!rhi::create_buffer(*device_, bytes, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT,
                            rhi::MemoryUsage::Upload, dynamic_))
      return false;
    update(0), update(1);
  }

  const VkBufferUsageFlags storage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT |
                                     VK_BUFFER_USAGE_TRANSFER_DST_BIT;
  const size_t vbytes = g.verts.size() * sizeof(GpuVertex), ibytes = g.idx.size() * 4, nbytes = inst.size() * sizeof(GpuInstance);
  if (!rhi::create_buffer(*device_, vbytes, storage, rhi::MemoryUsage::GpuOnly, vertices_) ||
      !rhi::create_buffer(*device_, ibytes, VK_BUFFER_USAGE_INDEX_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                          rhi::MemoryUsage::GpuOnly, indices_) ||
      !rhi::create_buffer(*device_, nbytes, storage, rhi::MemoryUsage::GpuOnly, instances_))
    return false;
  rhi::Uploader up;
  if (!up.init(*device_, 16u << 20)) return false;
  return up.upload_buffer(vertices_.buffer, 0, g.verts.data(), vbytes) && up.upload_buffer(indices_.buffer, 0, g.idx.data(), ibytes) &&
         up.upload_buffer(instances_.buffer, 0, inst.data(), nbytes) && up.flush();
}

namespace {
struct LitFrame {  // must match FrameData in shaders/lit.ps.hlsl
  float sh[9][4];
  uint32_t env_texture, env_levels;
  float env_intensity, key_intensity;
  float key_dir[3], pad0;
  float key_color[3], pad1;
  float light_view_proj[16];
  uint32_t shadow_texture;
  float shadow_bias, shadow_texel, pad2;
};
static_assert(sizeof(LitFrame) == 272);

// Orthographic key-light matrix around the character (feet at y = 0, about 2 m tall): x, y in -1..1
// over a 1.4 m radius, z in 0..1 (Vulkan clip), column-major.
Mat4 light_matrix(Vec3 to_light) {
  const Vec3 center{0.0f, 0.95f, 0.0f};
  const float radius = 1.4f, range = 8.0f;
  const Vec3 fwd = normalize(-to_light);  // the light looks along -to_light
  const Vec3 up0 = std::fabs(fwd.y) > 0.95f ? Vec3{0, 0, 1} : Vec3{0, 1, 0};
  const Vec3 right = normalize(cross(fwd, up0));
  const Vec3 up = cross(right, fwd);
  const Vec3 eye = center - fwd * (range * 0.5f);
  Mat4 m = Mat4::identity();
  // Rows: x = right / r, y = up / r, z = fwd / range (shifted so the eye is at 0).
  const Vec3 rows[3] = {right / radius, up / radius, fwd / range};
  const float offs[3] = {-dot(right, center) / radius, -dot(up, center) / radius, -dot(fwd, eye) / range};
  for (int r = 0; r < 3; ++r) {
    m.cols[0][r] = rows[r].x;
    m.cols[1][r] = rows[r].y;
    m.cols[2][r] = rows[r].z;
    m.cols[3][r] = offs[r];
  }
  m.cols[0][3] = 0, m.cols[1][3] = 0, m.cols[2][3] = 0, m.cols[3][3] = 1;
  return m;
}
const char* const kHdri[] = {"studio_small_09_2k.hdr", "wide_street_01_2k.hdr", "hansaplatz_2k.hdr"};
}  // namespace

bool Scene::init_lighting(const char* hdri_dir) {
  for (uint32_t p = 0; p < static_cast<uint32_t>(LightPreset::Count); ++p) {
    char path[700];
    std::snprintf(path, sizeof(path), "%s/%s", hdri_dir ? hdri_dir : ".", kHdri[p]);
    core::Array<float> rgb;
    uint32_t w = 0, h = 0;
    render::EnvironmentData data;
    // Portrait lighting for the review shots: the brightest light ~40 degrees to the camera's side
    // of the character's front (the creator camera sits at +X, +Z).
    const float key_azimuth = 0.7f;
    if (!render::load_radiance_hdr(path, rgb, w, h) ||
        !render::prefilter_environment(rgb.data(), w, h, 256, 6, data, &key_azimuth) ||
        !render::upload_environment(*device_, *bindless_, data, envs_[p])) {
      KILN_LOG_ERROR("sandbox", "lighting preset %u: cannot load %s (fetch: python -I tools/scripts/fetch_hdris.py)", p, path);
      return false;
    }
  }
  if (!rhi::create_buffer(*device_, sizeof(LitFrame), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT,
                          rhi::MemoryUsage::Upload, frame_data_))
    return false;
  // Shadow map + depth-only pipeline (same vertex shader, no pixel shader).
  if (!rhi::create_image_2d(*device_, kShadowSize, kShadowSize, VK_FORMAT_D32_SFLOAT,
                            VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT, shadow_))
    return false;
  shadow_index_ = bindless_->add_sampled_image(shadow_.view);
  {
    char path[600];
    std::snprintf(path, sizeof(path), "%s/mesh.vs.spv", shader_dir_);
    if (!rhi::load_spirv(path, shadow_vs_code_)) return false;
    rhi::GraphicsPipelineDesc sd;
    sd.vs = rhi::shader_bytes(shadow_vs_code_);
    sd.depth_format = VK_FORMAT_D32_SFLOAT;
    sd.depth_test = sd.depth_write = true;
    sd.depth_compare = VK_COMPARE_OP_LESS;
    sd.cull = VK_CULL_MODE_NONE;
    sd.name = "shadow depth";
    shadow_pipeline_ = rhi::create_graphics_pipeline(*device_, bindless_->layout(), sd);
    if (shadow_pipeline_ == VK_NULL_HANDLE) return false;
    std::snprintf(path, sizeof(path), "%s/shadow_alpha.ps.spv", shader_dir_);
    if (!rhi::load_spirv(path, shadow_ps_code_)) return false;
    sd.ps = rhi::shader_bytes(shadow_ps_code_);
    sd.name = "shadow depth (alpha-tested)";
    shadow_alpha_pipeline_ = rhi::create_graphics_pipeline(*device_, bindless_->layout(), sd);
    if (shadow_alpha_pipeline_ == VK_NULL_HANDLE) return false;
  }
  set_light(LightPreset::Studio);
  return true;
}

void Scene::set_light(LightPreset preset) {
  if (frame_data_.mapped == nullptr) return;
  light_ = preset;
  const render::Environment& e = envs_[static_cast<uint32_t>(preset)];
  LitFrame f{};
  for (int k = 0; k < 9; ++k)
    for (int c = 0; c < 3; ++c) f.sh[k][c] = e.sh[k][c];
  f.env_texture = e.index;
  f.env_levels = e.levels;
  f.env_intensity = 1.0f;
  // Key light: the HDRI's brightest direction. Its radiance times a small solid angle is the
  // irradiance it adds on top of the (blurred) image-based light.
  const Vec3 kc = e.sun_radiance * 0.004f;
  const float kmax = max(kc.x, max(kc.y, kc.z));
  f.key_intensity = kmax;
  const Vec3 col = kmax > 0 ? kc / kmax : Vec3{1, 1, 1};
  f.key_dir[0] = e.sun_direction.x, f.key_dir[1] = e.sun_direction.y, f.key_dir[2] = e.sun_direction.z;
  f.key_color[0] = col.x, f.key_color[1] = col.y, f.key_color[2] = col.z;
  light_view_proj_ = light_matrix(e.sun_direction);
  std::memcpy(f.light_view_proj, &light_view_proj_, sizeof(f.light_view_proj));
  f.shadow_texture = shadow_index_;
  f.shadow_bias = 0.0008f;
  f.shadow_texel = 1.0f / static_cast<float>(kShadowSize);
  std::memcpy(frame_data_.mapped, &f, sizeof(f));
  rhi::flush_buffer(*device_, frame_data_);
  exposure_ = preset == LightPreset::Studio ? 1.2f : preset == LightPreset::Daylight ? 0.35f : 1.1f;
}

void Scene::update(uint32_t slot) {
  if (dynamic_.mapped == nullptr) return;
  slot_ = slot % kSlots;
  if (kind_ == SceneKind::Body || kind_ == SceneKind::Creator) {
    const render::GpuMesh* m = kind_ == SceneKind::Body ? gpu_->mesh(body_mesh_) : nullptr;
    const uint32_t tex = gpu_->texture(body_texture_);
    const float lift = kind_ == SceneKind::Creator ? creator_->floor_offset() : m != nullptr ? -m->aabb_min.y : 0.0f;  // feet on the ground
    auto* out = static_cast<GpuInstance*>(dynamic_.mapped) + size_t{slot_} * dynamic_count_;
    if (kind_ == SceneKind::Creator)
      for (uint32_t g = 0; g < creator_->garment_count(); ++g) {
        const CreatorPreview::GarmentDraw d = creator_->garment_draw(g);
        const uint32_t ftex = d.texture[0] ? gpu_->texture(asset::AssetId::from_path(d.texture)) : rhi::kInvalidBindless;
        const uint32_t ntex = d.normal_map[0] ? gpu_->texture(asset::AssetId::from_path(d.normal_map)) : rhi::kInvalidBindless;
        const uint32_t rtex = d.rough_map[0] ? gpu_->texture(asset::AssetId::from_path(d.rough_map)) : rhi::kInvalidBindless;
        out[1 + g] = make_instance({0, lift, 0}, Quat::identity(), {1, 1, 1}, {d.color[0], d.color[1], d.color[2]},
                                   d.roughness, 0.0f, ftex, ftex != rhi::kInvalidBindless ? d.uv_scale : 1.0f, ntex, rtex, 2);
      }
    if (kind_ == SceneKind::Creator)
      for (uint32_t i = 0; i < creator_->part_count(); ++i) {
        const CreatorPreview::GarmentDraw d = creator_->part_draw(i);
        const uint32_t ptex = d.texture[0] ? gpu_->texture(asset::AssetId::from_path(d.texture)) : rhi::kInvalidBindless;
        // Two instances per part: hair cards draw an alpha-tested pass (material 3) and a blended
        // fringe pass (material 4).
        for (uint32_t pass = 0; pass < 2; ++pass)
          out[1 + CreatorPreview::kMaxGarments + 2 * i + pass] =
              make_instance({0, lift, 0}, Quat::identity(), {1, 1, 1}, {d.color[0], d.color[1], d.color[2]}, d.roughness, 0.0f,
                            ptex, 1.0f, rhi::kInvalidBindless, rhi::kInvalidBindless, d.material + (d.material == 3 ? pass : 0));
      }
    // Untextured until the skin streams in: a neutral clay colour.
    Vec3 color = tex != rhi::kInvalidBindless ? Vec3{1, 1, 1} : Vec3{0.7f, 0.66f, 0.62f};
    uint32_t material = 0;
    if (kind_ == SceneKind::Creator) {  // skin: the DNA's tone model colour; the texture adds detail only
      const math::Vec3 tone = creator_->skin_tone();
      color = tone;
      material = 1;
    }
    *out = make_instance({0, lift, 0}, Quat::identity(), {1, 1, 1}, color, kind_ == SceneKind::Creator ? 0.5f : 0.55f, 0.0f,
                         tex, 1.0f, rhi::kInvalidBindless, rhi::kInvalidBindless, material);
    rhi::flush_buffer(*device_, dynamic_);
    return;
  }
  if (kind_ != SceneKind::Character) return;
  auto* out = static_cast<GpuInstance*>(dynamic_.mapped) + size_t{slot_} * dynamic_count_;
  for (uint32_t p = 0; p < dynamic_count_; ++p) {
    Transform t;
    character_->part_pose(p, t);
    // Mannequin clay; head and hands slightly lighter so the pose reads clearly.
    const bool light = p == 3 || p == 6 || p == 9;
    const Vec3 color = light ? Vec3{0.80f, 0.74f, 0.68f} : Vec3{0.62f, 0.60f, 0.58f};
    out[p] = make_instance(t.translation, t.rotation, {1, 1, 1}, color, 0.55f, 0.0f);
  }
  rhi::flush_buffer(*device_, dynamic_);
}

void Scene::draw_shadow(VkCommandBuffer cmd) const {
  if (shadow_pipeline_ == VK_NULL_HANDLE || kind_ != SceneKind::Creator) return;
  const VkViewport vp{0.0f, 0.0f, static_cast<float>(kShadowSize), static_cast<float>(kShadowSize), 0.0f, 1.0f};
  const VkRect2D scissor{{0, 0}, {kShadowSize, kShadowSize}};
  vkCmdSetViewport(cmd, 0, 1, &vp);
  vkCmdSetScissor(cmd, 0, 1, &scissor);
  vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, shadow_pipeline_);
  MeshPush push{};
  std::memcpy(push.view_proj, &light_view_proj_, sizeof(push.view_proj));
  push.sampler_index = bindless_->default_sampler(rhi::BindlessHeap::kAnisoRepeat);
  const VkDeviceAddress dynamic_base = dynamic_.address + VkDeviceAddress{slot_} * dynamic_count_ * sizeof(GpuInstance);
  push.vertices = creator_->vertices();
  push.instances = dynamic_base;
  vkCmdPushConstants(cmd, bindless_->layout(), VK_SHADER_STAGE_ALL, 0, sizeof(push), &push);
  vkCmdBindIndexBuffer(cmd, creator_->index_buffer(), 0, VK_INDEX_TYPE_UINT32);
  vkCmdDrawIndexed(cmd, creator_->index_count(), 1, 0, 0, 0);
  for (uint32_t g = 0; g < creator_->garment_count(); ++g) {
    const CreatorPreview::GarmentDraw d = creator_->garment_draw(g);
    if (d.index_count == 0) continue;
    push.vertices = d.vertices;
    push.instances = dynamic_base + VkDeviceAddress{1 + g} * sizeof(GpuInstance);
    vkCmdPushConstants(cmd, bindless_->layout(), VK_SHADER_STAGE_ALL, 0, sizeof(push), &push);
    vkCmdBindIndexBuffer(cmd, d.indices, 0, VK_INDEX_TYPE_UINT32);
    vkCmdDrawIndexed(cmd, d.index_count, 1, 0, 0, 0);
  }
  // Hair cards, brows, lashes: alpha-tested (the opaque-pass instance, material 3).
  vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, shadow_alpha_pipeline_);
  for (uint32_t i = 0; i < creator_->part_count(); ++i) {
    const CreatorPreview::GarmentDraw d = creator_->part_draw(i);
    if (d.material != 3 || d.index_count == 0) continue;
    push.vertices = d.vertices;
    push.instances = dynamic_base + VkDeviceAddress{1 + CreatorPreview::kMaxGarments + 2 * i} * sizeof(GpuInstance);
    vkCmdPushConstants(cmd, bindless_->layout(), VK_SHADER_STAGE_ALL, 0, sizeof(push), &push);
    vkCmdBindIndexBuffer(cmd, d.indices, 0, VK_INDEX_TYPE_UINT32);
    vkCmdDrawIndexed(cmd, d.index_count, 1, 0, 0, 0);
  }
}

void Scene::frame_camera(render::Camera& camera) const {
  if (kind_ == SceneKind::Pbr) {
    camera.position = {0.0f, 1.55f, 3.4f};
    camera.look_at({0.0f, 0.75f, 0.0f});
  } else if (kind_ == SceneKind::Body || kind_ == SceneKind::Creator) {
    camera.position = {0.9f, 1.25f, 2.4f};
    camera.look_at({0.0f, 0.95f, 0.0f});
  } else if (kind_ == SceneKind::Character) {
    camera.position = {2.6f, 1.5f, 3.2f};
    camera.look_at({0.0f, 0.85f, 0.6f});
  }
}

void Scene::draw(VkCommandBuffer cmd, VkExtent2D extent, const render::Camera& camera) const {
  if (pipeline_ == VK_NULL_HANDLE) return;
  // Negative-height viewport: +Y up in clip space, like the math library's projection.
  const VkViewport vp{0.0f, static_cast<float>(extent.height), static_cast<float>(extent.width),
                      -static_cast<float>(extent.height), 0.0f, 1.0f};
  const VkRect2D scissor{{0, 0}, extent};
  vkCmdSetViewport(cmd, 0, 1, &vp);
  vkCmdSetScissor(cmd, 0, 1, &scissor);
  vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline_);
  if (kind_ == SceneKind::Triangle) {
    vkCmdDraw(cmd, 3, 1, 0, 0);
    return;
  }
  const float aspect = static_cast<float>(extent.width) / static_cast<float>(extent.height > 0 ? extent.height : 1u);
  const Mat4 vpm = camera.projection(aspect) * camera.view();
  MeshPush push{};
  std::memcpy(push.view_proj, &vpm, sizeof(push.view_proj));
  push.camera_pos[0] = camera.position.x, push.camera_pos[1] = camera.position.y, push.camera_pos[2] = camera.position.z;
  push.sampler_index = bindless_->default_sampler(rhi::BindlessHeap::kAnisoRepeat);
  const Vec3 sun = normalize(Vec3{0.45f, 0.8f, 0.35f});
  push.sun_dir[0] = sun.x, push.sun_dir[1] = sun.y, push.sun_dir[2] = sun.z;
  push.exposure = kind_ == SceneKind::Creator ? exposure_ : 1.0f;
  push.frame = kind_ == SceneKind::Creator ? frame_data_.address : 0;
  vkCmdBindIndexBuffer(cmd, indices_.buffer, 0, VK_INDEX_TYPE_UINT32);
  const VkDeviceAddress dynamic_base = dynamic_.address + VkDeviceAddress{slot_} * dynamic_count_ * sizeof(GpuInstance);
  for (uint32_t d = 0; d < draw_count_; ++d) {
    push.vertices = vertices_.address + draws_[d].vertex_offset_bytes;
    push.instances = draws_[d].dynamic ? dynamic_base : instances_.address;
    vkCmdPushConstants(cmd, bindless_->layout(), VK_SHADER_STAGE_ALL, 0, sizeof(push), &push);
    vkCmdDrawIndexed(cmd, draws_[d].index_count, draws_[d].instance_count, draws_[d].first_index, 0, draws_[d].first_instance);
  }
  if (kind_ == SceneKind::Creator) {
    push.vertices = creator_->vertices();
    push.instances = dynamic_base;
    vkCmdPushConstants(cmd, bindless_->layout(), VK_SHADER_STAGE_ALL, 0, sizeof(push), &push);
    vkCmdBindIndexBuffer(cmd, creator_->index_buffer(), 0, VK_INDEX_TYPE_UINT32);
    vkCmdDrawIndexed(cmd, creator_->index_count(), 1, 0, 0, 0);
    for (uint32_t g = 0; g < creator_->garment_count(); ++g) {
      const CreatorPreview::GarmentDraw d = creator_->garment_draw(g);
      if (d.index_count == 0) continue;
      push.vertices = d.vertices;
      push.instances = dynamic_base + VkDeviceAddress{1 + g} * sizeof(GpuInstance);
      vkCmdPushConstants(cmd, bindless_->layout(), VK_SHADER_STAGE_ALL, 0, sizeof(push), &push);
      vkCmdBindIndexBuffer(cmd, d.indices, 0, VK_INDEX_TYPE_UINT32);
      vkCmdDrawIndexed(cmd, d.index_count, 1, 0, 0, 0);
    }
    // Opaque parts (eyes) with the lit pipeline, then hair cards: alpha-tested, then the blended fringe.
    for (uint32_t pass = 0; pass < 3; ++pass) {
      if (pass == 1) vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, hair_pipeline_);
      if (pass == 2) vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, hair_blend_pipeline_);
      for (uint32_t i = 0; i < creator_->part_count(); ++i) {
        const CreatorPreview::GarmentDraw d = creator_->part_draw(i);
        if ((d.material == 3) != (pass > 0) || (pass > 0 && hair_pipeline_ == VK_NULL_HANDLE)) continue;
        push.vertices = d.vertices;
        push.instances = dynamic_base + VkDeviceAddress{1 + CreatorPreview::kMaxGarments + 2 * i + (pass == 2 ? 1 : 0)} * sizeof(GpuInstance);
        vkCmdPushConstants(cmd, bindless_->layout(), VK_SHADER_STAGE_ALL, 0, sizeof(push), &push);
        vkCmdBindIndexBuffer(cmd, d.indices, 0, VK_INDEX_TYPE_UINT32);
        vkCmdDrawIndexed(cmd, d.index_count, 1, 0, 0, 0);
      }
    }
  }
  if (kind_ == SceneKind::Body) {
    const render::GpuMesh* m = gpu_->mesh(body_mesh_);
    if (m == nullptr) return;  // still streaming
    push.vertices = m->vertices.address;
    push.instances = dynamic_base;
    vkCmdPushConstants(cmd, bindless_->layout(), VK_SHADER_STAGE_ALL, 0, sizeof(push), &push);
    vkCmdBindIndexBuffer(cmd, m->indices.buffer, 0, VK_INDEX_TYPE_UINT32);
    vkCmdDrawIndexed(cmd, m->index_count, 1, 0, 0, 0);
  }
}

void Scene::shutdown() {
  if (device_ == nullptr) return;
  rhi::destroy_pipeline(*device_, pipeline_);
  rhi::destroy_buffer(*device_, vertices_);
  rhi::destroy_buffer(*device_, indices_);
  rhi::destroy_buffer(*device_, instances_);
  rhi::destroy_buffer(*device_, dynamic_);
  rhi::destroy_buffer(*device_, frame_data_);
  rhi::destroy_pipeline(*device_, shadow_pipeline_);
  rhi::destroy_pipeline(*device_, shadow_alpha_pipeline_);
  rhi::destroy_pipeline(*device_, hair_pipeline_);
  rhi::destroy_pipeline(*device_, hair_blend_pipeline_);
  if (shadow_index_ != rhi::kInvalidBindless) bindless_->remove_sampled_image(shadow_index_);
  shadow_index_ = rhi::kInvalidBindless;
  rhi::destroy_image(*device_, shadow_);
  for (render::Environment& e : envs_) render::destroy_environment(*device_, *bindless_, e);
  if (checker_index_ != rhi::kInvalidBindless) bindless_->remove_sampled_image(checker_index_);
  checker_index_ = rhi::kInvalidBindless;
  rhi::destroy_image(*device_, checker_);
  device_ = nullptr;
}

}  // namespace kiln::sandbox
