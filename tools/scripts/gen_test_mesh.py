"""Generates data/source/meshes/torus_knot.gltf: a (2,3) torus knot tube with normals and UVs.

A procedural test mesh for the M2 "glTF mesh with basic PBR" check and the cooker's glTF path.
Deterministic (no randomness): the same parameters always write the same file.
Record of origin: data/source/LICENSES.md (generated, CC0).

Usage: python tools/scripts/gen_test_mesh.py [output.gltf]
"""
import base64
import json
import math
import struct
import sys

P, Q = 2, 3            # knot winding numbers
RADIUS = 1.0           # knot path radius scale
TUBE = 0.28            # tube radius
SEGMENTS, SIDES = 256, 24


def knot(t):
    r = math.cos(Q * t) + 2.0
    return (r * math.cos(P * t) * RADIUS * 0.5, -math.sin(Q * t) * RADIUS * 0.5 + 1.2, r * math.sin(P * t) * RADIUS * 0.5)


def sub(a, b):
    return tuple(x - y for x, y in zip(a, b))


def cross(a, b):
    return (a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0])


def norm(a):
    length = math.sqrt(sum(x * x for x in a)) or 1.0
    return tuple(x / length for x in a)


def main(out_path):
    positions, normals, uvs, indices = [], [], [], []
    for i in range(SEGMENTS + 1):
        t = 2.0 * math.pi * i / SEGMENTS
        c = knot(t)
        tangent = norm(sub(knot(t + 1e-3), knot(t - 1e-3)))
        side = norm(cross(tangent, (0.0, 1.0, 0.0)))
        if sum(x * x for x in side) < 1e-6:
            side = (1.0, 0.0, 0.0)
        up = norm(cross(side, tangent))
        for j in range(SIDES + 1):
            a = 2.0 * math.pi * j / SIDES
            n = tuple(math.cos(a) * s + math.sin(a) * u for s, u in zip(side, up))
            positions.append(tuple(cc + TUBE * nn for cc, nn in zip(c, n)))
            normals.append(n)
            uvs.append((i / SEGMENTS * 8.0, j / SIDES))
    ring = SIDES + 1
    for i in range(SEGMENTS):
        for j in range(SIDES):
            a, b = i * ring + j, (i + 1) * ring + j
            # Counter-clockwise seen from outside: at angle 0 the edge to a+1 runs along `up` and
            # the edge to b along the tangent, and up x tangent = -side (inward), so b comes first.
            indices += [a, b, a + 1, a + 1, b, b + 1]

    pos_bytes = b"".join(struct.pack("<3f", *p) for p in positions)
    nrm_bytes = b"".join(struct.pack("<3f", *n) for n in normals)
    uv_bytes = b"".join(struct.pack("<2f", *t) for t in uvs)
    idx_bytes = b"".join(struct.pack("<I", i) for i in indices)
    blob = pos_bytes + nrm_bytes + uv_bytes + idx_bytes
    views, offset = [], 0
    for chunk in (pos_bytes, nrm_bytes, uv_bytes, idx_bytes):
        views.append({"buffer": 0, "byteOffset": offset, "byteLength": len(chunk)})
        offset += len(chunk)
    lo = [min(p[k] for p in positions) for k in range(3)]
    hi = [max(p[k] for p in positions) for k in range(3)]
    gltf = {
        "asset": {"version": "2.0", "generator": "kiln tools/scripts/gen_test_mesh.py"},
        "scene": 0,
        "scenes": [{"nodes": [0]}],
        "nodes": [{"mesh": 0, "name": "torus_knot"}],
        "meshes": [{"primitives": [{"attributes": {"POSITION": 0, "NORMAL": 1, "TEXCOORD_0": 2}, "indices": 3}]}],
        "buffers": [{"byteLength": len(blob), "uri": "data:application/octet-stream;base64," + base64.b64encode(blob).decode()}],
        "bufferViews": views,
        "accessors": [
            {"bufferView": 0, "componentType": 5126, "count": len(positions), "type": "VEC3", "min": lo, "max": hi},
            {"bufferView": 1, "componentType": 5126, "count": len(normals), "type": "VEC3"},
            {"bufferView": 2, "componentType": 5126, "count": len(uvs), "type": "VEC2"},
            {"bufferView": 3, "componentType": 5125, "count": len(indices), "type": "SCALAR"},
        ],
    }
    with open(out_path, "w", encoding="utf-8", newline="\n") as f:
        json.dump(gltf, f, separators=(",", ":"))
    print(f"{out_path}: {len(positions)} vertices, {len(indices) // 3} triangles")


if __name__ == "__main__":
    main(sys.argv[1] if len(sys.argv) > 1 else "data/source/meshes/torus_knot.gltf")
