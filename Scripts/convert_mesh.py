#!/usr/bin/env python3
"""
convert_mesh.py — Wavefront .obj -> Xbox 360 .m360 (Big-Endian PowerPC) converter.

Matches Mesh360Header in Stalker360_Native/Engine/LevelTypes.h:
  magic       (uint32 BE) = 0x4D333630 ('M360')
  version     (uint32 BE) = 1
  vertexCount (uint32 BE)
  indexCount  (uint32 BE)
  boundsMin   (float32[3] BE)
  boundsMax   (float32[3] BE)
  materialTag (uint32 BE) : 0=ground, 1=concrete, 2=metal, 3=wood, 4=brick, 5=flesh
  reserved    (uint32 BE) = 0

Vertices (32 bytes each, BE >8f): pos(xyz), normal(xyz), uv(uv)
Indices  (2 bytes each, BE >H): 16-bit triangle list for D3DCULL_CCW (LH)
"""

from __future__ import annotations

import argparse
import math
import os
import struct
import sys
from pathlib import Path

MESH360_MAGIC = 0x4D333630
MESH360_VERSION = 1

SURFACE_MATERIALS = {
    "ground": 0,
    "concrete": 1,
    "metal": 2,
    "wood": 3,
    "brick": 4,
    "flesh": 5,
}


def resolve_obj_index(raw_idx: str, count: int) -> int:
    idx = int(raw_idx)
    return (count + idx) if idx < 0 else (idx - 1)


def normalize3(x: float, y: float, z: float) -> tuple[float, float, float]:
    length = math.sqrt(x * x + y * y + z * z)
    if length < 1e-8:
        return (0.0, 1.0, 0.0)
    inv = 1.0 / length
    return (x * inv, y * inv, z * inv)


def parse_obj(obj_path: Path):
    positions: list[tuple[float, float, float]] = []
    texcoords: list[tuple[float, float]] = []
    normals: list[tuple[float, float, float]] = []
    faces: list[list[tuple[int, int, int]]] = []

    with obj_path.open("r", encoding="utf-8", errors="replace") as f:
        for raw_line in f:
            line = raw_line.strip()
            if not line or line.startswith("#"):
                continue
            parts = line.split()
            tag = parts[0]

            if tag == "v" and len(parts) >= 4:
                positions.append((float(parts[1]), float(parts[2]), float(parts[3])))
            elif tag == "vt" and len(parts) >= 3:
                texcoords.append((float(parts[1]), float(parts[2])))
            elif tag == "vn" and len(parts) >= 4:
                normals.append(normalize3(float(parts[1]), float(parts[2]), float(parts[3])))
            elif tag == "f" and len(parts) >= 4:
                poly: list[tuple[int, int, int]] = []
                for token in parts[1:]:
                    comps = token.split("/")
                    vi = resolve_obj_index(comps[0], len(positions))
                    ti = resolve_obj_index(comps[1], len(texcoords)) if len(comps) > 1 and comps[1] else -1
                    ni = resolve_obj_index(comps[2], len(normals)) if len(comps) > 2 and comps[2] else -1
                    poly.append((vi, ti, ni))
                # Fan triangulate quads & convex n-gons
                for i in range(1, len(poly) - 1):
                    faces.append([poly[0], poly[i], poly[i + 1]])

    return positions, texcoords, normals, faces


def convert_obj_to_m360(
    obj_path: Path,
    out_path: Path,
    material_name: str = "metal",
    scale: float = 1.0,
    rh_to_lh: bool = True,
    flip_winding: bool = False,
    flip_v: bool = True,
) -> tuple[int, int, int]:
    positions, texcoords, normals, faces = parse_obj(obj_path)
    if not positions or not faces:
        raise ValueError(f"OBJ has no geometry: {obj_path}")

    mat_tag = SURFACE_MATERIALS[material_name.lower()] if material_name.lower() in SURFACE_MATERIALS else int(material_name)

    unique_verts: dict[tuple[float, float, float, float, float, float, float, float], int] = {}
    out_verts: list[tuple[float, float, float, float, float, float, float, float]] = []
    out_indices: list[int] = []

    z_sign = -1.0 if rh_to_lh else 1.0
    swap_tri = (rh_to_lh != flip_winding)

    for tri in faces:
        p0 = positions[tri[0][0]]
        p1 = positions[tri[1][0]]
        p2 = positions[tri[2][0]]

        # Compute fallback face normal in source coordinates
        e1x, e1y, e1z = p1[0] - p0[0], p1[1] - p0[1], p1[2] - p0[2]
        e2x, e2y, e2z = p2[0] - p0[0], p2[1] - p0[1], p2[2] - p0[2]
        fnx = e1y * e2z - e1z * e2y
        fny = e1z * e2x - e1x * e2z
        fnz = e1x * e2y - e1y * e2x
        fn = normalize3(fnx, fny, fnz)

        order = (0, 2, 1) if swap_tri else (0, 1, 2)
        for corner in order:
            vi, ti, ni = tri[corner]
            px, py, pz = positions[vi]
            px *= scale
            py *= scale
            pz *= scale * z_sign

            if 0 <= ni < len(normals):
                nx, ny, nz = normals[ni]
            else:
                nx, ny, nz = fn
            nx, ny, nz = normalize3(nx, ny, nz * z_sign)

            if 0 <= ti < len(texcoords):
                u, v = texcoords[ti]
            else:
                u, v = 0.0, 0.0
            if flip_v:
                v = 1.0 - v

            key = (
                round(px, 6), round(py, 6), round(pz, 6),
                round(nx, 5), round(ny, 5), round(nz, 5),
                round(u, 5), round(v, 5),
            )
            idx = unique_verts.get(key)
            if idx is None:
                idx = len(out_verts)
                unique_verts[key] = idx
                out_verts.append((px, py, pz, nx, ny, nz, u, v))
            out_indices.append(idx)

    vert_count = len(out_verts)
    idx_count = len(out_indices)
    if vert_count > 65535:
        raise ValueError(f"Vertex count {vert_count} exceeds 16-bit index limit (65535)")

    min_x = min(v[0] for v in out_verts)
    min_y = min(v[1] for v in out_verts)
    min_z = min(v[2] for v in out_verts)
    max_x = max(v[0] for v in out_verts)
    max_y = max(v[1] for v in out_verts)
    max_z = max(v[2] for v in out_verts)

    out_path.parent.mkdir(parents=True, exist_ok=True)
    header = struct.pack(
        ">IIII3f3fII",
        MESH360_MAGIC,
        MESH360_VERSION,
        vert_count,
        idx_count,
        min_x, min_y, min_z,
        max_x, max_y, max_z,
        mat_tag,
        0,
    )

    with out_path.open("wb") as f:
        f.write(header)
        for v in out_verts:
            f.write(struct.pack(">8f", *v))
        f.write(struct.pack(f">{idx_count}H", *out_indices))

    return vert_count, idx_count // 3, out_path.stat().st_size


def main() -> int:
    parser = argparse.ArgumentParser(description="Convert Wavefront .obj to Big-Endian Xbox 360 .m360")
    parser.add_argument("input_obj", type=Path, help="Input .obj path")
    parser.add_argument("output_m360", type=Path, help="Output .m360 path")
    parser.add_argument("--material", default="metal", help="Surface material (ground|concrete|metal|wood|brick|flesh)")
    parser.add_argument("--scale", type=float, default=1.0, help="Uniform scale multiplier")
    parser.add_argument("--lh", action="store_true", help="Input .obj is already Left-Handed (skip Z negate)")
    parser.add_argument("--flip-winding", action="store_true", help="Flip triangle winding")
    parser.add_argument("--no-flip-v", action="store_true", help="Do not flip V texcoord (1-v)")
    args = parser.parse_args()

    verts, tris, nbytes = convert_obj_to_m360(
        args.input_obj,
        args.output_m360,
        material_name=args.material,
        scale=args.scale,
        rh_to_lh=not args.lh,
        flip_winding=args.flip_winding,
        flip_v=not args.no_flip_v,
    )
    print(f"[M360] {args.input_obj.name} -> {args.output_m360} | verts={verts}, tris={tris}, size={nbytes} B")
    return 0


if __name__ == "__main__":
    sys.exit(main())
