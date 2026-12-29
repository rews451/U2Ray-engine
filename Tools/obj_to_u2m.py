#!/usr/bin/env python3
"""
obj_to_u2m.py — Convert Wavefront .obj to U2Ray Engine .u2m binary format.
Outputs strictly big-endian ('>') for PowerPC Xbox 360.

Header (40 bytes):
  magic       : 4s  ("U2M1")
  version     : u32 (1)
  vertexCount : u32
  indexCount  : u32
  boundsMin   : 3f
  boundsMax   : 3f
Vertices (vertexCount * 32 bytes):
  pos(3f), normal(3f), uv(2f)
Indices (indexCount * 2 bytes):
  uint16

Usage:
  python Tools/obj_to_u2m.py input.obj output.u2m
"""

from __future__ import annotations

import math
import struct
import sys
from pathlib import Path


def parse_idx(raw: str, count: int) -> int:
    idx = int(raw)
    return idx - 1 if idx > 0 else count + idx


def norm3(v: tuple[float, float, float]) -> tuple[float, float, float]:
    length = math.sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2])
    if length < 1e-8:
        return (0.0, 1.0, 0.0)
    inv = 1.0 / length
    return (v[0] * inv, v[1] * inv, v[2] * inv)


def compute_face_normal(
    a: tuple[float, float, float],
    b: tuple[float, float, float],
    c: tuple[float, float, float],
) -> tuple[float, float, float]:
    e1 = (b[0] - a[0], b[1] - a[1], b[2] - a[2])
    e2 = (c[0] - a[0], c[1] - a[1], c[2] - a[2])
    return norm3((
        e1[1] * e2[2] - e1[2] * e2[1],
        e1[2] * e2[0] - e1[0] * e2[2],
        e1[0] * e2[1] - e1[1] * e2[0],
    ))


def convert_obj_to_u2m(in_path: Path, out_path: Path) -> None:
    positions: list[tuple[float, float, float]] = []
    texcoords: list[tuple[float, float]] = []
    normals: list[tuple[float, float, float]] = []

    vertices: list[tuple[float, float, float, float, float, float, float, float]] = []
    indices: list[int] = []
    vert_cache: dict[tuple[int, int, int], int] = {}

    for raw_line in in_path.read_text(encoding="utf-8", errors="replace").splitlines():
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
            normals.append(norm3((float(parts[1]), float(parts[2]), float(parts[3]))))
        elif tag == "f" and len(parts) >= 4:
            face_refs: list[tuple[int, int, int]] = []
            for tok in parts[1:]:
                segs = tok.split("/")
                vi = parse_idx(segs[0], len(positions))
                ti = parse_idx(segs[1], len(texcoords)) if len(segs) > 1 and segs[1] else -1
                ni = parse_idx(segs[2], len(normals)) if len(segs) > 2 and segs[2] else -1
                face_refs.append((vi, ti, ni))

            # Fan triangulation for quads and n-gons
            for k in range(1, len(face_refs) - 1):
                tri = (face_refs[0], face_refs[k], face_refs[k + 1])
                has_all_n = all(ref[2] >= 0 for ref in tri)
                fn = (0.0, 1.0, 0.0)
                if not has_all_n:
                    fn = compute_face_normal(
                        positions[tri[0][0]],
                        positions[tri[1][0]],
                        positions[tri[2][0]],
                    )

                for vi, ti, ni in tri:
                    key = (vi, ti, ni if ni >= 0 else -1)
                    if ni < 0:
                        # Do not merge flat-shaded vertices across different face normals
                        px, py, pz = positions[vi]
                        uv = texcoords[ti] if 0 <= ti < len(texcoords) else (0.0, 0.0)
                        idx = len(vertices)
                        vertices.append((px, py, pz, fn[0], fn[1], fn[2], uv[0], uv[1]))
                    elif key in vert_cache:
                        idx = vert_cache[key]
                    else:
                        px, py, pz = positions[vi]
                        nn = normals[ni]
                        uv = texcoords[ti] if 0 <= ti < len(texcoords) else (0.0, 0.0)
                        idx = len(vertices)
                        vertices.append((px, py, pz, nn[0], nn[1], nn[2], uv[0], uv[1]))
                        vert_cache[key] = idx
                    indices.append(idx)

    if not vertices or not indices:
        raise RuntimeError(f"No geometry extracted from {in_path}")
    if len(vertices) > 65535:
        raise RuntimeError(f"Too many vertices ({len(vertices)}) for uint16 indices")

    bmin = [
        min(v[0] for v in vertices),
        min(v[1] for v in vertices),
        min(v[2] for v in vertices),
    ]
    bmax = [
        max(v[0] for v in vertices),
        max(v[1] for v in vertices),
        max(v[2] for v in vertices),
    ]

    out_path.parent.mkdir(parents=True, exist_ok=True)
    with open(out_path, "wb") as f:
        f.write(
            struct.pack(
                ">4sIIIffffff",
                b"U2M1",
                1,
                len(vertices),
                len(indices),
                bmin[0], bmin[1], bmin[2],
                bmax[0], bmax[1], bmax[2],
            )
        )
        for v in vertices:
            f.write(struct.pack(">ffffffff", *v))
        for idx in indices:
            f.write(struct.pack(">H", idx))

    print(
        f"[U2M] {out_path}: {len(vertices)} verts, {len(indices) // 3} tris, "
        f"{out_path.stat().st_size} bytes, "
        f"bbox=({bmin[0]:.2f},{bmin[1]:.2f},{bmin[2]:.2f})..({bmax[0]:.2f},{bmax[1]:.2f},{bmax[2]:.2f})"
    )


def main() -> int:
    if len(sys.argv) != 3:
        print("Usage: python Tools/obj_to_u2m.py input.obj output.u2m")
        return 1
    convert_obj_to_u2m(Path(sys.argv[1]), Path(sys.argv[2]))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
