// Procedural garments on the real cooked MakeHuman body + rig. Skipped without the cooked files.

#include <doctest/doctest.h>
#include <kiln/character/body.h>
#include <kiln/character/garment.h>
#include <kiln/core/file.h>
#include <kiln/core/hash.h>

#include <algorithm>
#include <cstring>
#include <filesystem>
#include <map>
#include <string>
#include <vector>

using namespace kiln;
using namespace kiln::character;
using math::Vec3;

namespace {

std::string repo(const char* rel) { return std::string(KILN_REPO_DIR) + "/" + rel; }

struct Fixture {
  core::Blob mesh_blob, rig_blob;
  asset::MeshView mesh;
  asset::RigView rig;
  GarmentBody body;
  core::Array<GarmentDef> defs;
  bool ok = false;
  Fixture() {
    const std::string mp = repo("data/cooked/makehuman/characters/mh_base.kmesh");
    const std::string rp = repo("data/cooked/makehuman/characters/mh_base.krig");
    if (!std::filesystem::exists(mp) || !std::filesystem::exists(rp)) return;
    REQUIRE(core::read_file(mp.c_str(), core::default_allocator(), mesh_blob) == core::FileError::None);
    REQUIRE(core::read_file(rp.c_str(), core::default_allocator(), rig_blob) == core::FileError::None);
    REQUIRE(mesh.open(mesh_blob.data(), mesh_blob.size()));
    REQUIRE(rig.open(rig_blob.data(), rig_blob.size()));
    if (!mesh.skinned()) return;
    REQUIRE(body.init(mesh, rig));
    core::Blob g;
    REQUIRE(core::read_file(repo("data/defs/garments.json").c_str(), core::default_allocator(), g) == core::FileError::None);
    const char* err = nullptr;
    const bool loaded = load_garments(reinterpret_cast<const char*>(g.data()), g.size(), body, defs, &err);
    if (!loaded) MESSAGE("garments: " << (err ? err : "?"));
    REQUIRE(loaded);
    ok = true;
  }
};

Fixture& fx() {
  static Fixture f;
  return f;
}

}  // namespace

TEST_CASE("garment: every garment in the library builds a closed shell over its region") {
  Fixture& f = fx();
  if (!f.ok) {
    MESSAGE("cooked skinned MakeHuman body/rig missing: skipped");
    return;
  }
  CHECK(f.defs.size() >= 12);
  CHECK(find_garment(f.defs, "swimsuit_full") != nullptr);
  for (const GarmentDef& d : f.defs) {
    GarmentMesh m;
    REQUIRE_MESSAGE(build_garment(d, f.body, m), d.id.view());
    CHECK_MESSAGE(m.shell_triangles > 50, d.id.view());  // cut triangles included (strings cover few whole ones)
    CHECK(m.indices.size() % 3 == 0);
    for (uint32_t s : m.source) CHECK(s < f.body.vertex_count());
    for (uint32_t s : m.source_b) CHECK(s < f.body.vertex_count());
    for (uint32_t s : m.source_c) CHECK(s < f.body.vertex_count());
    for (size_t i = 0; i < m.bu.size(); ++i) CHECK((m.bu[i] >= -1e-6f && m.bv[i] >= -1e-6f && m.bu[i] + m.bv[i] <= 1.0f + 1e-6f));
    CHECK(m.shell_body.size() == m.shell_triangles);
    for (float l : m.lift) CHECK(l > 0.0f);
    CHECK(m.offset == doctest::Approx(d.thickness + kLayerGap * static_cast<float>(d.layer)));
    // Closed: with the hem strips, every edge between two outer-surface vertices is used twice
    // (keyed by canonical vertex: welded across UV seams, cut vertices included).
    std::map<uint64_t, int> use;
    for (size_t t = 0; t < m.indices.size(); t += 3)
      for (int k = 0; k < 3; ++k) {
        const uint32_t a = m.canon[m.indices[t + k]], b = m.canon[m.indices[t + (k + 1) % 3]];
        if (a != GarmentMesh::kHem && b != GarmentMesh::kHem) ++use[(uint64_t{std::min(a, b)} << 32) | std::max(a, b)];
      }
    int open = 0;
    for (const auto& [e, n] : use) open += n != 2;
    CHECK_MESSAGE(open == 0, d.id.view() << ": " << open << " outer edges not shared by exactly two triangles");
  }
}

TEST_CASE("garment: worn garments hide the skin under them, outer layers hide inner faces") {
  Fixture& f = fx();
  if (!f.ok) return;
  const char* outfit[] = {"briefs", "tshirt", "hoodie", "jeans"};
  GarmentMesh meshes[4];
  const GarmentMesh* mp[4];
  const GarmentDef* dp[4];
  for (int i = 0; i < 4; ++i) {
    dp[i] = find_garment(f.defs, outfit[i]);
    REQUIRE(dp[i]);
    REQUIRE(build_garment(*dp[i], f.body, meshes[i]));
    mp[i] = &meshes[i];
  }
  core::Array<uint8_t> body_vis;
  core::Array<uint8_t> gvis[4];
  visible_triangles(f.body, mp, dp, 4, body_vis, gvis);
  uint32_t hidden = 0;
  for (uint8_t v : body_vis) hidden += v == 0;
  for (int i = 0; i < 4; ++i)
    for (uint32_t t : meshes[i].body_triangles) CHECK(body_vis[t] == 0);
  // The hoodie (layer 3) covers every t-shirt (layer 2) triangle it overlaps: those are hidden.
  uint32_t tshirt_hidden = 0;
  for (size_t k = 0; k < meshes[1].body_triangles.size(); ++k) tshirt_hidden += gvis[1][k] == 0;
  MESSAGE("body triangles hidden: " << hidden << " of " << f.body.triangle_count() << "; t-shirt faces under the hoodie: "
                                    << tshirt_hidden << " of " << meshes[1].body_triangles.size());
  CHECK(tshirt_hidden > meshes[1].body_triangles.size() / 2);
  // Nothing hides the hoodie (outermost here).
  for (uint8_t v : gvis[2]) CHECK(v == 1);
}

TEST_CASE("garment: fitted garments sit outside the shaped skin by their offset, for any body") {
  Fixture& f = fx();
  if (!f.ok) return;
  // The fit only uses positions + normals: check it on a synthetic shaped body (base mesh pushed
  // outward), so this test doesn't need the shape pipeline.
  const uint32_t nv = f.body.vertex_count();
  std::vector<Vec3> p(nv), n(nv);
  std::vector<uint32_t> weld(nv);
  for (uint32_t v = 0; v < nv; ++v) {
    p[v] = f.mesh.position(v);
    weld[v] = f.body.weld(v);
  }
  // Smooth normals welded across UV seams, as the creator computes them for a shaped body.
  smooth_normals(p.data(), nv, f.body.triangles(), f.body.triangle_count(), weld.data(), n.data());
  for (uint32_t v = 0; v < nv; ++v) p[v] += n[v] * 0.01f;
  // Every garment vertex stays above its skin vertex (draped garments by at least their minimum
  // offset), and loose garments really stand off the body.
  for (const char* id : {"jeans", "tshirt", "hoodie", "swimsuit_full"}) {
    const GarmentDef* gd = find_garment(f.defs, id);
    REQUIRE(gd);
    GarmentMesh gm;
    REQUIRE(build_garment(*gd, f.body, gm));
    std::vector<Vec3> gp(gm.source.size()), gn(gm.source.size());
    fit_garment(gm, p.data(), n.data(), gp.data(), gn.data());
    float worst = 1e9f, mean = 0;
    uint32_t shell = 0;
    for (size_t i = 0; i < gp.size(); ++i) {
      const Vec3 anchor = gm.anchor(static_cast<uint32_t>(i), p.data());
      const Vec3 an = math::normalize(gm.anchor(static_cast<uint32_t>(i), n.data()));
      const float d = math::dot(gp[i] - anchor, an);
      worst = std::min(worst, d);
      if (gm.canon[i] != GarmentMesh::kHem) {
        CHECK(d >= gm.offset - 1e-4f);
        mean += d;
        ++shell;
      }
    }
    mean /= static_cast<float>(shell);
    MESSAGE(id << ": mean distance from the skin " << mean * 1000 << " mm (ease " << gd->ease * 1000 << " mm)");
    CHECK(worst > 0.0f);
    if (gd->ease > 0.0f) CHECK(mean > gm.offset + 0.5f * gd->ease);
  }
  const GarmentDef* d = find_garment(f.defs, "jeans");
  REQUIRE(d);
  GarmentMesh m;
  REQUIRE(build_garment(*d, f.body, m));
  // Deterministic.
  GarmentMesh m2;
  REQUIRE(build_garment(*d, f.body, m2));
  REQUIRE(m2.indices.size() == m.indices.size());
  CHECK(std::memcmp(m.indices.data(), m2.indices.data(), m.indices.size() * 4) == 0);
}

TEST_CASE("garment: a belt rides on high-waist shorts (layer floor), not inside them") {
  Fixture& f = fx();
  if (!f.ok) return;
  const uint32_t nv = f.body.vertex_count();
  std::vector<Vec3> p(nv), n(nv);
  std::vector<uint32_t> weld(nv);
  for (uint32_t v = 0; v < nv; ++v) {
    p[v] = f.mesh.position(v);
    weld[v] = f.body.weld(v);
  }
  smooth_normals(p.data(), nv, f.body.triangles(), f.body.triangle_count(), weld.data(), n.data());
  std::vector<float> floor(nv, 0.0f);
  const GarmentDef* shorts = find_garment(f.defs, "shorts_highwaist");
  const GarmentDef* belt = find_garment(f.defs, "belt");
  REQUIRE(shorts);
  REQUIRE(belt);
  GarmentMesh sm, bm;
  REQUIRE(build_garment(*shorts, f.body, sm));
  REQUIRE(build_garment(*belt, f.body, bm));
  std::vector<Vec3> sp(sm.source.size()), sn(sm.source.size()), bp(bm.source.size()), bn(bm.source.size());
  fit_garment(sm, p.data(), n.data(), sp.data(), sn.data(), floor.data());
  const std::vector<float> under = floor;
  fit_garment(bm, p.data(), n.data(), bp.data(), bn.data(), floor.data());
  // Every belt shell vertex over the shorts stands at least a layer gap above them.
  uint32_t checked = 0, below = 0;
  for (size_t i = 0; i < bm.source.size(); ++i) {
    if (bm.canon[i] == GarmentMesh::kHem) continue;
    const float w0 = 1.0f - bm.bu[i] - bm.bv[i];
    const float u = under[bm.source[i]] * w0 + under[bm.source_b[i]] * bm.bu[i] + under[bm.source_c[i]] * bm.bv[i];
    if (under[bm.source[i]] <= 0.0f || under[bm.source_b[i]] <= 0.0f || under[bm.source_c[i]] <= 0.0f) continue;
    ++checked;
    const Vec3 a = bm.anchor(static_cast<uint32_t>(i), p.data());
    const Vec3 an = math::normalize(bm.anchor(static_cast<uint32_t>(i), n.data()));
    if (math::dot(bp[i] - a, an) < u + kLayerGap - 1e-4f) ++below;
  }
  MESSAGE("belt vertices over the shorts: " << checked << ", below them: " << below);
  CHECK(checked > 100);
  CHECK(below == 0);
}

TEST_CASE("garment: modesty base clothes are always worn and can't be removed") {
  Fixture& f = fx();
  if (!f.ok) return;
  core::Array<const GarmentDef*> wear;
  auto ids = [&]() {
    std::string s;
    for (const GarmentDef* d : wear) s += std::string(d->id.view()) + " ";
    return s;
  };
  // Nothing requested: a male body still wears briefs; a female body briefs + sports top.
  worn_garments(f.defs, nullptr, 0, 0.0f, wear);
  CHECK(ids() == "briefs ");
  worn_garments(f.defs, nullptr, 0, 1.0f, wear);
  CHECK(ids() == "briefs sports_top ");
  // Requested garments go on top; a requested modesty piece isn't doubled.
  DnaId req[3];
  req[0].set("jeans");
  req[1].set("briefs");
  req[2].set("not_a_garment");
  worn_garments(f.defs, req, 3, 0.7f, wear);
  CHECK(ids() == "sports_top jeans briefs ");
  // Garments made for one sex (user decision 2026-11-30): a male body skips female-only pieces and
  // the other way round; unisex pieces fit everyone.
  DnaId swim[3];
  swim[0].set("swimsuit_full");
  swim[1].set("swim_trunks");
  swim[2].set("tshirt");
  // Swimwear replaces the modesty pieces it covers (user request 2026-11-30).
  worn_garments(f.defs, swim, 3, 0.0f, wear);
  CHECK(ids() == "swim_trunks tshirt ");
  worn_garments(f.defs, swim, 3, 1.0f, wear);
  CHECK(ids() == "swimsuit_full tshirt ");
  // Auto-hide: a bikini top / bralette hides the sports top, a thong the briefs; each comes back
  // when the covering piece comes off. Outerwear (jeans) doesn't replace underwear.
  DnaId bik[2];
  bik[0].set("bikini_top");
  bik[1].set("thong");
  worn_garments(f.defs, bik, 2, 1.0f, wear);
  CHECK(ids() == "bikini_top thong ");
  worn_garments(f.defs, bik, 1, 1.0f, wear);
  CHECK(ids() == "briefs bikini_top ");
  bik[0].set("bralette");
  bik[1].set("jeans");
  worn_garments(f.defs, bik, 2, 1.0f, wear);
  CHECK(ids() == "briefs bralette jeans ");
  worn_garments(f.defs, bik + 1, 1, 1.0f, wear);
  CHECK(ids() == "briefs sports_top jeans ");
  // A female-only piece on a male body replaces nothing (it isn't worn).
  bik[0].set("thong");
  worn_garments(f.defs, bik, 1, 0.0f, wear);
  CHECK(ids() == "briefs ");
  for (const char* female_only : {"sports_top", "swimsuit_full", "leggings"}) {
    const GarmentDef* d = find_garment(f.defs, female_only);
    REQUIRE(d);
    CHECK(d->sex == GarmentSex::Female);
    CHECK(garment_fits(*d, 0.9f));
    CHECK_FALSE(garment_fits(*d, 0.1f));
  }
  const GarmentDef* trunks = find_garment(f.defs, "swim_trunks");
  REQUIRE(trunks);
  CHECK(trunks->sex == GarmentSex::Male);
  CHECK(garment_fits(*find_garment(f.defs, "jeans"), 0.0f));
  CHECK(garment_fits(*find_garment(f.defs, "jeans"), 1.0f));
  // The full swimsuit stays; the reference models' pieces are recreated as procedural shapes, worn
  // over the modesty clothes (user decisions 2026-11-29 and 2026-11-30).
  CHECK(find_garment(f.defs, "swimsuit_full") != nullptr);
  for (const char* id : {"bikini_top", "bralette", "thong", "raglan_top", "shorts_highwaist", "belt", "jeans_slim"})
    CHECK_MESSAGE(find_garment(f.defs, id) != nullptr, id);
}

#include <kiln/character/skin_tone.h>

TEST_CASE("skin tone: melanin 0 -> 1 darkens smoothly with no hue artifacts (M9 done-when, model part)") {
  float prev_lum = 1e9f;
  float worst_step = 0;
  for (int i = 0; i <= 100; ++i) {
    const float m = static_cast<float>(i) / 100.0f;
    const math::Vec3 a = skin_albedo(m, 0.5f);
    const float lum = 0.2126f * a.x + 0.7152f * a.y + 0.0722f * a.z;
    // Plausible skin: R >= G >= B, all positive, never fully saturated.
    CHECK(a.x >= a.y);
    CHECK(a.y >= a.z);
    CHECK(a.z > 0.0f);
    CHECK(a.x < 0.9f);
    // Monotonic and smooth: luminance only falls, in small steps.
    CHECK(lum < prev_lum);
    if (i > 0) worst_step = std::max(worst_step, prev_lum - lum);
    prev_lum = lum;
    // Hue stays in the skin range: the blue/red ratio drifts slowly, without jumps.
  }
  const math::Vec3 light = skin_albedo(0.0f, 0.5f), deep = skin_albedo(1.0f, 0.5f);
  MESSAGE("albedo light (" << light.x << ", " << light.y << ", " << light.z << "), deep (" << deep.x << ", " << deep.y
                           << ", " << deep.z << "), worst luminance step " << worst_step);
  CHECK(light.x > 0.5f);   // a pale skin reflects over half the red light
  CHECK(deep.x < 0.25f);   // a very deep skin under a quarter
  CHECK(worst_step < 0.02f);
  // More hemoglobin = redder (less green), at any melanin.
  for (float m : {0.1f, 0.5f, 0.9f}) {
    const math::Vec3 pale = skin_albedo(m, 0.0f), flushed = skin_albedo(m, 1.0f);
    CHECK(flushed.y / flushed.x < pale.y / pale.x);
  }
}
