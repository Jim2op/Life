#include <kiln/core/hash_map.h>
#include <kiln/core/string_id.h>

#include <cstring>
#include <mutex>

namespace kiln::core {

namespace {

struct NameTable {
  std::mutex mutex;
  HashMap<StringId, const char*> names{default_allocator()};
  ~NameTable() {
    for (auto& e : names) default_allocator().deallocate(const_cast<char*>(e.value), std::strlen(e.value) + 1);
  }
};

NameTable& table() {
  static NameTable t;
  return t;
}

}  // namespace

StringId intern(std::string_view name) {
  const StringId id{name};
  NameTable& t = table();
  std::lock_guard lock(t.mutex);
  if (!t.names.contains(id)) {
    char* copy = static_cast<char*>(default_allocator().allocate(name.size() + 1, 1));
    std::memcpy(copy, name.data(), name.size());
    copy[name.size()] = '\0';
    t.names.insert(id, copy);
  }
  return id;
}

const char* debug_name(StringId id) {
  NameTable& t = table();
  std::lock_guard lock(t.mutex);
  const char* const* found = t.names.find(id);
  return found != nullptr ? *found : "?";
}

}  // namespace kiln::core
