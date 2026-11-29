#pragma once

// CharacterDNA: the canonical description of a character (sub-plan 01 §4, M8). Headless-safe: the
// server validates DNA it receives and builds the same character from it.
//
// Three forms, all lossless within quantisation:
//   JSON   - text for tools, `data/characters/*.dna.json` and debugging (keys sorted, stable output)
//   binary - about 1 KB, quantised to 16 bits per value, for the network and save games
//   share  - base64url of the binary, for players to copy and paste
//
// Face and body values are sparse lists of (catalogue key, value in -1..1), kept sorted by key so
// iteration order is deterministic. The binary form stores keys as 32-bit FNV-1a hashes, so
// decoding needs the key table of the slider catalogues (DnaKeyTable) to recover the names.
//
// Schema changes bump kDnaSchema and add a migration step (dna.cpp, kMigrations) that rewrites
// older JSON into the new layout (CLAUDE.md rule). The binary form carries the schema too.

#include <kiln/core/array.h>

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string_view>

namespace kiln::character {

inline constexpr uint32_t kDnaSchema = 1;

// Fixed-capacity, NUL-terminated text (no heap). set() fails if `text` doesn't fit.
template <size_t N>
struct DnaText {
  char s[N] = {};
  bool set(std::string_view text) {
    if (text.size() >= N) return false;
    std::memcpy(s, text.data(), text.size());
    s[text.size()] = '\0';
    return true;
  }
  std::string_view view() const { return std::string_view(s); }
  bool empty() const { return s[0] == '\0'; }
  bool operator==(const DnaText& o) const { return view() == o.view(); }
};
using DnaId = DnaText<48>;

struct DnaValue {
  DnaId key;
  float value = 0.0f;  // -1..1
};
struct DnaOverlay {
  DnaId id;
  float opacity = 1.0f;  // 0..1
};
struct DnaPiercing {
  DnaId site;
  DnaId item;
};
struct DnaProsthetic {
  DnaId limb;   // e.g. "leg_l"
  DnaId level;  // e.g. "below_knee"
  DnaId style;  // e.g. "blade_01:carbon"
};

struct CharacterDNA {
  explicit CharacterDNA(core::Allocator& allocator = core::default_allocator());

  uint32_t schema = kDnaSchema;
  uint64_t seed = 0;
  float sex = 0.0f;  // 0 = male, 1 = female, continuous

  struct Heritage {
    uint16_t parent_a = 0, parent_b = 0;
    float shape_mix = 0.5f, skin_mix = 0.5f;  // 0..1
  } heritage;

  core::Array<DnaValue> face;  // sorted by key
  core::Array<DnaValue> body;  // sorted by key

  struct Skin {
    float melanin = 0.5f, hemoglobin = 0.5f;  // 0..1
    float age = 30.0f;                        // years, 0..120
    float freckles = 0.0f;                    // 0..1
  } skin;

  struct Eyes {
    uint16_t iris = 0;
    float iris_hue = 0.0f;  // -1..1
  } eyes;

  struct Hair {
    DnaId style;
    float melanin = 0.5f, pheomelanin = 0.1f, grey = 0.0f;  // 0..1
  } hair;

  core::Array<DnaOverlay> overlays;
  core::Array<DnaId> outfit;
  core::Array<DnaId> accessories;
  core::Array<DnaPiercing> piercings;
  core::Array<DnaProsthetic> prosthetics;

  struct Meta {
    explicit Meta(core::Allocator& allocator) : roles(allocator) {}
    DnaText<64> name;
    DnaId id;
    DnaId kind;  // "player_preset" | "npc" | "" (M11b)
    core::Array<DnaId> roles;
    DnaText<256> notes;
  } meta;

  // Sorted-list access. get() returns 0 (the default) for a missing key; set() inserts in order.
  static float get(const core::Array<DnaValue>& list, std::string_view key);
  static bool set(core::Array<DnaValue>& list, std::string_view key, float value);
};

enum class DnaError : uint8_t {
  None,
  Parse,       // not valid JSON / base64
  Schema,      // missing, unsupported or newer schema
  Field,       // a field has the wrong type or shape
  TooLong,     // a text field doesn't fit its capacity
  Binary,      // truncated or malformed binary
  Checksum,    // binary checksum mismatch
  UnknownKey,  // binary key hash not in the key table
};
const char* dna_error_name(DnaError e);

// Key names the binary form can resolve (normally every key of the body and face catalogues).
struct DnaKeyTable {
  const std::string_view* keys = nullptr;
  size_t count = 0;
};
uint32_t dna_key_hash(std::string_view key);  // FNV-1a 32-bit

// JSON. Parsing runs schema migrations first; output is stable (same DNA -> same bytes).
DnaError dna_from_json(const char* text, size_t size, CharacterDNA& out);
bool dna_to_json(const CharacterDNA& dna, core::Array<char>& out);

// Binary (quantised). Encoding fails only if a list is too long for the format (> 65535 entries).
bool dna_to_binary(const CharacterDNA& dna, core::Array<uint8_t>& out);
DnaError dna_from_binary(const uint8_t* data, size_t size, const DnaKeyTable& keys, CharacterDNA& out);

// Share code: base64url of the binary (no padding).
bool dna_to_share_code(const CharacterDNA& dna, core::Array<char>& out);
DnaError dna_from_share_code(std::string_view code, const DnaKeyTable& keys, CharacterDNA& out);

// Clamps every value into its valid range and drops face/body keys not in `keys` (when keys.count
// > 0). Servers run this on any DNA a client sends. Returns how many values were changed or dropped.
uint32_t dna_sanitize(CharacterDNA& dna, const DnaKeyTable& keys);

// Largest difference between two DNAs' numeric values (0 if identical), and whether every text and
// list matches exactly. Used by round-trip tests.
float dna_max_difference(const CharacterDNA& a, const CharacterDNA& b, bool* text_equal);

}  // namespace kiln::character
