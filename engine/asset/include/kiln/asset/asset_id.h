#pragma once

#include <cstdint>
#include <string_view>

namespace kiln::asset {

enum class AssetType : uint32_t {
  Unknown = 0,
  Mesh = 1,
  Texture = 2,
  Skeleton = 3,
  AnimClip = 4,
  Index = 5,  // the cooked asset registry
  Rig = 6,    // rig landmarks: where each joint sits on the morphed body (M8 skeleton fitter)
  Fit = 7,    // proxy fit: binds a proxy mesh (hair, brows, lashes) to the body it was made for (M10)
};

const char* asset_type_name(AssetType t);

// Identifies a cooked asset by its path relative to the cooked root, e.g. "characters/base/body.kmesh".
// The path is normalised (lower case, '/' separators) before hashing, so "Characters\Base\Body.KMESH"
// gives the same id. Deterministic across runs and machines (FNV-1a 64).
struct AssetId {
  uint64_t value = 0;

  static AssetId from_path(std::string_view path);
  constexpr bool valid() const { return value != 0; }
  friend constexpr bool operator==(AssetId a, AssetId b) { return a.value == b.value; }
  friend constexpr bool operator!=(AssetId a, AssetId b) { return a.value != b.value; }
};

}  // namespace kiln::asset
