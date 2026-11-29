#include <kiln/character/dna.h>
#include <kiln/core/hash.h>

#include <yyjson.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <initializer_list>

namespace kiln::character {

namespace {

// ---- Ranges and quantisation ------------------------------------------------------------------
constexpr float kAgeMax = 120.0f;

float clampf(float v, float lo, float hi) { return std::isnan(v) ? lo : std::min(hi, std::max(lo, v)); }

uint16_t q_unorm(float v, float lo, float hi) {
  const float t = (clampf(v, lo, hi) - lo) / (hi - lo);
  return static_cast<uint16_t>(std::lround(t * 65535.0f));
}
float dq_unorm(uint16_t q, float lo, float hi) { return lo + (hi - lo) * (static_cast<float>(q) / 65535.0f); }
int16_t q_snorm(float v) { return static_cast<int16_t>(std::lround(clampf(v, -1.0f, 1.0f) * 32767.0f)); }
float dq_snorm(int16_t q) { return std::max(-1.0f, static_cast<float>(q) / 32767.0f); }

bool key_less(const DnaValue& a, const DnaValue& b) { return a.key.view() < b.key.view(); }

// ---- Binary writer / reader (little-endian) ---------------------------------------------------
constexpr uint32_t kBinMagic = 0x414E444Bu;  // "KDNA"
constexpr size_t kBinHeader = 16;            // magic, schema u16, reserved u16, size u32, checksum u32

struct Writer {
  core::Array<uint8_t>& out;
  void u8(uint8_t v) { out.push_back(v); }
  void u16(uint16_t v) {
    u8(static_cast<uint8_t>(v));
    u8(static_cast<uint8_t>(v >> 8));
  }
  void u32(uint32_t v) {
    u16(static_cast<uint16_t>(v));
    u16(static_cast<uint16_t>(v >> 16));
  }
  void u64(uint64_t v) {
    u32(static_cast<uint32_t>(v));
    u32(static_cast<uint32_t>(v >> 32));
  }
  void unorm(float v, float lo = 0.0f, float hi = 1.0f) { u16(q_unorm(v, lo, hi)); }
  void snorm(float v) { u16(static_cast<uint16_t>(q_snorm(v))); }
  void text(std::string_view t) {  // capacities are <= 256, so the length fits u8 except notes
    u16(static_cast<uint16_t>(t.size()));
    for (char c : t) u8(static_cast<uint8_t>(c));
  }
};

struct Reader {
  const uint8_t* p;
  const uint8_t* end;
  bool ok = true;
  uint8_t u8() {
    if (p >= end) {
      ok = false;
      return 0;
    }
    return *p++;
  }
  uint16_t u16() {
    const uint16_t lo = u8();
    return static_cast<uint16_t>(lo | (u8() << 8));
  }
  uint32_t u32() {
    const uint32_t lo = u16();
    return lo | (static_cast<uint32_t>(u16()) << 16);
  }
  uint64_t u64() {
    const uint64_t lo = u32();
    return lo | (static_cast<uint64_t>(u32()) << 32);
  }
  float unorm(float lo = 0.0f, float hi = 1.0f) { return dq_unorm(u16(), lo, hi); }
  float snorm() { return dq_snorm(static_cast<int16_t>(u16())); }
  template <size_t N>
  bool text(DnaText<N>& out) {
    const uint16_t n = u16();
    if (!ok || n >= N || static_cast<size_t>(end - p) < n) {
      ok = false;
      return false;
    }
    std::memcpy(out.s, p, n);
    out.s[n] = '\0';
    p += n;
    return true;
  }
};

// ---- JSON helpers -----------------------------------------------------------------------------
float num(yyjson_val* obj, const char* key, float fallback, bool& ok) {
  yyjson_val* v = yyjson_obj_get(obj, key);
  if (!v) return fallback;
  if (!yyjson_is_num(v)) {
    ok = false;
    return fallback;
  }
  return static_cast<float>(yyjson_get_num(v));
}

template <size_t N>
DnaError str(yyjson_val* obj, const char* key, DnaText<N>& out) {
  yyjson_val* v = yyjson_obj_get(obj, key);
  if (!v) return DnaError::None;
  if (!yyjson_is_str(v)) return DnaError::Field;
  return out.set(std::string_view(yyjson_get_str(v), yyjson_get_len(v))) ? DnaError::None : DnaError::TooLong;
}

template <size_t N>
DnaError str_val(yyjson_val* v, DnaText<N>& out) {
  if (!yyjson_is_str(v)) return DnaError::Field;
  return out.set(std::string_view(yyjson_get_str(v), yyjson_get_len(v))) ? DnaError::None : DnaError::TooLong;
}

DnaError read_values(yyjson_val* obj, core::Array<DnaValue>& out) {
  out.clear();
  if (!obj) return DnaError::None;
  if (!yyjson_is_obj(obj)) return DnaError::Field;
  yyjson_obj_iter it = yyjson_obj_iter_with(obj);
  yyjson_val* k;
  while ((k = yyjson_obj_iter_next(&it))) {
    yyjson_val* v = yyjson_obj_iter_get_val(k);
    if (!yyjson_is_num(v)) return DnaError::Field;
    DnaValue dv;
    if (!dv.key.set(std::string_view(yyjson_get_str(k), yyjson_get_len(k)))) return DnaError::TooLong;
    dv.value = static_cast<float>(yyjson_get_num(v));
    out.push_back(dv);
  }
  std::sort(out.begin(), out.end(), key_less);
  // Duplicate keys in JSON: keep the last one written (yyjson keeps document order).
  for (size_t i = 1; i < out.size();) {
    if (out[i].key == out[i - 1].key) {
      // erase i-1 by shifting
      for (size_t j = i - 1; j + 1 < out.size(); ++j) out[j] = out[j + 1];
      out.pop_back();
    } else {
      ++i;
    }
  }
  return DnaError::None;
}

DnaError read_ids(yyjson_val* arr, core::Array<DnaId>& out) {
  out.clear();
  if (!arr) return DnaError::None;
  if (!yyjson_is_arr(arr)) return DnaError::Field;
  size_t i, n;
  yyjson_val* v;
  yyjson_arr_foreach(arr, i, n, v) {
    DnaId id;
    if (DnaError e = str_val(v, id); e != DnaError::None) return e;
    out.push_back(id);
  }
  return DnaError::None;
}

// ---- Migrations -------------------------------------------------------------------------------
// kMigrations[v] rewrites a schema-v document into schema v+1 in place. Schema 1 is the first
// shipped layout, so there is nothing to migrate yet; entry 0 (v0 -> v1) is unsupported.
using MigrateFn = bool (*)(yyjson_mut_doc* doc, yyjson_mut_val* root);
constexpr MigrateFn kMigrations[kDnaSchema] = {nullptr};

DnaError parse_doc(yyjson_doc* doc, CharacterDNA& out);

}  // namespace

CharacterDNA::CharacterDNA(core::Allocator& allocator)
    : face(allocator),
      body(allocator),
      overlays(allocator),
      outfit(allocator),
      accessories(allocator),
      piercings(allocator),
      prosthetics(allocator),
      meta(allocator) {}

float CharacterDNA::get(const core::Array<DnaValue>& list, std::string_view key) {
  const DnaValue* it = std::lower_bound(list.begin(), list.end(), key,
                                        [](const DnaValue& a, std::string_view k) { return a.key.view() < k; });
  return (it != list.end() && it->key.view() == key) ? it->value : 0.0f;
}

bool CharacterDNA::set(core::Array<DnaValue>& list, std::string_view key, float value) {
  DnaValue* it = std::lower_bound(list.begin(), list.end(), key,
                                  [](const DnaValue& a, std::string_view k) { return a.key.view() < k; });
  if (it != list.end() && it->key.view() == key) {
    it->value = value;
    return true;
  }
  DnaValue dv;
  if (!dv.key.set(key)) return false;
  dv.value = value;
  const size_t at = static_cast<size_t>(it - list.begin());
  list.push_back(dv);
  for (size_t j = list.size() - 1; j > at; --j) list[j] = list[j - 1];
  list[at] = dv;
  return true;
}

const char* dna_error_name(DnaError e) {
  switch (e) {
    case DnaError::None: return "none";
    case DnaError::Parse: return "parse";
    case DnaError::Schema: return "schema";
    case DnaError::Field: return "field";
    case DnaError::TooLong: return "too long";
    case DnaError::Binary: return "binary";
    case DnaError::Checksum: return "checksum";
    case DnaError::UnknownKey: return "unknown key";
  }
  return "?";
}

uint32_t dna_key_hash(std::string_view key) {
  uint32_t h = 2166136261u;
  for (char c : key) {
    h ^= static_cast<uint8_t>(c);
    h *= 16777619u;
  }
  return h;
}

// ---- JSON -------------------------------------------------------------------------------------
namespace {

DnaError parse_doc(yyjson_doc* doc, CharacterDNA& out) {
  yyjson_val* root = yyjson_doc_get_root(doc);
  if (!yyjson_is_obj(root)) return DnaError::Field;
  CharacterDNA d(out.face.allocator());
  bool ok = true;
  d.schema = kDnaSchema;
  if (yyjson_val* s = yyjson_obj_get(root, "seed")) {
    if (!yyjson_is_uint(s) && !yyjson_is_sint(s)) return DnaError::Field;
    d.seed = yyjson_is_uint(s) ? yyjson_get_uint(s) : static_cast<uint64_t>(yyjson_get_sint(s));
  }
  d.sex = num(root, "sex", d.sex, ok);
  if (yyjson_val* h = yyjson_obj_get(root, "heritage")) {
    if (!yyjson_is_obj(h)) return DnaError::Field;
    d.heritage.parent_a = static_cast<uint16_t>(clampf(num(h, "parentA", 0, ok), 0, 65535));
    d.heritage.parent_b = static_cast<uint16_t>(clampf(num(h, "parentB", 0, ok), 0, 65535));
    d.heritage.shape_mix = num(h, "shapeMix", d.heritage.shape_mix, ok);
    d.heritage.skin_mix = num(h, "skinMix", d.heritage.skin_mix, ok);
  }
  if (DnaError e = read_values(yyjson_obj_get(root, "face"), d.face); e != DnaError::None) return e;
  if (DnaError e = read_values(yyjson_obj_get(root, "body"), d.body); e != DnaError::None) return e;
  if (yyjson_val* s = yyjson_obj_get(root, "skin")) {
    if (!yyjson_is_obj(s)) return DnaError::Field;
    d.skin.melanin = num(s, "melanin", d.skin.melanin, ok);
    d.skin.hemoglobin = num(s, "hemoglobin", d.skin.hemoglobin, ok);
    d.skin.age = num(s, "age", d.skin.age, ok);
    d.skin.freckles = num(s, "freckles", d.skin.freckles, ok);
  }
  if (yyjson_val* e = yyjson_obj_get(root, "eyes")) {
    if (!yyjson_is_obj(e)) return DnaError::Field;
    d.eyes.iris = static_cast<uint16_t>(clampf(num(e, "iris", 0, ok), 0, 65535));
    d.eyes.iris_hue = num(e, "irisHue", d.eyes.iris_hue, ok);
  }
  if (yyjson_val* h = yyjson_obj_get(root, "hair")) {
    if (!yyjson_is_obj(h)) return DnaError::Field;
    if (DnaError e = str(h, "style", d.hair.style); e != DnaError::None) return e;
    d.hair.melanin = num(h, "melanin", d.hair.melanin, ok);
    d.hair.pheomelanin = num(h, "pheomelanin", d.hair.pheomelanin, ok);
    d.hair.grey = num(h, "grey", d.hair.grey, ok);
  }
  if (yyjson_val* a = yyjson_obj_get(root, "overlays")) {
    if (!yyjson_is_arr(a)) return DnaError::Field;
    size_t i, n;
    yyjson_val* v;
    yyjson_arr_foreach(a, i, n, v) {
      if (!yyjson_is_obj(v)) return DnaError::Field;
      DnaOverlay o;
      if (DnaError e = str(v, "id", o.id); e != DnaError::None) return e;
      o.opacity = num(v, "opacity", 1.0f, ok);
      d.overlays.push_back(o);
    }
  }
  if (DnaError e = read_ids(yyjson_obj_get(root, "outfit"), d.outfit); e != DnaError::None) return e;
  if (DnaError e = read_ids(yyjson_obj_get(root, "accessories"), d.accessories); e != DnaError::None) return e;
  if (yyjson_val* a = yyjson_obj_get(root, "piercings")) {
    if (!yyjson_is_arr(a)) return DnaError::Field;
    size_t i, n;
    yyjson_val* v;
    yyjson_arr_foreach(a, i, n, v) {
      if (!yyjson_is_obj(v)) return DnaError::Field;
      DnaPiercing p;
      if (DnaError e = str(v, "site", p.site); e != DnaError::None) return e;
      if (DnaError e = str(v, "item", p.item); e != DnaError::None) return e;
      d.piercings.push_back(p);
    }
  }
  if (yyjson_val* a = yyjson_obj_get(root, "prosthetics")) {
    if (!yyjson_is_arr(a)) return DnaError::Field;
    size_t i, n;
    yyjson_val* v;
    yyjson_arr_foreach(a, i, n, v) {
      if (!yyjson_is_obj(v)) return DnaError::Field;
      DnaProsthetic p;
      if (DnaError e = str(v, "limb", p.limb); e != DnaError::None) return e;
      if (DnaError e = str(v, "level", p.level); e != DnaError::None) return e;
      if (DnaError e = str(v, "style", p.style); e != DnaError::None) return e;
      d.prosthetics.push_back(p);
    }
  }
  if (yyjson_val* m = yyjson_obj_get(root, "meta")) {
    if (!yyjson_is_obj(m)) return DnaError::Field;
    if (DnaError e = str(m, "name", d.meta.name); e != DnaError::None) return e;
    if (DnaError e = str(m, "id", d.meta.id); e != DnaError::None) return e;
    if (DnaError e = str(m, "kind", d.meta.kind); e != DnaError::None) return e;
    if (DnaError e = read_ids(yyjson_obj_get(m, "roles"), d.meta.roles); e != DnaError::None) return e;
    if (DnaError e = str(m, "notes", d.meta.notes); e != DnaError::None) return e;
  }
  if (!ok) return DnaError::Field;
  out = d;
  return DnaError::None;
}

}  // namespace

DnaError dna_from_json(const char* text, size_t size, CharacterDNA& out) {
  yyjson_doc* doc = yyjson_read(text, size, 0);
  if (!doc) return DnaError::Parse;
  yyjson_val* root = yyjson_doc_get_root(doc);
  yyjson_val* sv = yyjson_obj_get(root, "schema");
  if (!sv || !yyjson_is_uint(sv)) {
    yyjson_doc_free(doc);
    return DnaError::Schema;
  }
  const uint64_t schema = yyjson_get_uint(sv);
  if (schema == 0 || schema > kDnaSchema) {
    yyjson_doc_free(doc);
    return DnaError::Schema;
  }
  if (schema < kDnaSchema) {
    // Upgrade step by step on a mutable copy, then parse the result.
    yyjson_mut_doc* mdoc = yyjson_doc_mut_copy(doc, nullptr);
    yyjson_doc_free(doc);
    doc = nullptr;
    if (!mdoc) return DnaError::Parse;
    for (uint64_t v = schema; v < kDnaSchema; ++v) {
      if (!kMigrations[v] || !kMigrations[v](mdoc, yyjson_mut_doc_get_root(mdoc))) {
        yyjson_mut_doc_free(mdoc);
        return DnaError::Schema;
      }
    }
    doc = yyjson_mut_doc_imut_copy(mdoc, nullptr);
    yyjson_mut_doc_free(mdoc);
    if (!doc) return DnaError::Parse;
  }
  const DnaError e = parse_doc(doc, out);
  yyjson_doc_free(doc);
  return e;
}

bool dna_to_json(const CharacterDNA& d, core::Array<char>& out) {
  yyjson_mut_doc* doc = yyjson_mut_doc_new(nullptr);
  if (!doc) return false;
  yyjson_mut_val* root = yyjson_mut_obj(doc);
  yyjson_mut_doc_set_root(doc, root);
  auto add_num = [&](yyjson_mut_val* obj, const char* key, float v) {
    // Round to 6 significant digits so output is stable and readable.
    char buf[32];
    std::snprintf(buf, sizeof buf, "%.6g", static_cast<double>(v));
    yyjson_mut_obj_add_real(doc, obj, key, std::strtod(buf, nullptr));
  };
  auto add_str = [&](yyjson_mut_val* obj, const char* key, std::string_view s) {
    yyjson_mut_obj_add_strncpy(doc, obj, key, s.data(), s.size());
  };
  auto values = [&](const char* key, const core::Array<DnaValue>& list) {
    yyjson_mut_val* o = yyjson_mut_obj_add_obj(doc, root, key);
    for (const DnaValue& v : list) {
      char buf[32];
      std::snprintf(buf, sizeof buf, "%.6g", static_cast<double>(v.value));
      yyjson_mut_obj_add(o, yyjson_mut_strncpy(doc, v.key.s, v.key.view().size()),
                         yyjson_mut_real(doc, std::strtod(buf, nullptr)));
    }
  };
  auto ids = [&](yyjson_mut_val* obj, const char* key, const core::Array<DnaId>& list) {
    yyjson_mut_val* a = yyjson_mut_obj_add_arr(doc, obj, key);
    for (const DnaId& id : list) yyjson_mut_arr_add_strncpy(doc, a, id.s, id.view().size());
  };

  yyjson_mut_obj_add_uint(doc, root, "schema", kDnaSchema);
  yyjson_mut_obj_add_uint(doc, root, "seed", d.seed);
  add_num(root, "sex", d.sex);
  yyjson_mut_val* h = yyjson_mut_obj_add_obj(doc, root, "heritage");
  yyjson_mut_obj_add_uint(doc, h, "parentA", d.heritage.parent_a);
  yyjson_mut_obj_add_uint(doc, h, "parentB", d.heritage.parent_b);
  add_num(h, "shapeMix", d.heritage.shape_mix);
  add_num(h, "skinMix", d.heritage.skin_mix);
  values("face", d.face);
  values("body", d.body);
  yyjson_mut_val* s = yyjson_mut_obj_add_obj(doc, root, "skin");
  add_num(s, "melanin", d.skin.melanin);
  add_num(s, "hemoglobin", d.skin.hemoglobin);
  add_num(s, "age", d.skin.age);
  add_num(s, "freckles", d.skin.freckles);
  yyjson_mut_val* e = yyjson_mut_obj_add_obj(doc, root, "eyes");
  yyjson_mut_obj_add_uint(doc, e, "iris", d.eyes.iris);
  add_num(e, "irisHue", d.eyes.iris_hue);
  yyjson_mut_val* hr = yyjson_mut_obj_add_obj(doc, root, "hair");
  add_str(hr, "style", d.hair.style.view());
  add_num(hr, "melanin", d.hair.melanin);
  add_num(hr, "pheomelanin", d.hair.pheomelanin);
  add_num(hr, "grey", d.hair.grey);
  yyjson_mut_val* ov = yyjson_mut_obj_add_arr(doc, root, "overlays");
  for (const DnaOverlay& o : d.overlays) {
    yyjson_mut_val* x = yyjson_mut_arr_add_obj(doc, ov);
    add_str(x, "id", o.id.view());
    add_num(x, "opacity", o.opacity);
  }
  ids(root, "outfit", d.outfit);
  ids(root, "accessories", d.accessories);
  yyjson_mut_val* pc = yyjson_mut_obj_add_arr(doc, root, "piercings");
  for (const DnaPiercing& p : d.piercings) {
    yyjson_mut_val* x = yyjson_mut_arr_add_obj(doc, pc);
    add_str(x, "site", p.site.view());
    add_str(x, "item", p.item.view());
  }
  yyjson_mut_val* pr = yyjson_mut_obj_add_arr(doc, root, "prosthetics");
  for (const DnaProsthetic& p : d.prosthetics) {
    yyjson_mut_val* x = yyjson_mut_arr_add_obj(doc, pr);
    add_str(x, "limb", p.limb.view());
    add_str(x, "level", p.level.view());
    add_str(x, "style", p.style.view());
  }
  yyjson_mut_val* m = yyjson_mut_obj_add_obj(doc, root, "meta");
  add_str(m, "name", d.meta.name.view());
  add_str(m, "id", d.meta.id.view());
  add_str(m, "kind", d.meta.kind.view());
  ids(m, "roles", d.meta.roles);
  add_str(m, "notes", d.meta.notes.view());

  size_t len = 0;
  char* text = yyjson_mut_write(doc, YYJSON_WRITE_PRETTY_TWO_SPACES | YYJSON_WRITE_NEWLINE_AT_END, &len);
  yyjson_mut_doc_free(doc);
  if (!text) return false;
  out.clear();
  out.reserve(len + 1);
  for (size_t i = 0; i < len; ++i) out.push_back(text[i]);
  out.push_back('\0');
  out.pop_back();  // keep a terminator in capacity without counting it
  std::free(text);
  return true;
}

// ---- Binary -----------------------------------------------------------------------------------
bool dna_to_binary(const CharacterDNA& d, core::Array<uint8_t>& out) {
  out.clear();
  Writer w{out};
  w.u32(kBinMagic);
  w.u16(static_cast<uint16_t>(kDnaSchema));
  w.u16(0);
  w.u32(0);  // payload size, patched below
  w.u32(0);  // checksum, patched below
  w.u64(d.seed);
  w.unorm(d.sex);
  w.u16(d.heritage.parent_a);
  w.u16(d.heritage.parent_b);
  w.unorm(d.heritage.shape_mix);
  w.unorm(d.heritage.skin_mix);
  for (const core::Array<DnaValue>* list : {&d.face, &d.body}) {
    if (list->size() > 0xFFFF) return false;
    w.u16(static_cast<uint16_t>(list->size()));
    for (const DnaValue& v : *list) {
      w.u32(dna_key_hash(v.key.view()));
      w.snorm(v.value);
    }
  }
  w.unorm(d.skin.melanin);
  w.unorm(d.skin.hemoglobin);
  w.unorm(d.skin.age, 0.0f, kAgeMax);
  w.unorm(d.skin.freckles);
  w.u16(d.eyes.iris);
  w.snorm(d.eyes.iris_hue);
  w.text(d.hair.style.view());
  w.unorm(d.hair.melanin);
  w.unorm(d.hair.pheomelanin);
  w.unorm(d.hair.grey);
  if (d.overlays.size() > 0xFFFF || d.outfit.size() > 0xFFFF || d.accessories.size() > 0xFFFF ||
      d.piercings.size() > 0xFFFF || d.prosthetics.size() > 0xFFFF || d.meta.roles.size() > 0xFFFF)
    return false;
  w.u16(static_cast<uint16_t>(d.overlays.size()));
  for (const DnaOverlay& o : d.overlays) {
    w.text(o.id.view());
    w.unorm(o.opacity);
  }
  w.u16(static_cast<uint16_t>(d.outfit.size()));
  for (const DnaId& id : d.outfit) w.text(id.view());
  w.u16(static_cast<uint16_t>(d.accessories.size()));
  for (const DnaId& id : d.accessories) w.text(id.view());
  w.u16(static_cast<uint16_t>(d.piercings.size()));
  for (const DnaPiercing& p : d.piercings) {
    w.text(p.site.view());
    w.text(p.item.view());
  }
  w.u16(static_cast<uint16_t>(d.prosthetics.size()));
  for (const DnaProsthetic& p : d.prosthetics) {
    w.text(p.limb.view());
    w.text(p.level.view());
    w.text(p.style.view());
  }
  w.text(d.meta.name.view());
  w.text(d.meta.id.view());
  w.text(d.meta.kind.view());
  w.u16(static_cast<uint16_t>(d.meta.roles.size()));
  for (const DnaId& id : d.meta.roles) w.text(id.view());
  w.text(d.meta.notes.view());

  const uint32_t payload = static_cast<uint32_t>(out.size() - kBinHeader);
  const uint32_t check = static_cast<uint32_t>(core::xxh64(out.data() + kBinHeader, payload, 0));
  for (int i = 0; i < 4; ++i) {
    out[8 + i] = static_cast<uint8_t>(payload >> (8 * i));
    out[12 + i] = static_cast<uint8_t>(check >> (8 * i));
  }
  return true;
}

DnaError dna_from_binary(const uint8_t* data, size_t size, const DnaKeyTable& keys, CharacterDNA& out) {
  if (!data || size < kBinHeader) return DnaError::Binary;
  Reader h{data, data + kBinHeader};
  if (h.u32() != kBinMagic) return DnaError::Binary;
  const uint16_t schema = h.u16();
  h.u16();
  const uint32_t payload = h.u32();
  const uint32_t check = h.u32();
  if (schema == 0 || schema > kDnaSchema) return DnaError::Schema;
  // Older binary schemas would be decoded by their own reader and migrated here; none exist yet.
  if (schema != kDnaSchema) return DnaError::Schema;
  if (payload != size - kBinHeader) return DnaError::Binary;
  if (static_cast<uint32_t>(core::xxh64(data + kBinHeader, payload, 0)) != check) return DnaError::Checksum;

  Reader r{data + kBinHeader, data + size};
  CharacterDNA d(out.face.allocator());
  d.seed = r.u64();
  d.sex = r.unorm();
  d.heritage.parent_a = r.u16();
  d.heritage.parent_b = r.u16();
  d.heritage.shape_mix = r.unorm();
  d.heritage.skin_mix = r.unorm();
  for (core::Array<DnaValue>* list : {&d.face, &d.body}) {
    const uint16_t n = r.u16();
    for (uint16_t i = 0; i < n && r.ok; ++i) {
      const uint32_t hash = r.u32();
      const float v = r.snorm();
      const std::string_view* name = nullptr;
      for (size_t k = 0; k < keys.count; ++k)
        if (dna_key_hash(keys.keys[k]) == hash) {
          name = &keys.keys[k];
          break;
        }
      if (!name) return DnaError::UnknownKey;
      if (!CharacterDNA::set(*list, *name, v)) return DnaError::TooLong;
    }
  }
  d.skin.melanin = r.unorm();
  d.skin.hemoglobin = r.unorm();
  d.skin.age = r.unorm(0.0f, kAgeMax);
  d.skin.freckles = r.unorm();
  d.eyes.iris = r.u16();
  d.eyes.iris_hue = r.snorm();
  r.text(d.hair.style);
  d.hair.melanin = r.unorm();
  d.hair.pheomelanin = r.unorm();
  d.hair.grey = r.unorm();
  for (uint16_t i = 0, n = r.u16(); i < n && r.ok; ++i) {
    DnaOverlay o;
    r.text(o.id);
    o.opacity = r.unorm();
    d.overlays.push_back(o);
  }
  for (core::Array<DnaId>* list : {&d.outfit, &d.accessories})
    for (uint16_t i = 0, n = r.u16(); i < n && r.ok; ++i) {
      DnaId id;
      r.text(id);
      list->push_back(id);
    }
  for (uint16_t i = 0, n = r.u16(); i < n && r.ok; ++i) {
    DnaPiercing p;
    r.text(p.site);
    r.text(p.item);
    d.piercings.push_back(p);
  }
  for (uint16_t i = 0, n = r.u16(); i < n && r.ok; ++i) {
    DnaProsthetic p;
    r.text(p.limb);
    r.text(p.level);
    r.text(p.style);
    d.prosthetics.push_back(p);
  }
  r.text(d.meta.name);
  r.text(d.meta.id);
  r.text(d.meta.kind);
  for (uint16_t i = 0, n = r.u16(); i < n && r.ok; ++i) {
    DnaId id;
    r.text(id);
    d.meta.roles.push_back(id);
  }
  r.text(d.meta.notes);
  if (!r.ok || r.p != r.end) return DnaError::Binary;
  out = d;
  return DnaError::None;
}

// ---- Share code (base64url, no padding) ------------------------------------------------------
namespace {
constexpr char kB64[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_";
int b64_value(char c) {
  if (c >= 'A' && c <= 'Z') return c - 'A';
  if (c >= 'a' && c <= 'z') return c - 'a' + 26;
  if (c >= '0' && c <= '9') return c - '0' + 52;
  if (c == '-') return 62;
  if (c == '_') return 63;
  return -1;
}
}  // namespace

bool dna_to_share_code(const CharacterDNA& dna, core::Array<char>& out) {
  core::Array<uint8_t> bin(out.allocator());
  if (!dna_to_binary(dna, bin)) return false;
  out.clear();
  uint32_t acc = 0;
  int bits = 0;
  for (uint8_t b : bin) {
    acc = (acc << 8) | b;
    bits += 8;
    while (bits >= 6) {
      bits -= 6;
      out.push_back(kB64[(acc >> bits) & 63]);
    }
  }
  if (bits > 0) out.push_back(kB64[(acc << (6 - bits)) & 63]);
  return true;
}

DnaError dna_from_share_code(std::string_view code, const DnaKeyTable& keys, CharacterDNA& out) {
  core::Array<uint8_t> bin(out.face.allocator());
  uint32_t acc = 0;
  int bits = 0;
  for (char c : code) {
    const int v = b64_value(c);
    if (v < 0) return DnaError::Parse;
    acc = (acc << 6) | static_cast<uint32_t>(v);
    bits += 6;
    if (bits >= 8) {
      bits -= 8;
      bin.push_back(static_cast<uint8_t>(acc >> bits));
    }
  }
  return dna_from_binary(bin.data(), bin.size(), keys, out);
}

// ---- Sanitise / compare -----------------------------------------------------------------------
uint32_t dna_sanitize(CharacterDNA& d, const DnaKeyTable& keys) {
  uint32_t changed = 0;
  auto fix = [&](float& v, float lo, float hi) {
    const float c = clampf(v, lo, hi);
    if (c != v) {
      v = c;
      ++changed;
    }
  };
  fix(d.sex, 0, 1);
  fix(d.heritage.shape_mix, 0, 1);
  fix(d.heritage.skin_mix, 0, 1);
  for (core::Array<DnaValue>* list : {&d.face, &d.body}) {
    for (size_t i = 0; i < list->size();) {
      bool known = keys.count == 0;
      for (size_t k = 0; k < keys.count && !known; ++k) known = keys.keys[k] == (*list)[i].key.view();
      if (!known) {
        for (size_t j = i; j + 1 < list->size(); ++j) (*list)[j] = (*list)[j + 1];
        list->pop_back();
        ++changed;
        continue;
      }
      fix((*list)[i].value, -1, 1);
      ++i;
    }
  }
  fix(d.skin.melanin, 0, 1);
  fix(d.skin.hemoglobin, 0, 1);
  fix(d.skin.age, 0, kAgeMax);
  fix(d.skin.freckles, 0, 1);
  fix(d.eyes.iris_hue, -1, 1);
  fix(d.hair.melanin, 0, 1);
  fix(d.hair.pheomelanin, 0, 1);
  fix(d.hair.grey, 0, 1);
  for (DnaOverlay& o : d.overlays) fix(o.opacity, 0, 1);
  return changed;
}

float dna_max_difference(const CharacterDNA& a, const CharacterDNA& b, bool* text_equal) {
  float m = 0;
  bool eq = a.seed == b.seed && a.heritage.parent_a == b.heritage.parent_a &&
            a.heritage.parent_b == b.heritage.parent_b && a.eyes.iris == b.eyes.iris;
  auto d = [&](float x, float y, float scale = 1.0f) { m = std::max(m, std::fabs(x - y) / scale); };
  d(a.sex, b.sex);
  d(a.heritage.shape_mix, b.heritage.shape_mix);
  d(a.heritage.skin_mix, b.heritage.skin_mix);
  for (int which = 0; which < 2; ++which) {
    const core::Array<DnaValue>& la = which ? a.body : a.face;
    const core::Array<DnaValue>& lb = which ? b.body : b.face;
    if (la.size() != lb.size()) {
      eq = false;
      continue;
    }
    for (size_t i = 0; i < la.size(); ++i) {
      eq = eq && la[i].key == lb[i].key;
      d(la[i].value, lb[i].value);
    }
  }
  d(a.skin.melanin, b.skin.melanin);
  d(a.skin.hemoglobin, b.skin.hemoglobin);
  d(a.skin.age, b.skin.age, kAgeMax);
  d(a.skin.freckles, b.skin.freckles);
  d(a.eyes.iris_hue, b.eyes.iris_hue);
  eq = eq && a.hair.style == b.hair.style;
  d(a.hair.melanin, b.hair.melanin);
  d(a.hair.pheomelanin, b.hair.pheomelanin);
  d(a.hair.grey, b.hair.grey);
  eq = eq && a.overlays.size() == b.overlays.size();
  for (size_t i = 0; eq && i < a.overlays.size(); ++i) {
    eq = a.overlays[i].id == b.overlays[i].id;
    d(a.overlays[i].opacity, b.overlays[i].opacity);
  }
  auto same_ids = [](const core::Array<DnaId>& x, const core::Array<DnaId>& y) {
    if (x.size() != y.size()) return false;
    for (size_t i = 0; i < x.size(); ++i)
      if (!(x[i] == y[i])) return false;
    return true;
  };
  eq = eq && same_ids(a.outfit, b.outfit) && same_ids(a.accessories, b.accessories) &&
       same_ids(a.meta.roles, b.meta.roles);
  eq = eq && a.piercings.size() == b.piercings.size() && a.prosthetics.size() == b.prosthetics.size();
  for (size_t i = 0; eq && i < a.piercings.size(); ++i)
    eq = a.piercings[i].site == b.piercings[i].site && a.piercings[i].item == b.piercings[i].item;
  for (size_t i = 0; eq && i < a.prosthetics.size(); ++i)
    eq = a.prosthetics[i].limb == b.prosthetics[i].limb && a.prosthetics[i].level == b.prosthetics[i].level &&
         a.prosthetics[i].style == b.prosthetics[i].style;
  eq = eq && a.meta.name == b.meta.name && a.meta.id == b.meta.id && a.meta.kind == b.meta.kind &&
       a.meta.notes == b.meta.notes;
  if (text_equal) *text_equal = eq;
  return m;
}

}  // namespace kiln::character
