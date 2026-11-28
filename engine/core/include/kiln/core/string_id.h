#pragma once

#include <kiln/core/hash.h>

#include <cstdint>
#include <string_view>

namespace kiln::core {

// 64-bit hashed name (FNV-1a). Cheap to copy and compare; deterministic across runs and builds.
// The value 0 is reserved for "no id".
class StringId {
 public:
  constexpr StringId() = default;
  constexpr explicit StringId(std::string_view name) : value_(fnv1a64(name)) {}

  constexpr uint64_t value() const { return value_; }
  constexpr bool valid() const { return value_ != 0; }

  friend constexpr bool operator==(StringId a, StringId b) { return a.value_ == b.value_; }
  friend constexpr bool operator!=(StringId a, StringId b) { return a.value_ != b.value_; }
  friend constexpr bool operator<(StringId a, StringId b) { return a.value_ < b.value_; }

 private:
  uint64_t value_ = 0;
};

constexpr StringId operator""_sid(const char* text, size_t length) { return StringId{std::string_view{text, length}}; }

// Creates the id and remembers its text for debug_name(). Thread-safe. Use in tools, loaders and
// logging paths, not per frame.
StringId intern(std::string_view name);

// Text of an interned id, or "?" if it was never interned.
const char* debug_name(StringId id);

template <>
struct Hash<StringId> {
  constexpr uint64_t operator()(StringId id) const { return mix64(id.value()); }
};

}  // namespace kiln::core
