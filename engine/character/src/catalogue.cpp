#include <kiln/character/catalogue.h>
#include <kiln/core/string_id.h>

#include <yyjson.h>

namespace kiln::character {

SliderCatalogue::SliderCatalogue(core::Allocator& allocator) : sliders_(allocator), keys_(allocator) {}

uint64_t morph_id_for_target(std::string_view target_path) {
  char buf[160];
  if (target_path.size() >= sizeof buf) return 0;
  for (size_t i = 0; i < target_path.size(); ++i) buf[i] = target_path[i] == '/' ? '.' : target_path[i];
  return core::StringId(std::string_view(buf, target_path.size())).value();
}

namespace {

template <size_t N>
bool get_text(yyjson_val* obj, const char* key, DnaText<N>& out, bool required) {
  yyjson_val* v = yyjson_obj_get(obj, key);
  if (!v) return !required;
  return yyjson_is_str(v) && out.set(std::string_view(yyjson_get_str(v), yyjson_get_len(v)));
}

bool read_targets(yyjson_val* arr, core::Array<SliderTarget>& out) {
  if (!arr) return true;
  if (!yyjson_is_arr(arr)) return false;
  size_t i, n;
  yyjson_val* v;
  yyjson_arr_foreach(arr, i, n, v) {
    yyjson_val* t = yyjson_obj_get(v, "target");
    yyjson_val* w = yyjson_obj_get(v, "weight");
    if (!yyjson_is_str(t)) return false;
    SliderTarget st;
    st.morph = morph_id_for_target(std::string_view(yyjson_get_str(t), yyjson_get_len(t)));
    if (st.morph == 0) return false;
    st.weight = w && yyjson_is_num(w) ? static_cast<float>(yyjson_get_num(w)) : 1.0f;
    out.push_back(st);
  }
  return true;
}

bool parse_macro(std::string_view m, SliderDef& d) {
  if (m == "height") d.macro = MacroVar::Height;
  else if (m == "weight") d.macro = MacroVar::Weight;
  else if (m == "muscle") d.macro = MacroVar::Muscle;
  else if (m == "proportions") d.macro = MacroVar::Proportions;
  else if (m == "cupsize") d.macro = MacroVar::CupSize;
  else if (m == "firmness") d.macro = MacroVar::Firmness;
  else if (m.substr(0, 5) == "race:") {
    d.macro = MacroVar::Race;
    return d.race.set(m.substr(5));
  } else {
    return false;
  }
  return true;
}

}  // namespace

bool SliderCatalogue::load_json(const char* text, size_t size, SliderSet set, const char** error) {
  auto fail = [&](const char* why) {
    if (error) *error = why;
    return false;
  };
  yyjson_doc* doc = yyjson_read(text, size, 0);
  if (!doc) return fail("not valid JSON");
  yyjson_val* root = yyjson_doc_get_root(doc);
  yyjson_val* ver = yyjson_obj_get(root, "version");
  yyjson_val* arr = yyjson_obj_get(root, "sliders");
  if (!yyjson_is_uint(ver) || yyjson_get_uint(ver) != 1 || !yyjson_is_arr(arr)) {
    yyjson_doc_free(doc);
    return fail("unsupported catalogue version or no 'sliders' array");
  }
  core::Array<SliderDef> added(sliders_.allocator());
  size_t i, n;
  yyjson_val* v;
  const char* why = nullptr;
  yyjson_arr_foreach(arr, i, n, v) {
    SliderDef d(sliders_.allocator());
    d.set = set;
    if (!get_text(v, "key", d.key, true) || !get_text(v, "group", d.group, false) ||
        !get_text(v, "name", d.name, false) || !get_text(v, "region", d.region, false)) {
      why = "slider text field missing or too long";
      break;
    }
    if (yyjson_val* s = yyjson_obj_get(v, "symmetric")) d.symmetric = yyjson_get_bool(s);
    if (yyjson_obj_get(v, "macro")) {
      d.range_lo = 0.0f;
      d.range_hi = 1.0f;
    }
    if (yyjson_val* r = yyjson_obj_get(v, "range")) {
      if (yyjson_arr_size(r) != 2 || !yyjson_is_num(yyjson_arr_get(r, 0)) || !yyjson_is_num(yyjson_arr_get(r, 1))) {
        why = "bad range";
        break;
      }
      d.range_lo = static_cast<float>(yyjson_get_num(yyjson_arr_get(r, 0)));
      d.range_hi = static_cast<float>(yyjson_get_num(yyjson_arr_get(r, 1)));
    }
    if (yyjson_val* m = yyjson_obj_get(v, "macro")) {
      if (!yyjson_is_str(m) || !parse_macro(std::string_view(yyjson_get_str(m), yyjson_get_len(m)), d)) {
        why = "unknown macro variable";
        break;
      }
    } else if (!read_targets(yyjson_obj_get(v, "minus"), d.minus) ||
               !read_targets(yyjson_obj_get(v, "plus"), d.plus)) {
      why = "bad minus/plus target list";
      break;
    }
    added.push_back(static_cast<SliderDef&&>(d));
  }
  yyjson_doc_free(doc);
  if (why) return fail(why);
  // Duplicate keys or 32-bit hash collisions (the binary DNA stores key hashes) are errors.
  for (size_t a = 0; a < added.size(); ++a) {
    const uint32_t ha = dna_key_hash(added[a].key.view());
    for (size_t b = 0; b < sliders_.size(); ++b)
      if (dna_key_hash(sliders_[b].key.view()) == ha) return fail("duplicate key or key-hash collision");
    for (size_t b = 0; b < a; ++b)
      if (dna_key_hash(added[b].key.view()) == ha) return fail("duplicate key or key-hash collision");
  }
  for (SliderDef& d : added) sliders_.push_back(static_cast<SliderDef&&>(d));
  rebuild_keys();
  return true;
}

void SliderCatalogue::rebuild_keys() {
  keys_.clear();
  for (const SliderDef& d : sliders_) keys_.push_back(d.key.view());
}

const SliderDef* SliderCatalogue::find(std::string_view key) const {
  for (const SliderDef& d : sliders_)
    if (d.key.view() == key) return &d;
  return nullptr;
}

}  // namespace kiln::character
