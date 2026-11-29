#pragma once

// Rig landmark cooking (sub-plan 01 M8): data/specs/skeleton_spec.json + the MakeHuman base mesh
// (all vertices, including the joint-helper cubes the body mesh leaves out) + its morph targets
// -> a .krig file (asset::RigHeader). Each spec joint and socket becomes a fixed weighted average
// of base-mesh vertices (MPFB2 placement strategies CUBE / MEAN / VERTEX, or a lerp between two
// spec joints plus an offset), and gets one position delta per morph target that moves it, so
// joints follow every slider exactly.

#include <kiln/cook/cook.h>

#include <array>
#include <string>
#include <utility>
#include <vector>

namespace kiln::cook {

struct RigCookInput {
  std::string obj_path;   // MakeHuman base.obj
  std::string spec_path;  // skeleton_spec.json
  std::string rigs_dir;   // MPFB2 rigs/standard (rig.<name>.json)
  float scale = 1.0f;     // same scale as the mesh entry (MakeHuman decimetres -> metres: 0.1)
  // (path to .target/.target.gz, morph name), same names the mesh cook gives its morphs.
  std::vector<std::pair<std::string, std::string>> targets;
};

bool cook_rig(const RigCookInput& input, uint64_t source_hash, Bytes& out, std::string& error);

// Skin weights for the base mesh on the spec skeleton (M8 rig builder), per OBJ position index:
// up to 4 (spec joint index, weight) pairs, weights summing to 1, sorted by weight (ties by joint).
//   - main bones: MPFB2's CC0 game-engine rig weights (weights.game_engine.json), by joint name;
//   - jaw, tongue, breasts: their share from MPFB2's default rig weights (weights.default.json),
//     taken proportionally from the vertex's other weights;
//   - twist bones and neck_02: the far part of their segment (smoothstep along the bone) taken
//     from the segment's main bone;
//   - other jiggle bones: a soft spherical falloff around the joint, taken from its parent bone.
// Joint order is the spec order (the cooked .krig and fitted skeleton use the same order).
bool compute_skin_weights(const RigCookInput& input, std::vector<std::array<std::pair<uint32_t, float>, 4>>& out,
                          std::string& error);

}  // namespace kiln::cook
