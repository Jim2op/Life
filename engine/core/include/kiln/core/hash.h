#pragma once

#include <cstddef>
#include <cstdint>
#include <string_view>
#include <type_traits>

namespace kiln::core {

// FNV-1a 64-bit. constexpr, used for string IDs. Fine for short keys; use xxh64 for bulk data.
constexpr uint64_t fnv1a64(std::string_view text) {
  uint64_t h = 0xcbf29ce484222325ull;
  for (char c : text) {
    h ^= static_cast<uint8_t>(c);
    h *= 0x100000001b3ull;
  }
  return h;
}

// xxHash64 (reference algorithm, implemented here). Fast hash for asset bytes and content hashes.
uint64_t xxh64(const void* data, size_t size, uint64_t seed);

// splitmix64 finalizer: a cheap, well-distributed 64-bit mix.
constexpr uint64_t mix64(uint64_t x) {
  x ^= x >> 30;
  x *= 0xbf58476d1ce4e5b9ull;
  x ^= x >> 27;
  x *= 0x94d049bb133111ebull;
  x ^= x >> 31;
  return x;
}

constexpr uint64_t hash_combine(uint64_t seed, uint64_t value) {
  return mix64(seed ^ (value + 0x9e3779b97f4a7c15ull + (seed << 6) + (seed >> 2)));
}

// Hash functor used by HashMap. Specialize for your own key types.
template <typename T, typename Enable = void>
struct Hash;

template <typename T>
struct Hash<T, std::enable_if_t<std::is_integral_v<T> || std::is_enum_v<T>>> {
  constexpr uint64_t operator()(T v) const { return mix64(static_cast<uint64_t>(v)); }
};

template <typename T>
struct Hash<T*> {
  uint64_t operator()(const T* p) const { return mix64(reinterpret_cast<uintptr_t>(p)); }
};

}  // namespace kiln::core
