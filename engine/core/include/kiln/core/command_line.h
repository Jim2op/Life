#pragma once

#include <cstdint>
#include <string_view>

namespace kiln::core {

// Read-only view over argv. Options are "--name"; an option's value is the next argument
// unless that argument is itself an option ("--..."). Does not allocate or copy argv.
class CommandLine {
 public:
  CommandLine(int argc, const char* const* argv) : argc_(argc), argv_(argv) {}

  bool has(std::string_view option) const;

  // Value after `option`, or `fallback` if the option is missing or has no value.
  std::string_view value(std::string_view option, std::string_view fallback = {}) const;

  // Integer value after `option`, or `fallback` if missing or not a whole decimal number.
  int64_t value_int(std::string_view option, int64_t fallback) const;

 private:
  int find(std::string_view option) const;  // index in argv, or -1

  int argc_;
  const char* const* argv_;
};

}  // namespace kiln::core
