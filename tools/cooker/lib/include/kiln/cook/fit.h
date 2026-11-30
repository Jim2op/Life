#pragma once

// Proxy fit cooking (sub-plan 01 M10): a MakeHuman .mhclo proxy (hair, eyebrows, eyelashes) ->
// a .kfit file (asset::FitHeader) binding each vertex of the proxy's cooked mesh to the cooked
// body mesh. The proxy OBJ and the body OBJ are imported exactly as their mesh entries cook them
// (same scale, same OBJ groups), so cooked vertex numbers line up.

#include <kiln/cook/cook.h>

#include <string>
#include <vector>

namespace kiln::cook {

struct FitCookInput {
  std::string mhclo_path;           // the proxy's .mhclo
  std::string proxy_obj_path;       // its .obj (the proxy mesh entry's source)
  std::string body_obj_path;        // MakeHuman base.obj
  std::vector<std::string> groups;  // the body mesh entry's OBJ groups (e.g. "body")
  float scale = 1.0f;               // both mesh entries' scale (MakeHuman decimetres -> metres: 0.1)
};

bool cook_fit(const FitCookInput& input, uint64_t source_hash, Bytes& out, std::string& error);

}  // namespace kiln::cook
