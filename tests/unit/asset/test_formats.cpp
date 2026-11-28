#include <doctest/doctest.h>
#include <kiln/asset/packing.h>
#include <kiln/asset/views.h>
#include <kiln/cook/cook.h>
#include <kiln/core/string_id.h>

#include <ktx.h>

#include <cmath>
#include <random>

using namespace kiln;
using namespace kiln::math;
using asset::AssetId;

namespace {

cook::SourceMesh quad_mesh() {
  cook::SourceMesh m;
  m.positions = {{-1, 0, 0}, {1, 0, 0}, {1, 2, 0}, {-1, 2, 0}};
  m.uvs = {{0, 1}, {1, 1}, {1, 0}, {0, 0}};
  m.indices = {0, 1, 2, 0, 2, 3};
  m.joints = {{{0, 1, 0, 0}}, {{0, 1, 0, 0}}, {{1, 0, 0, 0}}, {{1, 0, 0, 0}}};
  m.weights = {{{0.7f, 0.3f, 0, 0}}, {{0.5f, 0.5f, 0, 0}}, {{1, 0, 0, 0}}, {{0.333f, 0.333f, 0.334f, 0}}};
  cook::SourceMorph smile;
  smile.name = "mouth.smile";
  smile.deltas = {{2, {0.0f, 0.01f, 0.002f}, {0, 0, 0}}, {3, {0.0f, -0.004f, 0.0f}, {0, 0, 0}}, {1, {0, 0, 0}, {0, 0, 0}}};
  m.morphs.push_back(smile);
  return m;
}

}  // namespace

TEST_CASE("asset id: path normalisation") {
  CHECK(AssetId::from_path("Characters\\Base\\Body.KMESH") == AssetId::from_path("characters/base/body.kmesh"));
  CHECK(AssetId::from_path("a.kmesh") != AssetId::from_path("b.kmesh"));
  CHECK(AssetId::from_path("").valid());
}

TEST_CASE("packing: half floats round trip") {
  for (float f : {0.0f, 1.0f, -2.5f, 0.333f, 1024.5f, 65504.0f, -0.0001f}) {
    const float back = asset::half_to_float(asset::float_to_half(f));
    REQUIRE(std::fabs(back - f) <= std::fabs(f) * 1e-3f + 1e-7f);
  }
  CHECK(std::isinf(asset::half_to_float(asset::float_to_half(1e9f))));
}

TEST_CASE("packing: octahedral normals are accurate to < 0.01 degrees") {
  std::mt19937 rng(5);
  std::uniform_real_distribution<float> u(-1, 1);
  float worst = 0;
  for (int i = 0; i < 20000; ++i) {
    Vec3 n;
    do n = {u(rng), u(rng), u(rng)}; while (length_sq(n) < 0.01f || length_sq(n) > 1);
    n = normalize(n);
    int16_t e[2];
    asset::encode_octahedral(n, e);
    const Vec3 d = asset::decode_octahedral(e);
    worst = std::fmax(worst, std::atan2(length(cross(n, d)), dot(n, d)));  // accurate near 0, unlike acos
  }
  CHECK(degrees(worst) < 0.01f);
}

TEST_CASE("mesh: cook and read back positions, normals, uvs, indices") {
  const cook::Bytes bytes = cook::cook_mesh(quad_mesh(), 42);
  asset::MeshView mv;
  REQUIRE(mv.open(bytes.data(), bytes.size()));
  CHECK(mv.vertex_count() == 4);
  CHECK(mv.index_count() == 6);
  CHECK(mv.index(2) == 2);
  CHECK(length(mv.position(2) - Vec3{1, 2, 0}) < 1e-4f);
  CHECK(length(mv.normal(0) - Vec3{0, 0, 1}) < 1e-3f);  // generated: counter-clockwise quad faces +Z
  CHECK(std::fabs(mv.uv(1).x - 1.0f) < 1e-3f);
  REQUIRE(mv.submeshes().count == 1);
  CHECK(mv.submeshes()[0].index_count == 6);
}

TEST_CASE("mesh: skin weights are normalised to exactly 255") {
  const cook::Bytes bytes = cook::cook_mesh(quad_mesh(), 1);
  asset::MeshView mv;
  REQUIRE(mv.open(bytes.data(), bytes.size()));
  REQUIRE(mv.skinned());
  for (const asset::PackedSkin& s : mv.skin()) REQUIRE(s.weights[0] + s.weights[1] + s.weights[2] + s.weights[3] == 255);
  CHECK(std::abs(mv.skin()[0].weights[0] - 178.5) <= 0.5);  // 0.7 * 255 = 178.5, either rounding is right
}

TEST_CASE("mesh: morph targets are sparse and decode accurately") {
  const cook::Bytes bytes = cook::cook_mesh(quad_mesh(), 1);
  asset::MeshView mv;
  REQUIRE(mv.open(bytes.data(), bytes.size()));
  const int32_t i = mv.find_morph(core::StringId{"mouth.smile"}.value());
  REQUIRE(i >= 0);
  const asset::MorphTarget& t = mv.morphs()[i];
  CHECK(t.delta_count == 2);  // the zero delta on vertex 1 is dropped
  const asset::MorphDelta& d = mv.deltas()[t.first_delta];
  CHECK(d.vertex == 2);
  CHECK(length(mv.delta_position(t, d) - Vec3{0, 0.01f, 0.002f}) < 1e-6f);
  CHECK(mv.find_morph(core::StringId{"nope"}.value()) == -1);
}

TEST_CASE("mesh: generated tangents are orthogonal to normals") {
  cook::SourceMesh m = quad_mesh();
  cook::generate_normals(m);
  cook::generate_tangents(m);
  for (size_t v = 0; v < m.positions.size(); ++v) {
    REQUIRE(std::fabs(dot(m.tangents[v].xyz(), m.normals[v])) < 1e-4f);
    REQUIRE(std::fabs(length(m.tangents[v].xyz()) - 1.0f) < 1e-4f);
  }
  CHECK(length(m.tangents[0].xyz() - Vec3{1, 0, 0}) < 1e-4f);  // U increases along +X
}

TEST_CASE("mesh: large meshes switch to 32-bit indices") {
  cook::SourceMesh m;
  for (uint32_t i = 0; i < 70000; ++i) m.positions.push_back({static_cast<float>(i % 300), static_cast<float>(i / 300), 0});
  for (uint32_t i = 0; i + 2 < 70000; i += 3) m.indices.insert(m.indices.end(), {i, i + 1, i + 2});
  const cook::Bytes bytes = cook::cook_mesh(m, 1);
  asset::MeshView mv;
  REQUIRE(mv.open(bytes.data(), bytes.size()));
  CHECK((mv.header().flags & asset::kMeshIndex32) != 0);
  CHECK(mv.index(mv.index_count() - 1) == 69998);
}

TEST_CASE("mesh: tampered or corrupt files are rejected") {
  cook::Bytes bytes = cook::cook_mesh(quad_mesh(), 1);
  asset::MeshView mv;
  cook::Bytes flipped = bytes;
  flipped[flipped.size() - 20] ^= 0x40;
  CHECK_FALSE(mv.open(flipped.data(), flipped.size()));          // content hash catches it
  CHECK_FALSE(mv.open(bytes.data(), bytes.size() - 16));         // truncated
  CHECK_FALSE(mv.open(bytes.data(), 10));                        // shorter than a header
  // An index pointing past the vertex count is rejected even with hash checking off.
  cook::Bytes bad = bytes;
  auto* h = reinterpret_cast<asset::MeshHeader*>(bad.data() + sizeof(asset::FileHeader));
  reinterpret_cast<uint16_t*>(bad.data() + sizeof(asset::FileHeader) + h->indices.offset)[0] = 999;
  CHECK_FALSE(mv.open(bad.data(), bad.size(), /*check_hash=*/false));
}

TEST_CASE("mesh: wrong type or version is rejected") {
  const cook::Bytes bytes = cook::cook_mesh(quad_mesh(), 1);
  asset::SkeletonView sv;
  CHECK_FALSE(sv.open(bytes.data(), bytes.size()));
  cook::Bytes v2 = bytes;
  reinterpret_cast<asset::FileHeader*>(v2.data())->version = 99;
  asset::MeshView mv;
  CHECK_FALSE(mv.open(v2.data(), v2.size(), false));
}

TEST_CASE("mesh: cooking is deterministic") {
  CHECK(cook::cook_mesh(quad_mesh(), 7) == cook::cook_mesh(quad_mesh(), 7));
}

TEST_CASE("skeleton: cook and read back hierarchy, names, poses") {
  std::vector<cook::SourceJoint> joints(3);
  joints[0] = {"root", -1, Transform::identity(), Mat4::identity()};
  joints[1] = {"spine_01", 0, Transform{{0, 1, 0}, Quat::identity(), {1, 1, 1}}, Mat4::translation({0, -1, 0})};
  joints[2] = {"head", 1, Transform{{0, 0.6f, 0}, Quat::from_axis_angle(Vec3::unit_x(), 0.2f), {1, 1, 1}},
               Mat4::translation({0, -1.6f, 0})};
  const cook::Bytes bytes = cook::cook_skeleton(joints, 3);
  asset::SkeletonView sv;
  REQUIRE(sv.open(bytes.data(), bytes.size()));
  CHECK(sv.joint_count() == 3);
  CHECK(sv.parents()[2] == 1);
  CHECK(sv.find_joint(core::StringId{"head"}.value()) == 2);
  CHECK(std::string(sv.name_text(1)) == "spine_01");
  CHECK(sv.rest()[1].translation[1] == 1.0f);
  CHECK(sv.inverse_bind(2)[13] == doctest::Approx(-1.6f));  // column 3, row 1
}

TEST_CASE("skeleton: a parent after its child is rejected") {
  std::vector<cook::SourceJoint> joints(2);
  joints[0] = {"a", 1, Transform::identity(), Mat4::identity()};
  joints[1] = {"b", -1, Transform::identity(), Mat4::identity()};
  const cook::Bytes bytes = cook::cook_skeleton(joints, 0);
  asset::SkeletonView sv;
  CHECK_FALSE(sv.open(bytes.data(), bytes.size()));
}

TEST_CASE("anim: rotations decode within 1e-4 rad, translations exactly") {
  cook::SourceClip c;
  c.joint_count = 2;
  c.frame_count = 10;
  std::mt19937 rng(9);
  std::uniform_real_distribution<float> u(-1, 1);
  for (uint32_t i = 0; i < 20; ++i) {
    const Quat q = Quat::from_axis_angle(normalize(Vec3{u(rng), u(rng), u(rng) + 2}), u(rng) * 3);
    c.frames.push_back(Transform{{u(rng), u(rng), u(rng)}, q, {1, 1, 1}});
  }
  const cook::Bytes bytes = cook::cook_anim(c, 0);
  asset::AnimView av;
  REQUIRE(av.open(bytes.data(), bytes.size()));
  CHECK(av.header().duration == doctest::Approx(9.0f / 30.0f));
  float worst = 0;
  for (uint32_t f = 0; f < 10; ++f)
    for (uint32_t j = 0; j < 2; ++j) {
      worst = std::fmax(worst, angle_between(av.rotation(f, j), c.frames[f * 2 + j].rotation));
      REQUIRE(av.translation(f, j) == c.frames[f * 2 + j].translation);
    }
  CHECK(worst < 1e-4f);
  CHECK(av.translation(500, 1) == c.frames[19].translation);  // clamped to the last frame
}

TEST_CASE("texture: cooks to a valid KTX2 with a full mip chain") {
  cook::SourceImage img;
  img.width = 64;
  img.height = 32;
  img.rgba.resize(64 * 32 * 4);
  for (uint32_t i = 0; i < 64 * 32; ++i) {
    img.rgba[i * 4 + 0] = static_cast<uint8_t>((i % 64) * 4);
    img.rgba[i * 4 + 1] = static_cast<uint8_t>((i / 64) * 8);
    img.rgba[i * 4 + 2] = 128;
    img.rgba[i * 4 + 3] = 255;
  }
  for (asset::TextureKind kind : {asset::TextureKind::Color, asset::TextureKind::Normal}) {
    cook::Bytes bytes;
    std::string err;
    REQUIRE_MESSAGE(cook::cook_texture(img, kind, 0, bytes, err), err);
    asset::TextureView tv;
    REQUIRE(tv.open(bytes.data(), bytes.size()));
    CHECK(tv.header().mip_count == 7);  // 64x32 -> 1x1
    ktxTexture2* tex = nullptr;
    REQUIRE(ktxTexture2_CreateFromMemory(tv.ktx2().data, tv.ktx2().count, KTX_TEXTURE_CREATE_LOAD_IMAGE_DATA_BIT, &tex) == KTX_SUCCESS);
    CHECK(ktxTexture2_NeedsTranscoding(tex));
    CHECK(tex->numLevels == 7);
    ktxTexture_Destroy(ktxTexture(tex));
  }
}

TEST_CASE("texture: cooked KTX2/Basis transcodes to BC7 and RGBA8 with every mip") {
  cook::SourceImage img;
  img.width = 64;
  img.height = 32;
  img.rgba.resize(64 * 32 * 4);
  for (size_t i = 0; i < 64 * 32; ++i) img.rgba[i * 4] = static_cast<uint8_t>(i), img.rgba[i * 4 + 3] = 255;
  for (asset::TextureKind kind : {asset::TextureKind::Color, asset::TextureKind::Normal}) {
    cook::Bytes bytes;
    std::string err;
    REQUIRE_MESSAGE(cook::cook_texture(img, kind, 0, bytes, err), err);
    asset::TextureView tv;
    REQUIRE(tv.open(bytes.data(), bytes.size()));
    for (ktx_transcode_fmt_e fmt : {KTX_TTF_BC7_RGBA, KTX_TTF_RGBA32}) {
      ktxTexture2* tex = nullptr;
      REQUIRE(ktxTexture2_CreateFromMemory(tv.ktx2().data, tv.ktx2().count, KTX_TEXTURE_CREATE_LOAD_IMAGE_DATA_BIT, &tex) == KTX_SUCCESS);
      REQUIRE(ktxTexture2_TranscodeBasis(tex, fmt, 0) == KTX_SUCCESS);
      CHECK(tex->numLevels == 7);
      const size_t expect0 = fmt == KTX_TTF_BC7_RGBA ? (64 / 4) * (32 / 4) * 16 : 64 * 32 * 4;
      CHECK(ktxTexture_GetImageSize(ktxTexture(tex), 0) == expect0);
      ktxTexture_Destroy(ktxTexture(tex));
    }
  }
}

TEST_CASE("index: binary search over cooked entries") {
  std::vector<cook::IndexItem> items;
  for (int i = 0; i < 100; ++i) items.push_back({"meshes/m" + std::to_string(i) + ".kmesh", asset::AssetType::Mesh, 100u + i, 0});
  const cook::Bytes bytes = cook::cook_index(items);
  asset::IndexView iv;
  REQUIRE(iv.open(bytes.data(), bytes.size()));
  CHECK(iv.count() == 100);
  const asset::IndexEntry* e = iv.find(AssetId::from_path("meshes/m42.kmesh"));
  REQUIRE(e != nullptr);
  CHECK(std::string(iv.path(*e)) == "meshes/m42.kmesh");
  CHECK(e->size == 142);
  CHECK(iv.find(AssetId::from_path("meshes/missing.kmesh")) == nullptr);
}
