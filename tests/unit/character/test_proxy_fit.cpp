// Proxy fits (hair, brows, lashes) on the cooked MakeHuman body, and the hair colour model.
// The fit checks skip without the cooked files.

#include <doctest/doctest.h>
#include <kiln/character/proxy_fit.h>
#include <kiln/character/skin_tone.h>
#include <kiln/core/file.h>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <string>
#include <vector>

using namespace kiln;
using namespace kiln::character;
using math::Vec3;

namespace {

std::string cooked(const char* rel) { return std::string(KILN_REPO_DIR) + "/data/cooked/makehuman/" + rel; }

}  // namespace

TEST_CASE("proxy fit: hair, brows and lashes land on their own meshes on the base body and scale with it") {
  core::Blob body_blob;
  asset::MeshView body;
  if (!std::filesystem::exists(cooked("characters/mh_base.kmesh"))) {
    MESSAGE("cooked MakeHuman body missing: skipped");
    return;
  }
  REQUIRE(core::read_file(cooked("characters/mh_base.kmesh").c_str(), core::default_allocator(), body_blob) == core::FileError::None);
  REQUIRE(body.open(body_blob.data(), body_blob.size()));
  const uint32_t nb = body.vertex_count();
  std::vector<Vec3> base(nb), grown(nb);
  for (uint32_t v = 0; v < nb; ++v) {
    base[v] = body.position(v);
    grown[v] = base[v] * 1.1f;
  }
  const char* proxies[] = {"hair_short02", "hair_short04", "hair_bob02", "hair_long01", "hair_ponytail01", "hair_afro01",
                           "brow_001",     "brow_006",     "brow_010",   "lashes_01"};
  for (const char* name : proxies) {
    const std::string mp = cooked((std::string("characters/") + name + ".kmesh").c_str());
    const std::string fp = cooked((std::string("characters/") + name + ".kfit").c_str());
    if (!std::filesystem::exists(mp) || !std::filesystem::exists(fp)) {
      MESSAGE(name << ": not cooked, skipped");
      continue;
    }
    core::Blob mb, fb;
    REQUIRE(core::read_file(mp.c_str(), core::default_allocator(), mb) == core::FileError::None);
    REQUIRE(core::read_file(fp.c_str(), core::default_allocator(), fb) == core::FileError::None);
    asset::MeshView mesh;
    asset::FitView fit;
    REQUIRE(mesh.open(mb.data(), mb.size()));
    REQUIRE_MESSAGE(fit.open(fb.data(), fb.size()), name);
    REQUIRE(fit.vertex_count() == mesh.vertex_count());
    REQUIRE(fit.body_vertex_count() == nb);
    std::vector<Vec3> out(fit.vertex_count()), out2(fit.vertex_count());
    fit_proxy(fit, base.data(), out.data());
    fit_proxy(fit, grown.data(), out2.data());
    float worst = 0, worst_grown = 0;
    for (uint32_t v = 0; v < fit.vertex_count(); ++v) {
      worst = std::max(worst, math::length(out[v] - mesh.position(v)));
      worst_grown = std::max(worst_grown, math::length(out2[v] - out[v] * 1.1f));
    }
    MESSAGE(std::string(name) << ": " << fit.vertex_count() << " vertices, worst distance from the authored mesh " << worst * 1000
                  << " mm; on a body 10% larger, worst distance from 1.1x " << worst_grown * 1000 << " mm");
    // MakeHuman never uses a proxy's OBJ positions (it always fits), and most .mhclo files were authored
    // against a slightly different base mesh: their OBJs sit up to ~9 cm off. short04 matches this base
    // exactly, so its fit must reproduce the authored mesh.
    if (std::string(name) == "hair_short04") CHECK(worst < 0.002f);
    CHECK(worst_grown < 0.002f);  // weights sum to one and offsets scale: a uniformly grown body grows the proxy
  }
}

TEST_CASE("hair colour: eumelanin darkens, pheomelanin reddens, grey whitens") {
  float prev = 1e9f;
  for (int i = 0; i <= 20; ++i) {
    const Vec3 a = hair_albedo(static_cast<float>(i) / 20.0f, 0.1f, 0.0f);
    const float lum = 0.2126f * a.x + 0.7152f * a.y + 0.0722f * a.z;
    CHECK(lum < prev);
    CHECK(a.x >= a.y);
    CHECK(a.y >= a.z);
    prev = lum;
  }
  const Vec3 black = hair_albedo(1.0f, 0.1f, 0.0f), blond = hair_albedo(0.05f, 0.1f, 0.0f), red = hair_albedo(0.1f, 1.0f, 0.0f);
  MESSAGE("black (" << black.x << ", " << black.y << ", " << black.z << "), blond (" << blond.x << ", " << blond.y << ", "
                    << blond.z << "), red (" << red.x << ", " << red.y << ", " << red.z << ")");
  CHECK(black.x < 0.05f);
  CHECK(blond.x > 0.7f);
  CHECK(red.x > 2.5f * red.y);  // clearly red
  const Vec3 grey = hair_albedo(1.0f, 0.1f, 1.0f);
  CHECK(grey.x > 0.7f);
  CHECK(std::fabs(grey.x - grey.z) < 0.06f);  // fully grey hair is near-neutral
}
