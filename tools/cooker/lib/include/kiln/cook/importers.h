#pragma once

#include <kiln/cook/cook.h>

#include <string>
#include <vector>

namespace kiln::cook {

// Wavefront OBJ (the MakeHuman base mesh format). Polygons are triangulated as fans; each
// (position, uv, normal) combination becomes one vertex. `source_vertex[v]` is the OBJ position
// index each cooked vertex came from, which .target files refer to. `usemtl` starts a submesh.
bool import_obj(const std::string& path, float scale, SourceMesh& mesh, std::vector<uint32_t>& source_vertex,
                std::string& error);

// MakeHuman .target morph: lines "index dx dy dz" ('#' comments). Deltas are applied to every
// cooked vertex that came from that OBJ position.
bool import_target(const std::string& path, const std::string& name, float scale,
                   const std::vector<uint32_t>& source_vertex, SourceMesh& mesh, std::string& error);

// glTF 2.0 (.gltf/.glb): all primitives of all meshes in the default scene, transformed by their
// nodes, merged with one submesh per primitive. Skins and animations are imported in M5.
bool import_gltf_mesh(const std::string& path, float scale, SourceMesh& mesh, std::string& error);

// PNG / JPG / TGA via stb_image, converted to 8-bit RGBA.
bool import_image(const std::string& path, SourceImage& image, std::string& error);

}  // namespace kiln::cook
