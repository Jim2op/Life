#pragma once

#include <kiln/cook/cook.h>

#include <string>
#include <vector>

namespace kiln::cook {

// Wavefront OBJ (the MakeHuman base mesh format). Polygons are triangulated as fans; each
// (position, uv, normal) combination becomes one vertex. `source_vertex[v]` is the OBJ position
// index each cooked vertex came from, which .target files refer to. `usemtl` starts a submesh.
// `groups`: if not empty, only faces in these `g` groups are kept (the MakeHuman base mesh also
// carries clothing helpers and joint markers; the body is group "body"). Unused positions are
// dropped, but `source_vertex` still refers to the OBJ numbering the .target files use.
bool import_obj(const std::string& path, float scale, SourceMesh& mesh, std::vector<uint32_t>& source_vertex,
                std::string& error, const std::vector<std::string>& groups = {});

// MakeHuman .target morph: lines "index dx dy dz" ('#' comments). Deltas are applied to every
// cooked vertex that came from that OBJ position; positions not in the cooked mesh (e.g. helper
// geometry left out by `groups`) are skipped. `.target.gz` files are decompressed (MPFB2 ships
// its targets gzipped).
bool import_target(const std::string& path, const std::string& name, float scale,
                   const std::vector<uint32_t>& source_vertex, SourceMesh& mesh, std::string& error);

// gzip (RFC 1952) -> bytes, using stb_image's deflate decoder (no extra library). Checks the
// header, CRC-32 and stored size.
bool gunzip(const unsigned char* data, size_t size, std::string& out, std::string& error);
uint32_t crc32(const unsigned char* data, size_t size, uint32_t crc = 0);

// glTF 2.0 (.gltf/.glb): all primitives of all meshes in the default scene, transformed by their
// nodes, merged with one submesh per primitive. Skins and animations are imported in M5.
bool import_gltf_mesh(const std::string& path, float scale, SourceMesh& mesh, std::string& error);

// PNG / JPG / TGA via stb_image, converted to 8-bit RGBA.
bool import_image(const std::string& path, SourceImage& image, std::string& error);

}  // namespace kiln::cook
