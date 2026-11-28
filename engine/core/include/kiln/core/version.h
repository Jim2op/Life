#pragma once

#include <string_view>

namespace kiln::core {

inline constexpr int kVersionMajor = 0;
inline constexpr int kVersionMinor = 0;
inline constexpr int kVersionPatch = 1;

// "major.minor.patch", static storage.
std::string_view version_string();

}  // namespace kiln::core
