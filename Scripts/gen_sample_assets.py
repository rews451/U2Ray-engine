#!/usr/bin/env python3
"""
gen_sample_assets.py — Generate sample S.T.A.L.K.E.R.-style .obj/.png sources
in AssetsRaw/NativeSamples/ and run convert_mesh.py + convert_tex.py to build
Stalker360_Native/Data/Assets/*.m360 and *.t360.
"""

from __future__ import annotations

import math
import random
from pathlib import Path
from PIL import Image

from convert_mesh import convert_obj_to_m360
from convert_tex import convert_image_to_t360

ROOT = Path(__file__).resolve().parent.parent
RAW_DIR = ROOT / "AssetsRaw" / "NativeSamples"
OUT_DIR = ROOT / "Stalker360_Native" / "Data" / "Assets"


def generate_barrel_obj(path: Path, sides: int = 16) -> None:
    """Ribbed 200L Soviet metal barrel (radius ~0.38m, height 1.28m, origin at base y=0)."""
    # Profile (radius, y, v_coord) with 3 protruding rolling hoops + top/bottom rims
    profile = [
        (0.37, 0.00, 0.00),
        (0.39, 0.03, 0.03),
        (0.37, 0.06, 0.06),
        (0.37, 0.36, 0.28),
        (0.41, 0.40, 0.31),
        (0.37, 0.44, 0.34),
        (0.37, 0.84, 0.66),
        (0.41, 0.88, 0.69),
        (0.37, 0.92, 0.72),
        (0.37, 1.22, 0.94),
        (0.39, 1.25, 0.97),
        (0.37, 1.28, 1.00),
    ]

    verts: list[tuple[float, float, float]] = []
    uvs: list[tuple[float, float]] = []
    norms: list[tuple[float, float, float]] = []
    faces: list[list[tuple[int, int, int]]] = []

    rings = len(profile)
    for r_idx, (rad, y, v) in enumerate(profile):
        for s in range(sides + 1):
            ang = (s / sides) * math.tau
            cx = math.cos(ang)
            cz = math.sin(ang)
            verts.append((cx * rad, y, cz * rad))
            uvs.append((s / sides, v))
            # Side normal pointing outward (blender RH coordinates)
            norms.append((cx, 0.0, cz))

    stride = sides + 1
    for r_idx in range(rings - 1):
        for s in range(sides):
            i0 = 1 + r_idx * stride + s
            i1 = i0 + 1
            i2 = 1 + (r_idx + 1) * stride + s + 1
            i3 = 1 + (r_idx + 1) * stride + s
            # RH CCW when viewed from outside (+cos, +sin): going down angle decreases in RH CCW?
            # Verify: for s->s+1 (ang increases: x=cos, z=sin -> moves from +X toward +Z), y increases upward:
            # tangent_ang = (-sin, 0, cos), tangent_y = (0, 1, 0). tangent_y x tangent_ang = (cos, 0, sin) = outward!
            # So (i0, i3, i2, i1) gives outward RH CCW normal!
            faces.append([(i0, i0, i0), (i3, i3, i3), (i2, i2, i2), (i1, i1, i1)])

    # Top and bottom caps
    bot_center_v = len(verts) + 1
    verts.append((0.0, 0.00, 0.0))
    uvs.append((0.5, 0.5))
    norms.append((0.0, -1.0, 0.0))
    bot_n = len(norms)

    top_center_v = len(verts) + 1
    verts.append((0.0, 1.28, 0.0))
    uvs.append((0.5, 0.5))
    norms.append((0.0, 1.0, 0.0))
    top_n = len(norms)

    top_ring_start = 1 + (rings - 1) * stride
    for s in range(sides):
        b0 = 1 + s
        b1 = b0 + 1
        faces.append([(bot_center_v, bot_center_v, bot_n), (b0, b0, bot_n), (b1, b1, bot_n)])

        t0 = top_ring_start + s
        t1 = t0 + 1
        faces.append([(top_center_v, top_center_v, top_n), (t1, t1, top_n), (t0, t0, top_n)])

    with path.open("w", encoding="utf-8") as f:
        f.write("# Ribbed Soviet Metal Barrel (RH CCW)\n")
        for x, y, z in verts:
            f.write(f"v {x:.5f} {y:.5f} {z:.5f}\n")
        for u, v in uvs:
            f.write(f"vt {u:.5f} {v:.5f}\n")
        for nx, ny, nz in norms:
            f.write(f"vn {nx:.5f} {ny:.5f} {nz:.5f}\n")
        for poly in faces:
            tokens = " ".join(f"{vi}/{ti}/{ni}" for vi, ti, ni in poly)
            f.write(f"f {tokens}\n")


def generate_crate_obj(path: Path) -> None:
    """Detailed military wooden crate (1.10 x 0.62 x 0.72m, origin at base y=0) with corner ribs & lid rim."""
    verts: list[tuple[float, float, float]] = []
    uvs: list[tuple[float, float]] = [(0.0, 0.0), (1.0, 0.0), (1.0, 1.0), (0.0, 1.0)]
    faces: list[list[tuple[int, int]]] = []

    def add_box(cx: float, cy: float, cz: float, sx: float, sy: float, sz: float) -> None:
        hx, hy, hz = sx * 0.5, sy * 0.5, sz * 0.5
        base = len(verts) + 1
        # 8 corners
        pts = [
            (cx - hx, cy - hy, cz - hz),  # 0: -x -y -z
            (cx + hx, cy - hy, cz - hz),  # 1: +x -y -z
            (cx + hx, cy + hy, cz - hz),  # 2: +x +y -z
            (cx - hx, cy + hy, cz - hz),  # 3: -x +y -z
            (cx - hx, cy - hy, cz + hz),  # 4: -x -y +z
            (cx + hx, cy - hy, cz + hz),  # 5: +x -y +z
            (cx + hx, cy + hy, cz + hz),  # 6: +x +y +z
            (cx - hx, cy + hy, cz + hz),  # 7: -x +y +z
        ]
        verts.extend(pts)
        # RH CCW quads for all 6 faces
        quads = [
            (4, 5, 6, 7),  # +Z
            (1, 0, 3, 2),  # -Z
            (5, 1, 2, 6),  # +X
            (0, 4, 7, 3),  # -X
            (7, 6, 2, 3),  # +Y
            (0, 1, 5, 4),  # -Y
        ]
        for q in quads:
            faces.append([(base + q[0], 1), (base + q[1], 2), (base + q[2], 3), (base + q[3], 4)])

    # Inner body + overhanging reinforced lid + 4 corner vertical cleats + 2 side skids
    add_box(0.0, 0.30, 0.0, 1.04, 0.52, 0.66)
    add_box(0.0, 0.585, 0.0, 1.12, 0.07, 0.74)
    add_box(-0.46, 0.03, 0.0, 0.12, 0.06, 0.70)
    add_box(0.46, 0.03, 0.0, 0.12, 0.06, 0.70)
    for sx in (-0.50, 0.50):
        for sz in (-0.31, 0.31):
            add_box(sx, 0.30, sz, 0.09, 0.54, 0.09)

    with path.open("w", encoding="utf-8") as f:
        f.write("# Detailed Soviet Military Supply Crate (RH CCW)\n")
        for x, y, z in verts:
            f.write(f"v {x:.5f} {y:.5f} {z:.5f}\n")
        for u, v in uvs:
            f.write(f"vt {u:.5f} {v:.5f}\n")
        for q in faces:
            tokens = " ".join(f"{vi}/{ti}" for vi, ti in q)
            f.write(f"f {tokens}\n")


def generate_barrel_tex(path: Path, size: int = 256) -> None:
    rng = random.Random(42)
    img = Image.new("RGB", (size, size))
    px = img.load()
    for y in range(size):
        v = y / size
        hoop_band = (abs(v - 0.31) < 0.025) or (abs(v - 0.69) < 0.025)
        stripe = 0.45 <= v <= 0.55
        for x in range(size):
            u = x / size
            noise = rng.uniform(-0.05, 0.05) + 0.04 * math.sin(u * 18.0 + v * 7.0)
            streak = math.sin(u * 25.13 + 0.6) * 0.5 + math.sin(u * 50.26 - v * 6.28) * 0.35
            rust_patch = math.sin(u * 12.56 + 0.8) * math.cos(v * 6.28 - 0.4) + 0.28 * streak
            # Weathered dark Soviet olive-khaki/iron steel (no blue-teal tint)
            r, g, b = 0.31 + noise, 0.32 + noise, 0.22 + noise
            if stripe:
                r, g, b = 0.50 + noise, 0.43 + noise, 0.22 + noise
            if hoop_band:
                r *= 0.66
                g *= 0.66
                b *= 0.66
            if rust_patch > 0.22:
                t = min(1.0, (rust_patch - 0.22) * 1.8)
                rr = 0.43 + noise * 0.9
                rg = 0.23 + noise * 0.5
                rb = 0.13
                r = r * (1.0 - t) + rr * t
                g = g * (1.0 - t) + rg * t
                b = b * (1.0 - t) + rb * t
            px[x, y] = (
                max(0, min(255, int(r * 255))),
                max(0, min(255, int(g * 255))),
                max(0, min(255, int(b * 255))),
            )
    img.save(path)


def generate_crate_tex(path: Path, size: int = 256) -> None:
    rng = random.Random(108)
    img = Image.new("RGB", (size, size))
    px = img.load()
    for y in range(size):
        v = y / size
        plank = int(v * 6)
        seam = (y % (size // 6)) < 3
        for x in range(size):
            u = x / size
            grain = 0.07 * math.sin((v * 42.0 + math.sin(u * 12.0 + plank)) * math.pi)
            noise = rng.uniform(-0.04, 0.04)
            tint = 0.85 + 0.15 * math.sin(plank * 2.3 + 0.5)
            # Weathered khaki-wood ammunition crate
            val = (0.64 + grain + noise) * tint
            if seam or x < 6 or x > size - 7:
                val *= 0.45
            r = val * 0.90
            g = val * 0.78
            b = val * 0.52
            # Dark iron corner strap lines
            if 0.06 <= u <= 0.11 or 0.89 <= u <= 0.94:
                r, g, b = 0.18 + noise, 0.20 + noise, 0.19 + noise
            px[x, y] = (
                max(0, min(255, int(r * 255))),
                max(0, min(255, int(g * 255))),
                max(0, min(255, int(b * 255))),
            )
    img.save(path)


def main() -> None:
    RAW_DIR.mkdir(parents=True, exist_ok=True)
    OUT_DIR.mkdir(parents=True, exist_ok=True)

    barrel_obj = RAW_DIR / "metal_barrel.obj"
    crate_obj = RAW_DIR / "supply_crate.obj"
    barrel_png = RAW_DIR / "barrel_rust.png"
    crate_png = RAW_DIR / "crate_wood.png"

    generate_barrel_obj(barrel_obj)
    generate_crate_obj(crate_obj)
    generate_barrel_tex(barrel_png)
    generate_crate_tex(crate_png)

    b_v, b_t, b_sz = convert_obj_to_m360(barrel_obj, OUT_DIR / "metal_barrel.m360", material_name="metal")
    c_v, c_t, c_sz = convert_obj_to_m360(crate_obj, OUT_DIR / "supply_crate.m360", material_name="wood")
    bt_w, bt_h, bt_m, bt_sz = convert_image_to_t360(barrel_png, OUT_DIR / "barrel_rust.t360", fmt_name="dxt1", max_size=256)
    ct_w, ct_h, ct_m, ct_sz = convert_image_to_t360(crate_png, OUT_DIR / "crate_wood.t360", fmt_name="dxt1", max_size=256)

    print(f"metal_barrel.m360 : verts={b_v}, tris={b_t}, size={b_sz} B")
    print(f"supply_crate.m360 : verts={c_v}, tris={c_t}, size={c_sz} B")
    print(f"barrel_rust.t360  : {bt_w}x{bt_h}, mips={bt_m}, DXT1, size={bt_sz} B")
    print(f"crate_wood.t360   : {ct_w}x{ct_h}, mips={ct_m}, DXT1, size={ct_sz} B")


if __name__ == "__main__":
    main()
