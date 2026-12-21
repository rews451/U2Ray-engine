#!/usr/bin/env python3
"""
audit_west_stairs.py - Read-only triangle audit of the real SoC bunker + west 3-flight
staircase from the exported Big-Endian .m360 meshes.

Prints, for the meshes that touch the bunker / stairwell volume:
  - triangles of the structural meshes (walls, floor, staircase, door panel)
  - connected island AABBs of the prop meshes (barrels, bed, table, lamp), so it is
    clear which props sit in the walking path

Does NOT modify any project file.
"""

from __future__ import annotations

import struct
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
MESH_DIR = ROOT / "Build" / "Data" / "CordonReal" / "Meshes"
HDR = struct.Struct(">IIII3f3fII")   # Mesh360Header (48 bytes)
VERT = struct.Struct(">8f")          # pos(3) + normal(3) + uv(2)


def load(name: str):
    data = (MESH_DIR / name).read_bytes()
    hdr = HDR.unpack_from(data, 0)
    assert hdr[0] == 0x4D333630, "bad magic in " + name
    vc, ic = hdr[2], hdr[3]
    verts = [VERT.unpack_from(data, HDR.size + i * 32) for i in range(vc)]
    off = HDR.size + vc * 32
    idx = struct.unpack_from(">%dH" % ic, data, off)
    tris = [(verts[idx[i]], verts[idx[i + 1]], verts[idx[i + 2]]) for i in range(0, ic, 3)]
    return hdr, tris


def box(t):
    xs = [v[0] for v in t]
    ys = [v[1] for v in t]
    zs = [v[2] for v in t]
    return min(xs), min(ys), min(zs), max(xs), max(ys), max(zs)


def in_region(b, r):
    return not (b[3] < r[0] or b[0] > r[3] or b[4] < r[1] or b[1] > r[4] or b[5] < r[2] or b[2] > r[5])


def islands(tris):
    """Group triangles into connected islands by shared vertex position (AABB each)."""
    key = {}
    parent = list(range(len(tris)))

    def find(a):
        while parent[a] != a:
            parent[a] = parent[parent[a]]
            a = parent[a]
        return a

    for i, t in enumerate(tris):
        for v in t:
            k = (round(v[0], 3), round(v[1], 3), round(v[2], 3))
            if k in key:
                a, b = find(key[k]), find(i)
                if a != b:
                    parent[b] = a
            else:
                key[k] = i
    groups = {}
    for i in range(len(tris)):
        groups.setdefault(find(i), []).append(tris[i])
    out = []
    for g in groups.values():
        bs = [box(t) for t in g]
        out.append((min(b[0] for b in bs), min(b[1] for b in bs), min(b[2] for b in bs),
                    max(b[3] for b in bs), max(b[4] for b in bs), max(b[5] for b in bs), len(g)))
    return sorted(out)


def dump_tris(name, region):
    hdr, tris = load(name)
    sel = [t for t in tris if in_region(box(t), region)]
    print("== %s: %d tris total, %d in region" % (name, len(tris), len(sel)))
    for isl in islands(sel):
        print("  island X[%.2f..%.2f] Y[%.2f..%.2f] Z[%.2f..%.2f] tris=%d" % (isl[0], isl[3], isl[1], isl[4], isl[2], isl[5], isl[6]))
    return sel


def dump_walkable(name, region):
    """Horizontal, upward-facing triangles (treads / landings / floors) of one mesh."""
    hdr, tris = load(name)
    rows = []
    for t in tris:
        b = box(t)
        if not in_region(b, region):
            continue
        if t[0][4] < 0.7:          # vertex normal .y
            continue
        rows.append((b[1], b))
    rows.sort()
    print("== %s walkable faces: %d" % (name, len(rows)))
    for y, b in rows:
        print("  y=%.3f  X[%.3f..%.3f] Z[%.3f..%.3f]" % (y, b[0], b[3], b[2], b[5]))
    return rows


def dump_islands(name, region, min_tris=1):
    hdr, tris = load(name)
    sel = [t for t in tris if in_region(box(t), region)]
    print("== %s: %d tris total, %d in region" % (name, len(tris), len(sel)))
    for isl in islands(sel):
        if isl[6] >= min_tris:
            print("  island X[%.2f..%.2f] Y[%.2f..%.2f] Z[%.2f..%.2f] tris=%d" % (isl[0], isl[3], isl[1], isl[4], isl[2], isl[5], isl[6]))
    return sel


if __name__ == "__main__":
    # bunker + vestibule + stairwell
    region = (-258.0, -25.2, -137.0, -240.0, -21.0, -125.0)
    dump_tris("mtl_mtl_walls2_1.m360", region)
    dump_tris("crete_crete_podval.m360", region)
    dump_tris("crete_crete_plitka_qllab.m360", region)
    dump_tris("grnd_grnd_concrete_1.m360", region)
    dump_tris("door_door_trader.m360", region)
    dump_tris("mtl_mtl_fence2n.m360", region)
    dump_tris("wood_wood_table_03.m360", region)
    dump_islands("mtl_mtl_bochka_01.m360", region)
    dump_islands("mtl_mtl_bochka_03_r.m360", region)
    dump_islands("mtl_mtl_arm_2.m360", region)
    dump_islands("prop_prop_lampa_galogen.m360", region)
    dump_islands("glow_glow_galogen.m360", region)
