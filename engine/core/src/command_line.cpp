#include <kiln/core/command_line.h>

#include <charconv>

namespace kiln::core {

namespace {
bool is_option(std::string_view arg) { return arg.size() > 2 && arg[0] == '-' && arg[1] == '-'; }
}  // namespace

int CommandLine::find(std::string_view option) const {
  for (int i = 1; i < argc_; ++i) {  // argv[0] is the program name
    if (argv_[i] != nullptr && std::string_view{argv_[i]} == option) return i;
  }
  return -1;
}

bool CommandLine::has(std::string_view option) const { return find(option) >= 0; }

std::string_view CommandLine::value(std::string_view option, std::string_view fallback) const {
  const int i = find(option);
  if (i < 0 || i + 1 >= argc_ || argv_[i + 1] == nullptr) return fallback;
  const std::string_view next{argv_[i + 1]};
  return is_option(next) ? fallback : next;
}

int64_t CommandLine::value_int(std::string_view option, int64_t fallback) const {
  const std::string_view text = value(option);
  if (text.empty()) return fallback;
  int64_t result = 0;
  const auto [end, ec] = std::from_chars(text.data(), text.data() + text.size(), result);
  if (ec != std::errc{} || end != text.data() + text.size()) return fallback;
  return result;
}

}  // namespace kiln::core
