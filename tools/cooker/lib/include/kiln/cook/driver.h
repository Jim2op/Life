#pragma once

#include <string>
#include <vector>

namespace kiln::cook {

// Bump when cooker logic changes in a way that changes outputs: forces a full re-cook.
inline constexpr unsigned kCookerVersion = 2;  // 2: OBJ groups, gzipped targets

struct CookOptions {
  std::string manifest;     // JSON list of assets to cook
  std::string source_root;  // relative "source" paths resolve here
  std::string out_root;     // cooked files, .cookdb.json and index.kidx go here
  bool force = false;       // ignore the cook database
  bool verbose = false;
};

struct CookStats {
  int cooked = 0;
  int skipped = 0;  // up to date
  int failed = 0;
  std::vector<std::string> errors;
  std::vector<std::string> cooked_outputs;
};

// Cooks every manifest entry whose inputs, settings or cooker version changed since the last run
// (tracked in <out_root>/.cookdb.json), then rewrites <out_root>/index.kidx if anything changed.
//
// Manifest format:
// { "assets": [
//   { "type": "mesh", "source": "makehuman/base.obj", "output": "characters/base/body.kmesh",
//     "scale": 0.1, "targets": ["makehuman/targets/nose.target"], "targets_dir": "makehuman/targets" },
//   { "type": "texture", "source": "skin/albedo.png", "output": "skin/albedo.ktex", "kind": "color" },
//   { "type": "rig", "source": "makehuman/base.obj", "output": "characters/base/body.krig", "scale": 0.1,
//     "spec": "../specs/skeleton_spec.json", "rigs_dir": "makehuman/rigs/standard", "targets_dir": [...] } ] }
// "targets_dir" takes one folder or a list. Rig entries track the spec and every rig.*.json too.
CookStats run_cook(const CookOptions& options);

}  // namespace kiln::cook
