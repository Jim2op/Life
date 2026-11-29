#include <doctest/doctest.h>
#include <kiln/character/dna.h>

#include <cstdio>
#include <cstring>
#include <limits>
#include <string>

using namespace kiln;
using namespace kiln::character;

namespace {

// Deterministic test RNG (splitmix64).
struct Rng {
  uint64_t s;
  uint64_t next() {
    uint64_t z = (s += 0x9E3779B97F4A7C15ull);
    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
    z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
    return z ^ (z >> 31);
  }
  float unit() { return static_cast<float>(next() >> 40) / static_cast<float>(1u << 24); }
  float signed_unit() { return unit() * 2.0f - 1.0f; }
};

const std::string_view kKeys[] = {"nose.width", "jaw.width", "eyes.spacing", "lips.fullness", "brow.height",
                                  "height",     "muscle",    "fat",          "chest.size",    "waist.width",
                                  "hips.width", "neck.length"};
const DnaKeyTable kTable{kKeys, sizeof(kKeys) / sizeof(kKeys[0])};

CharacterDNA random_dna(uint64_t seed) {
  Rng r{seed};
  CharacterDNA d;
  d.seed = r.next();
  d.sex = r.unit();
  d.heritage.parent_a = static_cast<uint16_t>(r.next() % 46);
  d.heritage.parent_b = static_cast<uint16_t>(r.next() % 46);
  d.heritage.shape_mix = r.unit();
  d.heritage.skin_mix = r.unit();
  for (int i = 0; i < 5; ++i) CharacterDNA::set(d.face, kKeys[i], r.signed_unit());
  for (int i = 5; i < 12; ++i) CharacterDNA::set(d.body, kKeys[i], r.signed_unit());
  d.skin.melanin = r.unit();
  d.skin.hemoglobin = r.unit();
  d.skin.age = 18.0f + r.unit() * 62.0f;
  d.skin.freckles = r.unit();
  d.eyes.iris = static_cast<uint16_t>(r.next() % 12);
  d.eyes.iris_hue = r.signed_unit();
  d.hair.style.set("short_fade_02");
  d.hair.melanin = r.unit();
  d.hair.pheomelanin = r.unit();
  d.hair.grey = r.unit();
  DnaOverlay o;
  o.id.set("scar_cheek_l");
  o.opacity = r.unit();
  d.overlays.push_back(o);
  DnaId id;
  id.set("tshirt_basic:black");
  d.outfit.push_back(id);
  id.set("jeans_slim:indigo");
  d.outfit.push_back(id);
  id.set("glasses_round:gold");
  d.accessories.push_back(id);
  DnaPiercing p;
  p.site.set("ear_lobe_l");
  p.item.set("hoop_small:gold");
  d.piercings.push_back(p);
  DnaProsthetic pr;
  pr.limb.set("leg_l");
  pr.level.set("below_knee");
  pr.style.set("blade_01:carbon");
  d.prosthetics.push_back(pr);
  d.meta.name.set("Officer Test Person");
  d.meta.id.set("npc_test");
  d.meta.kind.set("npc");
  id.set("cop");
  d.meta.roles.push_back(id);
  d.meta.notes.set("unit test");
  return d;
}

std::string to_json(const CharacterDNA& d) {
  core::Array<char> out;
  REQUIRE(dna_to_json(d, out));
  return std::string(out.data(), out.size());
}

}  // namespace

TEST_CASE("dna: sorted face/body lists with get/set") {
  CharacterDNA d;
  CHECK(CharacterDNA::set(d.face, "nose.width", 0.2f));
  CHECK(CharacterDNA::set(d.face, "jaw.width", -0.1f));
  CHECK(CharacterDNA::set(d.face, "eyes.spacing", 0.5f));
  CHECK(CharacterDNA::set(d.face, "jaw.width", -0.3f));  // overwrite
  REQUIRE(d.face.size() == 3);
  CHECK(d.face[0].key.view() == "eyes.spacing");
  CHECK(d.face[1].key.view() == "jaw.width");
  CHECK(d.face[2].key.view() == "nose.width");
  CHECK(CharacterDNA::get(d.face, "jaw.width") == doctest::Approx(-0.3f));
  CHECK(CharacterDNA::get(d.face, "missing") == 0.0f);
}

TEST_CASE("dna: JSON round trip is exact and output is stable") {
  for (uint64_t s = 1; s <= 50; ++s) {
    const CharacterDNA d = random_dna(s);
    const std::string a = to_json(d);
    CharacterDNA back;
    REQUIRE(dna_from_json(a.data(), a.size(), back) == DnaError::None);
    bool text_equal = false;
    CHECK(dna_max_difference(d, back, &text_equal) < 1e-5f);
    CHECK(text_equal);
    CHECK(to_json(back) == a);  // stable bytes
  }
}

TEST_CASE("dna: JSON -> binary -> JSON is lossless within quantisation (M8 done-when)") {
  for (uint64_t s = 1; s <= 200; ++s) {
    const CharacterDNA d = random_dna(s * 7919);
    const std::string json = to_json(d);
    CharacterDNA parsed;
    REQUIRE(dna_from_json(json.data(), json.size(), parsed) == DnaError::None);
    core::Array<uint8_t> bin;
    REQUIRE(dna_to_binary(parsed, bin));
    CHECK(bin.size() < 1024);
    CharacterDNA decoded;
    REQUIRE(dna_from_binary(bin.data(), bin.size(), kTable, decoded) == DnaError::None);
    const std::string json2 = to_json(decoded);
    CharacterDNA reparsed;
    REQUIRE(dna_from_json(json2.data(), json2.size(), reparsed) == DnaError::None);
    bool text_equal = false;
    // 16-bit quantisation: half a step of a 0..1 unorm is 7.6e-6, of a -1..1 snorm 1.5e-5.
    CHECK(dna_max_difference(d, reparsed, &text_equal) <= 2.0f / 32767.0f);
    CHECK(text_equal);
    // Binary is a fixed point after one quantisation.
    core::Array<uint8_t> bin2;
    REQUIRE(dna_to_binary(decoded, bin2));
    REQUIRE(bin2.size() == bin.size());
    CHECK(std::memcmp(bin.data(), bin2.data(), bin.size()) == 0);
  }
}

TEST_CASE("dna: typical ~140-key character stays about 1 KB") {
  CharacterDNA d = random_dna(3);
  char key[32];
  for (int i = 0; i < 100; ++i) {
    std::snprintf(key, sizeof key, "face.k%03d", i);
    CharacterDNA::set(d.face, key, 0.25f);
  }
  for (int i = 0; i < 40; ++i) {
    std::snprintf(key, sizeof key, "body.k%03d", i);
    CharacterDNA::set(d.body, key, -0.25f);
  }
  core::Array<uint8_t> bin;
  REQUIRE(dna_to_binary(d, bin));
  MESSAGE("binary DNA with 152 values: " << bin.size() << " bytes");
  CHECK(bin.size() <= 1200);
}

TEST_CASE("dna: share code round trip") {
  const CharacterDNA d = random_dna(42);
  core::Array<char> code;
  REQUIRE(dna_to_share_code(d, code));
  const std::string_view sv(code.data(), code.size());
  for (char c : sv) CHECK(((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-' || c == '_'));
  CharacterDNA back;
  REQUIRE(dna_from_share_code(sv, kTable, back) == DnaError::None);
  bool text_equal = false;
  CHECK(dna_max_difference(d, back, &text_equal) <= 1.0f / 32767.0f);
  CHECK(text_equal);
  CHECK(dna_from_share_code("not a code!", kTable, back) == DnaError::Parse);
}

TEST_CASE("dna: corrupted, truncated or foreign binaries are rejected") {
  const CharacterDNA d = random_dna(9);
  core::Array<uint8_t> bin;
  REQUIRE(dna_to_binary(d, bin));
  CharacterDNA out;
  core::Array<uint8_t> bad = bin;
  bad[bad.size() / 2] ^= 0x40;
  CHECK(dna_from_binary(bad.data(), bad.size(), kTable, out) == DnaError::Checksum);
  CHECK(dna_from_binary(bin.data(), bin.size() - 3, kTable, out) == DnaError::Binary);
  CHECK(dna_from_binary(bin.data(), 4, kTable, out) == DnaError::Binary);
  bad = bin;
  bad[0] = 'X';
  CHECK(dna_from_binary(bad.data(), bad.size(), kTable, out) == DnaError::Binary);
  bad = bin;
  bad[4] = static_cast<uint8_t>(kDnaSchema + 1);  // newer schema than this build
  CHECK(dna_from_binary(bad.data(), bad.size(), kTable, out) == DnaError::Schema);
  const std::string_view only[] = {"nose.width"};
  CHECK(dna_from_binary(bin.data(), bin.size(), DnaKeyTable{only, 1}, out) == DnaError::UnknownKey);
}

TEST_CASE("dna: schema checks and malformed JSON") {
  CharacterDNA out;
  const char* no_schema = R"({"seed": 1})";
  CHECK(dna_from_json(no_schema, std::strlen(no_schema), out) == DnaError::Schema);
  const char* newer = R"({"schema": 999})";
  CHECK(dna_from_json(newer, std::strlen(newer), out) == DnaError::Schema);
  const char* zero = R"({"schema": 0})";
  CHECK(dna_from_json(zero, std::strlen(zero), out) == DnaError::Schema);
  const char* broken = R"({"schema": 1, )";
  CHECK(dna_from_json(broken, std::strlen(broken), out) == DnaError::Parse);
  const char* wrong_type = R"({"schema": 1, "face": {"nose.width": "big"}})";
  CHECK(dna_from_json(wrong_type, std::strlen(wrong_type), out) == DnaError::Field);
  const char* long_name =
      R"({"schema": 1, "meta": {"name": "a name that is far too long for the sixty-four character field we give it"}})";
  CHECK(dna_from_json(long_name, std::strlen(long_name), out) == DnaError::TooLong);
  const char* minimal = R"({"schema": 1})";
  REQUIRE(dna_from_json(minimal, std::strlen(minimal), out) == DnaError::None);
  CHECK(out.skin.age == doctest::Approx(30.0f));  // defaults
}

TEST_CASE("dna: the sub-plan 01 example parses") {
  const char* example = R"({
    "schema": 1, "seed": 918273, "sex": 0.0,
    "heritage": { "parentA": 12, "parentB": 31, "shapeMix": 0.55, "skinMix": 0.4 },
    "face":  { "nose.width": 0.2, "jaw.width": -0.1 },
    "body":  { "height": 0.3, "muscle": 0.6, "fat": 0.2, "chest.size": 0.4, "waist.width": -0.2, "hips.width": 0.1 },
    "skin":  { "melanin": 0.62, "hemoglobin": 0.4, "age": 34, "freckles": 0.1 },
    "eyes":  { "iris": 7, "irisHue": 0.1 },
    "hair":  { "style": "short_fade_02", "melanin": 0.9, "pheomelanin": 0.1, "grey": 0.0 },
    "overlays": [ { "id": "scar_cheek_l", "opacity": 0.8 } ],
    "outfit": [ "tshirt_basic:black", "jeans_slim:indigo" ],
    "accessories": [ "glasses_round:gold", "hijab_wrap_01:olive" ],
    "piercings": [ { "site": "ear_lobe_l", "item": "hoop_small:gold" }, { "site": "nose_nostril_r", "item": "stud_01:silver" } ],
    "prosthetics": [ { "limb": "leg_l", "level": "below_knee", "style": "blade_01:carbon" } ],
    "meta": { "name": "Officer Dana Reyes", "id": "npc_reyes", "kind": "npc", "roles": ["cop", "patrol"], "notes": "" }
  })";
  CharacterDNA d;
  REQUIRE(dna_from_json(example, std::strlen(example), d) == DnaError::None);
  CHECK(d.seed == 918273u);
  CHECK(d.heritage.parent_b == 31);
  CHECK(CharacterDNA::get(d.body, "chest.size") == doctest::Approx(0.4f));
  CHECK(d.piercings.size() == 2);
  CHECK(d.meta.roles.size() == 2);
  CHECK(d.meta.roles[1].view() == "patrol");
  CHECK(d.prosthetics[0].level.view() == "below_knee");
}

TEST_CASE("dna: sanitize clamps ranges and drops unknown keys") {
  CharacterDNA d = random_dna(5);
  d.sex = 3.0f;
  d.skin.age = -4.0f;
  CharacterDNA::set(d.face, "nose.width", 9.0f);
  CharacterDNA::set(d.face, "made.up.key", 0.5f);
  d.hair.grey = std::numeric_limits<float>::quiet_NaN();
  const uint32_t changed = dna_sanitize(d, kTable);
  CHECK(changed == 5);
  CHECK(d.sex == 1.0f);
  CHECK(d.skin.age == 0.0f);
  CHECK(CharacterDNA::get(d.face, "nose.width") == 1.0f);
  CHECK(CharacterDNA::get(d.face, "made.up.key") == 0.0f);
  CHECK(d.hair.grey == 0.0f);
  CHECK(dna_sanitize(d, kTable) == 0);  // idempotent
}

TEST_CASE("dna: key hashes of the test table don't collide") {
  for (size_t i = 0; i < kTable.count; ++i)
    for (size_t j = i + 1; j < kTable.count; ++j) CHECK(dna_key_hash(kKeys[i]) != dna_key_hash(kKeys[j]));
}
