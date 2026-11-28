#include <doctest/doctest.h>
#include <kiln/core/hash.h>
#include <kiln/core/string_id.h>

#include <cstring>
#include <set>
#include <string>

using namespace kiln::core;

TEST_CASE("fnv1a64: known vectors") {
  CHECK(fnv1a64("") == 0xcbf29ce484222325ull);
  CHECK(fnv1a64("a") == 0xaf63dc4c8601ec8cull);
  CHECK(fnv1a64("foobar") == 0x85944171f73967e8ull);
}

TEST_CASE("fnv1a64: usable at compile time") {
  constexpr uint64_t h = fnv1a64("kiln");
  static_assert(h == fnv1a64("kiln"));
  CHECK(h != fnv1a64("Kiln"));
}

TEST_CASE("xxh64: known vectors (seed 0)") {
  CHECK(xxh64("", 0, 0) == 0xef46db3751d8e999ull);
  CHECK(xxh64("a", 1, 0) == 0xd24ec4f1a98c6e5bull);
  CHECK(xxh64("abc", 3, 0) == 0x44bc2cf5ad770999ull);
}

TEST_CASE("xxh64: long input exercises the 32-byte stripe loop") {
  const char* text = "Nobody inspects the spammish repetition";  // 39 bytes
  CHECK(xxh64(text, std::strlen(text), 0) == 0xfbcea83c8a378bf1ull);
}

TEST_CASE("xxh64: seed changes the result") {
  CHECK(xxh64("abc", 3, 0) != xxh64("abc", 3, 1));
}

TEST_CASE("hash_combine is order dependent") {
  CHECK(hash_combine(1, 2) != hash_combine(2, 1));
  CHECK(hash_combine(1, 2) == hash_combine(1, 2));
}

TEST_CASE("Hash<integers> spreads sequential keys") {
  std::set<uint64_t> low_bits;
  for (uint32_t i = 0; i < 1024; ++i) low_bits.insert(Hash<uint32_t>{}(i) & 1023);
  CHECK(low_bits.size() > 600);  // a random function gives ~647 distinct buckets
}

TEST_CASE("string id: compile-time literal equals runtime hash") {
  constexpr StringId a = "player.head"_sid;
  const std::string runtime = "player.head";
  CHECK(a == StringId{runtime});
  CHECK(a.value() == fnv1a64("player.head"));
}

TEST_CASE("string id: distinct names and empty id") {
  CHECK("jaw.width"_sid != "jaw.height"_sid);
  CHECK_FALSE(StringId{}.valid());
  CHECK(StringId{"x"}.valid());
}

TEST_CASE("string id: no collisions across 20k generated names") {
  std::set<uint64_t> seen;
  char name[64];
  for (int i = 0; i < 20000; ++i) {
    std::snprintf(name, sizeof(name), "asset/mesh_%d.kmesh", i);
    seen.insert(StringId{name}.value());
  }
  CHECK(seen.size() == 20000);
}

TEST_CASE("string id: debug name lookup") {
  const StringId id = intern("debug.lookup.name");
  CHECK(std::strcmp(debug_name(id), "debug.lookup.name") == 0);
  CHECK(std::strcmp(debug_name(StringId{"never.interned.zzz"}), "?") == 0);
}
