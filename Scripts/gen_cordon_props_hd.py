#!/usr/bin/env python3
"""
gen_cordon_props_hd.py — Stage B HD props & 512x512 DXT1 textures for Stalker360_Native.

Generates:
  Textures (512x512 DXT1, full mip chain, Xbox 360 Big-Endian .t360):
    - Data/Assets/truck_rust.t360
    - Data/Assets/cordon_props_atlas.t360

  Models (Xbox 360 Big-Endian .m360, RH CCW -> LH conversion via convert_mesh.py):
    - Data/Assets/cordon_truck.m360     (Soviet GAZ-53/ZIL-130 flatbed wreck, ~600-750 tris)
    - Data/Assets/cordon_pole.m360      (Concrete power pole w/ crossarm & insulators)
    - Data/Assets/cordon_campfire.m360  (Stone hearth ring, charred logs, tripod & pot)
    - Data/Assets/cordon_fence.m360     (Soviet PO-2 diamond-relief concrete fence slab)

Stage C (run with --stage-c to build only these, no textures are touched):
    - Data/Assets/cordon_bush.m360          (low-poly volumetric bush, crossed twigs + foliage lumps)
    - Data/Assets/cordon_hill.m360          (wide asymmetric hill ~56x18x43 m, smooth normals)
    - Data/Assets/cordon_bunker_mound.m360  (earthen mound + entrance hood over Sidorovich's bunker)
  All three reuse Assets/pine_tree.t360 (no new texture slots) and are also mirrored to
  Build/Data/Assets/.
"""

from __future__ import annotations

import math
import random
import shutil
import struct
import sys
from pathlib import Path
from PIL import Image, ImageDraw

# Reuse proven OBJ builder & conversion/validation helpers
sys.path.insert(0, str(Path(__file__).resolve().parent))
from gen_cordon_meshes import (
    CONVERT_MESH,
    CONVERT_TEX,
    OUT_ASSETS,
    RAW_DIR,
    ROOT,
    ObjBuilder,
    clamp8,
    run_tool,
    v_cross,
    v_norm,
    v_sub,
    validate_m360,
)


# ---------------------------------------------------------------------------
# Transform helpers on top of ObjBuilder (general 3D oriented boxes & rods)
# ---------------------------------------------------------------------------
def _rot_xyz(x: float, y: float, z: float, rx_deg: float, ry_deg: float, rz_deg: float):
    rx, ry, rz = math.radians(rx_deg), math.radians(ry_deg), math.radians(rz_deg)
    cx, sx = math.cos(rx), math.sin(rx)
    cy, sy = math.cos(ry), math.sin(ry)
    cz, sz = math.cos(rz), math.sin(rz)
    # X
    y1 = y * cx - z * sx
    z1 = y * sx + z * cx
    x1 = x
    # Y
    x2 = x1 * cy + z1 * sy
    z2 = -x1 * sy + z1 * cy
    y2 = y1
    # Z
    x3 = x2 * cz - y2 * sz
    y3 = x2 * sz + y2 * cz
    z3 = z2
    return (x3, y3, z3)


def add_obox(
    ob: ObjBuilder,
    cx: float,
    cy: float,
    cz: float,
    sx: float,
    sy: float,
    sz: float,
    uv_top,
    uv_side=None,
    uv_bottom=None,
    rx_deg: float = 0.0,
    ry_deg: float = 0.0,
    rz_deg: float = 0.0,
):
    hx, hy, hz = sx * 0.5, sy * 0.5, sz * 0.5
    if uv_side is None:
        uv_side = uv_top
    if uv_bottom is None:
        uv_bottom = uv_side

    def xf(x, y, z):
        px, py, pz = _rot_xyz(x, y, z, rx_deg, ry_deg, rz_deg)
        return (cx + px, cy + py, cz + pz)

    def xd(x, y, z):
        return _rot_xyz(x, y, z, rx_deg, ry_deg, rz_deg)

    ob.add_quad(xf(-hx, -hy, hz), xf(hx, -hy, hz), xf(hx, hy, hz), xf(-hx, hy, hz), uv_side, xd(0, 0, 1))
    ob.add_quad(xf(hx, -hy, -hz), xf(-hx, -hy, -hz), xf(-hx, hy, -hz), xf(hx, hy, -hz), uv_side, xd(0, 0, -1))
    ob.add_quad(xf(hx, -hy, hz), xf(hx, -hy, -hz), xf(hx, hy, -hz), xf(hx, hy, hz), uv_side, xd(1, 0, 0))
    ob.add_quad(xf(-hx, -hy, -hz), xf(-hx, -hy, hz), xf(-hx, hy, hz), xf(-hx, hy, -hz), uv_side, xd(-1, 0, 0))
    ob.add_quad(xf(-hx, hy, hz), xf(hx, hy, hz), xf(hx, hy, -hz), xf(-hx, hy, -hz), uv_top, xd(0, 1, 0))
    ob.add_quad(xf(-hx, -hy, -hz), xf(hx, -hy, -hz), xf(hx, -hy, hz), xf(-hx, -hy, hz), uv_bottom, xd(0, -1, 0))


def add_cylinder_between(
    ob: ObjBuilder,
    p0: tuple[float, float, float],
    p1: tuple[float, float, float],
    r0: float,
    r1: float,
    segs: int,
    uv_side,
    uv_cap=None,
    cap0: bool = True,
    cap1: bool = True,
    smooth: bool = True,
):
    if uv_cap is None:
        uv_cap = uv_side
    axis = v_sub(p1, p0)
    length = math.sqrt(axis[0] * axis[0] + axis[1] * axis[1] + axis[2] * axis[2])
    if length < 1e-6:
        return
    ax = (axis[0] / length, axis[1] / length, axis[2] / length)
    up_ref = (0.0, 1.0, 0.0) if abs(ax[1]) < 0.92 else (1.0, 0.0, 0.0)
    tangent = v_norm(v_cross(up_ref, ax))
    bitangent = v_norm(v_cross(ax, tangent))

    u0, v0, u1, v1 = uv_side
    cu0, cv0, cu1, cv1 = uv_cap
    ccu, ccv = 0.5 * (cu0 + cu1), 0.5 * (cv0 + cv1)
    cr_u, cr_v = 0.44 * (cu1 - cu0), 0.44 * (cv1 - cv0)
    slope = (r0 - r1) / length

    def ring_pt(base, r, c, s):
        return (
            base[0] + r * (c * tangent[0] + s * bitangent[0]),
            base[1] + r * (c * tangent[1] + s * bitangent[1]),
            base[2] + r * (c * tangent[2] + s * bitangent[2]),
        )

    def rad_dir(c, s):
        return (
            c * tangent[0] + s * bitangent[0],
            c * tangent[1] + s * bitangent[1],
            c * tangent[2] + s * bitangent[2],
        )

    for i in range(segs):
        a0 = (2.0 * math.pi * i) / segs
        a1 = (2.0 * math.pi * (i + 1)) / segs
        c0, s0 = math.cos(a0), math.sin(a0)
        c1, s1 = math.cos(a1), math.sin(a1)

        q00 = ring_pt(p0, r0, c0, s0)
        q10 = ring_pt(p0, r0, c1, s1)
        q11 = ring_pt(p1, r1, c1, s1)
        q01 = ring_pt(p1, r1, c0, s0)

        # Verify outward winding against radial direction
        rm = rad_dir(math.cos(0.5 * (a0 + a1)), math.sin(0.5 * (a0 + a1)))
        fn = v_cross(v_sub(q10, q00), v_sub(q11, q00))
        flip = (fn[0] * rm[0] + fn[1] * rm[1] + fn[2] * rm[2]) < 0.0

        tu0 = u0 + (u1 - u0) * (i / segs)
        tu1 = u0 + (u1 - u0) * ((i + 1) / segs)
        if smooth:
            d0, d1 = rad_dir(c0, s0), rad_dir(c1, s1)
            n0 = v_norm((d0[0] + slope * ax[0], d0[1] + slope * ax[1], d0[2] + slope * ax[2]))
            n1 = v_norm((d1[0] + slope * ax[0], d1[1] + slope * ax[1], d1[2] + slope * ax[2]))
        else:
            n0 = n1 = v_norm((rm[0] + slope * ax[0], rm[1] + slope * ax[1], rm[2] + slope * ax[2]))

        if not flip:
            ob.add_quad_uv(q00, q10, q11, q01, (tu0, v0), (tu1, v0), (tu1, v1), (tu0, v1), n0, n1, n1, n0)
        else:
            ob.add_quad_uv(q00, q01, q11, q10, (tu0, v0), (tu0, v1), (tu1, v1), (tu1, v0), n0, n0, n1, n1)

        if cap0 and r0 > 1e-4:
            ob.add_tri(
                p0, q10, q00,
                (ccu, ccv),
                (ccu + c1 * cr_u, ccv + s1 * cr_v),
                (ccu + c0 * cr_u, ccv + s0 * cr_v),
                (-ax[0], -ax[1], -ax[2]),
            )
        if cap1 and r1 > 1e-4:
            ob.add_tri(
                p1, q01, q11,
                (ccu, ccv),
                (ccu + c0 * cr_u, ccv + s0 * cr_v),
                (ccu + c1 * cr_u, ccv + s1 * cr_v),
                ax,
            )


# ---------------------------------------------------------------------------
# 512x512 Procedural Atlas Textures
# ---------------------------------------------------------------------------
def gen_truck_rust_texture(out_path: Path):
    """4-quadrant 512x512 atlas for abandoned Soviet GAZ-53/ZIL-130 flatbed truck."""
    rng = random.Random(5101)
    img = Image.new("RGB", (512, 512), (82, 84, 70))
    draw = ImageDraw.Draw(img)

    # TL (0..255, 0..255): Peeling Soviet olive-khaki paint + heavy rust streaks + rivets
    for y in range(256):
        drip = math.sin(y * 0.05) * 0.5 + 0.5
        for x in range(256):
            wave = (
                math.sin(x * 0.045 + y * 0.025)
                + 0.6 * math.cos(x * 0.11 - y * 0.07)
                + 0.35 * math.sin(x * 0.23 + y * 0.19)
            )
            streak = math.sin(x * 0.17) * math.cos(y * 0.022)
            rust_mask = max(0.0, min(1.0, (wave - 0.55) * 0.9 + (streak - 0.35) * 0.6 + (y / 255.0) * 0.28 - 0.15))
            noise = rng.randint(-10, 10)
            # Olive-khaki Soviet military/civilian paint
            pr, pg, pb = 88 + noise, 98 + noise, 66 + noise
            # Deep oxide rust
            rr, rg, rb = 114 + int(drip * 18) + noise, 56 + noise // 2, 34 + noise // 3
            r = clamp8(pr * (1.0 - rust_mask) + rr * rust_mask)
            g = clamp8(pg * (1.0 - rust_mask) + rg * rust_mask)
            b = clamp8(pb * (1.0 - rust_mask) + rb * rust_mask)
            img.putpixel((x, y), (r, g, b))
    # Panel seam lines & rivets
    draw.rectangle([3, 3, 252, 252], outline=(46, 38, 30), width=3)
    draw.line([(0, 128), (255, 128)], fill=(48, 38, 30), width=2)
    draw.line([(128, 0), (128, 255)], fill=(52, 42, 32), width=2)
    for rx in range(16, 256, 24):
        for ry in (12, 120, 136, 244):
            draw.ellipse([rx - 2, ry - 2, rx + 2, ry + 2], fill=(56, 44, 34))

    # TR (256..511, 0..255): Upper half = dusty cracked windshield glass; Lower half = radiator grille slats
    for y in range(128):
        sky = 1.0 - y / 128.0
        for x in range(256, 512):
            dust = max(0.0, (y - 68) / 60.0) * 0.55
            n = rng.randint(-6, 6)
            r = clamp8(38 + sky * 24 + dust * 46 + n)
            g = clamp8(46 + sky * 30 + dust * 44 + n)
            b = clamp8(50 + sky * 34 + dust * 36 + n)
            img.putpixel((x, y), (r, g, b))
    # Subtle glass crack lines
    draw.line([(330, 16), (355, 58), (392, 92)], fill=(120, 130, 126), width=1)
    draw.line([(355, 58), (326, 86)], fill=(112, 122, 118), width=1)
    draw.rectangle([259, 3, 508, 124], outline=(34, 30, 26), width=4)

    for y in range(128, 256):
        slat_pos = (y - 128) % 16
        in_gap = slat_pos < 7
        for x in range(256, 512):
            n = rng.randint(-7, 7)
            if in_gap:
                # Dark radiator cavity behind slats
                r, g, b = clamp8(20 + n), clamp8(18 + n), clamp8(16 + n)
            else:
                rust = 0.35 + 0.3 * math.sin(x * 0.08 + y * 0.14)
                r = clamp8(86 + rust * 34 + n)
                g = clamp8(68 - rust * 12 + n)
                b = clamp8(50 - rust * 16 + n)
            img.putpixel((x, y), (r, g, b))
    draw.rectangle([259, 131, 508, 252], outline=(46, 36, 28), width=4)
    # Headlight bright glass inset in bottom-right corner of grille quad? Keep separate clean circle near x=470
    draw.ellipse([444, 198, 498, 246], fill=(176, 174, 152), outline=(64, 52, 42), width=4)

    # BL (0..255, 256..511): Weathered cargo bed planks + rusted iron frame straps
    for y in range(256, 512):
        plank_idx = (y - 256) // 32
        plank_y = (y - 256) % 32
        gap = plank_y <= 1 or plank_y >= 31
        tone = ((plank_idx * 17) % 19) - 9
        for x in range(256):
            grain = math.sin(x * 0.05 + plank_idx * 2.1) * 7 + math.sin(y * 0.8 + x * 0.02) * 4
            n = rng.randint(-8, 8)
            if gap:
                r, g, b = 34, 28, 22
            else:
                r = clamp8(98 + tone + grain + n)
                g = clamp8(80 + tone * 0.8 + grain * 0.8 + n)
                b = clamp8(58 + tone * 0.6 + grain * 0.6 + n)
            img.putpixel((x, y), (r, g, b))
    # Iron corner straps
    for sx in (18, 124, 232):
        draw.rectangle([sx - 4, 256, sx + 4, 511], fill=(78, 52, 38), outline=(44, 30, 22))

    # BR (256..511, 256..511): Dark rubber tire tread + rusty chassis/rim steel
    for y in range(256, 512):
        tread = math.sin(y * 0.45) > 0.25
        for x in range(256, 512):
            n = rng.randint(-7, 7)
            if x < 384:
                # Tire rubber with muddy tread grooves
                chevron = math.sin((y + abs(x - 320) * 0.7) * 0.35)
                mud = 1.0 if chevron < -0.35 else 0.0
                r = clamp8(38 + mud * 26 + (4 if tread else -4) + n)
                g = clamp8(36 + mud * 22 + (4 if tread else -4) + n)
                b = clamp8(34 + mud * 16 + (3 if tread else -3) + n)
            else:
                # Dark oily steel / chassis / wheel rim
                rust = max(0.0, math.sin(x * 0.07 + y * 0.06) * 0.5 + 0.2)
                r = clamp8(62 + rust * 42 + n)
                g = clamp8(54 + rust * 14 + n)
                b = clamp8(48 + n)
            img.putpixel((x, y), (r, g, b))
    draw.line([(384, 256), (384, 511)], fill=(26, 22, 18), width=2)

    out_path.parent.mkdir(parents=True, exist_ok=True)
    img.save(out_path)


def gen_cordon_props_atlas_texture(out_path: Path):
    """4-quadrant 512x512 atlas for campfire, PO-2 concrete fence, and utility pole."""
    rng = random.Random(5202)
    img = Image.new("RGB", (512, 512), (96, 96, 92))
    draw = ImageDraw.Draw(img)

    # TL (0..255, 0..255): Charred blackened firewood with glowing ember fissures
    for y in range(256):
        end_glow = max(0.0, (y - 196) / 60.0)
        for x in range(256):
            bark = math.sin(x * 0.28 + math.sin(y * 0.08) * 2.0)
            crack = 1.0 if (bark < -0.82 and rng.random() < 0.72) else 0.0
            n = rng.randint(-8, 8)
            glow = crack * (0.45 + 0.55 * end_glow)
            base_r = 44 + bark * 12 + n
            base_g = 36 + bark * 9 + n
            base_b = 30 + bark * 7 + n
            r = clamp8(base_r * (1.0 - glow) + 215 * glow)
            g = clamp8(base_g * (1.0 - glow) + 92 * glow)
            b = clamp8(base_b * (1.0 - glow) + 24 * glow)
            img.putpixel((x, y), (r, g, b))

    # TR (256..511, 0..255): Left half = soot-darkened hearth stones; Right half = blackened cast-iron pot/tripod
    for y in range(256):
        soot = max(0.0, (y - 140) / 116.0) * 0.5
        for x in range(256, 384):
            pat = math.sin(x * 0.14) * math.cos(y * 0.13) + 0.5 * math.sin((x + y) * 0.21)
            n = rng.randint(-12, 12)
            base = (112 + pat * 16 + n) * (1.0 - soot)
            img.putpixel((x, y), (clamp8(base * 1.02), clamp8(base * 0.99), clamp8(base * 0.93)))
        for x in range(384, 512):
            n = rng.randint(-7, 7)
            soot_patch = math.sin(x * 0.11 + y * 0.09) * 0.5 + 0.5
            r = clamp8(38 + soot_patch * 22 + n)
            g = clamp8(36 + soot_patch * 18 + n)
            b = clamp8(34 + soot_patch * 16 + n)
            img.putpixel((x, y), (r, g, b))
    draw.line([(384, 0), (384, 255)], fill=(22, 20, 18), width=2)

    # BL (0..255, 256..511): Soviet PO-2 concrete fence slab (diamond bevel shading, moss, damp bottom)
    for y in range(256, 512):
        ly = y - 256
        damp = max(0.0, (ly - 180) / 76.0)
        for x in range(256):
            # Subtle repeating diamond bevel shading inside the slab texture
            dx = abs(((x % 64) - 32) / 32.0)
            dy = abs(((ly % 64) - 32) / 32.0)
            bevel = 1.0 - (dx + dy)
            shade = max(-14, min(14, bevel * 24))
            moss = max(0.0, math.sin(x * 0.05) * math.cos(ly * 0.04)) * damp * 0.45
            n = rng.randint(-10, 10)
            r = clamp8(138 + shade - damp * 32 - moss * 20 + n)
            g = clamp8(140 + shade - damp * 24 + moss * 14 + n)
            b = clamp8(132 + shade - damp * 34 - moss * 18 + n)
            img.putpixel((x, y), (r, g, b))
    draw.rectangle([3, 259, 252, 508], outline=(78, 80, 74), width=4)

    # BR (256..511, 256..511): Top half = weathered concrete pole; Bottom-left = rusty steel; Bottom-right = porcelain insulator
    for y in range(256, 384):
        ly = y - 256
        moss = max(0.0, (ly - 86) / 42.0)
        for x in range(256, 512):
            grain = math.sin(x * 0.16) * 5 + math.cos(ly * 0.22) * 4
            n = rng.randint(-9, 9)
            r = clamp8(146 + grain - moss * 26 + n)
            g = clamp8(148 + grain - moss * 16 + n)
            b = clamp8(142 + grain - moss * 28 + n)
            img.putpixel((x, y), (r, g, b))
    for y in range(384, 512):
        for x in range(256, 384):
            rust = math.sin(x * 0.09 + y * 0.07) * 0.5 + 0.5
            n = rng.randint(-8, 8)
            r = clamp8(74 + rust * 42 + n)
            g = clamp8(56 + rust * 12 + n)
            b = clamp8(44 + n)
            img.putpixel((x, y), (r, g, b))
        for x in range(384, 512):
            glaze = math.sin((x - 384) * 0.09) * 14
            n = rng.randint(-4, 4)
            r = clamp8(68 + glaze + n)
            g = clamp8(84 + glaze + n)
            b = clamp8(92 + glaze + n)
            img.putpixel((x, y), (r, g, b))
    draw.line([(256, 384), (511, 384)], fill=(42, 38, 34), width=2)
    draw.line([(384, 384), (384, 511)], fill=(42, 38, 34), width=2)

    out_path.parent.mkdir(parents=True, exist_ok=True)
    img.save(out_path)


# ---------------------------------------------------------------------------
# Low-Poly OBJ Models (RH CCW, ground pivot Y = 0.0)
# ---------------------------------------------------------------------------
def build_cordon_truck_obj(out_path: Path):
    """Abandoned Soviet GAZ-53/ZIL-130 flatbed truck (~600-750 tris, length ~5.2m, width ~2.16m, height ~2.30m)."""
    ob = ObjBuilder("Abandoned Soviet GAZ-53/ZIL-130 flatbed truck (RH CCW, front +Z, Y=0 ground)")
    # truck_rust.t360 UV quadrants
    UV_CAB   = (0.02, 0.52, 0.48, 0.98)  # TL: olive-khaki peeling paint + rust
    UV_GLASS = (0.52, 0.77, 0.98, 0.98)  # TR upper: dusty dark windshield glass
    UV_GRILL = (0.52, 0.52, 0.92, 0.73)  # TR lower: radiator grille slats
    UV_HEADL = (0.88, 0.52, 0.97, 0.62)  # TR corner: headlight glass
    UV_WOOD  = (0.02, 0.02, 0.48, 0.48)  # BL: weathered cargo wood planks
    UV_TIRE  = (0.52, 0.02, 0.73, 0.48)  # BR left: dark rubber tire tread
    UV_STEEL = (0.77, 0.02, 0.98, 0.48)  # BR right: dark oily chassis / steel / rim

    # 1. Chassis frame rails & crossmembers (y = 0.48..0.64)
    for sx in (-0.42, 0.42):
        add_obox(ob, sx, 0.56, 0.05, 0.12, 0.18, 4.92, UV_STEEL)
    for cz in (-2.15, 2.25):
        add_obox(ob, 0.0, 0.56, cz, 0.96, 0.14, 0.12, UV_STEEL)
    # Front heavy steel bumper & rear tow bar
    add_obox(ob, 0.0, 0.56, 2.55, 2.04, 0.22, 0.16, UV_STEEL)
    add_obox(ob, 0.0, 0.50, -2.46, 1.72, 0.14, 0.12, UV_STEEL)
    # Exhaust pipe along left underside
    add_cylinder_between(ob, (-0.52, 0.46, 0.55), (-0.64, 0.40, -1.65), 0.045, 0.045, 4, UV_STEEL, UV_STEEL, cap0=False)

    # 2. Axles & 4 Multi-Segment Wheels (radius = 0.46m -> bottom at y = 0.0)
    wheel_r = 0.46
    wheel_w = 0.28
    # Front & rear axles
    add_cylinder_between(ob, (-0.98, wheel_r, 1.68), (0.98, wheel_r, 1.68), 0.065, 0.065, 4, UV_STEEL, UV_STEEL, cap0=False, cap1=False)
    add_cylinder_between(ob, (-1.02, wheel_r, -1.32), (1.02, wheel_r, -1.32), 0.08, 0.08, 4, UV_STEEL, UV_STEEL, cap0=False, cap1=False)
    # Differential pumpkin on rear axle
    add_obox(ob, 0.0, wheel_r, -1.32, 0.34, 0.32, 0.34, UV_STEEL)

    wheel_positions = [
        (-0.88, 1.68, wheel_w),
        (0.88, 1.68, wheel_w),
        (-0.86, -1.32, 0.46),  # dual rear tires simulated wider
        (0.86, -1.32, 0.46),
    ]
    for wx, wz, ww in wheel_positions:
        sign = -1.0 if wx < 0.0 else 1.0
        add_cylinder_between(
            ob,
            (wx - ww * 0.5, wheel_r, wz),
            (wx + ww * 0.5, wheel_r, wz),
            wheel_r, wheel_r, 8,
            UV_TIRE, UV_STEEL,
        )
        # Outer rim hubcap protruding slightly
        add_cylinder_between(
            ob,
            (wx + sign * ww * 0.46, wheel_r, wz),
            (wx + sign * (ww * 0.5 + 0.06), wheel_r, wz),
            0.22, 0.19, 6,
            UV_CAB, UV_STEEL, cap0=False,
        )

    # 3. Sloped Soviet Hood, Radiator Grille, Fenders & Headlights
    # Engine bay lower core
    add_obox(ob, 0.0, 1.02, 1.66, 1.24, 0.66, 1.44, UV_CAB)
    # Slightly sloped top hood lid
    add_obox(ob, 0.0, 1.38, 1.62, 1.20, 0.12, 1.46, UV_CAB, UV_CAB, UV_STEEL, rx_deg=5.0)
    # Radiator grille face
    add_obox(ob, 0.0, 1.00, 2.39, 1.18, 0.62, 0.06, UV_CAB, UV_GRILL, UV_STEEL)
    # Left & right curved front fenders over front wheels
    for sx in (-0.82, 0.82):
        add_obox(ob, sx, 1.02, 1.68, 0.48, 0.10, 0.96, UV_CAB)
        add_obox(ob, sx, 0.86, 2.20, 0.48, 0.36, 0.12, UV_CAB, UV_CAB, UV_STEEL, rx_deg=-18.0)
        add_obox(ob, sx, 0.82, 1.14, 0.46, 0.42, 0.12, UV_CAB, UV_CAB, UV_STEEL, rx_deg=20.0)
        # Round headlights
        add_cylinder_between(ob, (sx * 0.92, 0.96, 2.24), (sx * 0.92, 0.96, 2.36), 0.11, 0.10, 6, UV_STEEL, UV_HEADL, cap0=False)
        # Side cab steps
        add_obox(ob, sx * 1.05, 0.56, 0.55, 0.24, 0.06, 0.64, UV_STEEL)

    # 4. Cab (doors, back wall, recessed windshield/side windows, slightly rusted rounded roof)
    # Lower cab tub (y = 0.66..1.42)
    add_obox(ob, 0.0, 1.04, 0.42, 1.88, 0.76, 1.22, UV_CAB)
    # Upper cab back wall
    add_obox(ob, 0.0, 1.76, -0.14, 1.82, 0.72, 0.14, UV_CAB)
    # Front A-pillars & side B-pillars
    for sx in (-0.84, 0.84):
        add_obox(ob, sx, 1.76, 0.94, 0.12, 0.72, 0.14, UV_CAB, UV_CAB, UV_CAB, rx_deg=-12.0)
        add_obox(ob, sx, 1.76, -0.06, 0.12, 0.72, 0.16, UV_CAB)
        # Recessed side door glass
        add_obox(ob, sx * 0.97, 1.74, 0.42, 0.04, 0.52, 0.82, UV_GLASS)
        # Side mirror housing
        add_obox(ob, sx * 1.18, 1.66, 0.84, 0.06, 0.24, 0.14, UV_STEEL, UV_GLASS, UV_STEEL)
    # Recessed angled windshield
    add_obox(ob, 0.0, 1.75, 0.92, 1.60, 0.58, 0.05, UV_GLASS, UV_GLASS, UV_GLASS, rx_deg=-12.0)
    # Cab roof + slightly recessed brow cap omitted to stay lean inside 500-800 tris
    add_obox(ob, 0.0, 2.15, 0.36, 1.84, 0.16, 1.24, UV_CAB)

    # 5. Flatbed Wooden Cargo Body (z = -2.42..-0.28, bottom at y = 0.74)
    # Cargo floor deck
    add_obox(ob, 0.0, 0.78, -1.35, 2.14, 0.10, 2.40, UV_WOOD, UV_STEEL, UV_WOOD)
    # Front headboard (tall, right behind cab)
    add_obox(ob, 0.0, 1.28, -0.20, 2.14, 0.92, 0.10, UV_WOOD)
    # Sideboards with vertical steel stake ribs
    for sx in (-1.03, 1.03):
        add_obox(ob, sx, 1.14, -1.35, 0.09, 0.64, 2.36, UV_WOOD)
        for rz in (-2.25, -1.35, -0.45):
            add_obox(ob, sx * 1.05, 1.14, rz, 0.05, 0.70, 0.07, UV_STEEL)
    # Open / crooked hanging rear tailgate (gives unmistakable abandoned silhouette!)
    add_obox(ob, 0.0, 0.62, -2.74, 2.08, 0.56, 0.09, UV_WOOD, UV_WOOD, UV_WOOD, rx_deg=56.0, rz_deg=5.0)
    # Spare tire resting at an angle inside cargo bed
    add_cylinder_between(ob, (-0.35, 0.84, -0.95), (-0.28, 1.12, -0.86), 0.44, 0.44, 8, UV_TIRE, UV_STEEL, cap0=False)
    # Rusted fuel tank mounted on right chassis side between cab and rear wheel
    add_obox(ob, 0.68, 0.56, -0.18, 0.34, 0.34, 0.72, UV_STEEL)

    ob.write(out_path)


def build_cordon_pole_obj(out_path: Path):
    """Soviet concrete utility pole with angled base strut, climbing rungs, steel crossarm & 3 ceramic insulators."""
    ob = ObjBuilder("Soviet Concrete Power Pole (RH CCW, Y=0 ground, height 5.4m)")
    UV_CONC = (0.52, 0.27, 0.98, 0.48)   # BR top: weathered concrete pole
    UV_IRON = (0.52, 0.02, 0.73, 0.23)   # BR bottom-left: rusty steel crossarm/rungs
    UV_INS  = (0.77, 0.02, 0.98, 0.23)   # BR bottom-right: ceramic insulator

    # Main tapered concrete shaft (y = 0.0..5.40m)
    add_cylinder_between(ob, (0.0, 0.0, 0.0), (0.0, 5.40, 0.0), 0.17, 0.105, 6, UV_CONC, UV_CONC, cap0=False)
    # Base plinth collar
    add_obox(ob, 0.0, 0.18, 0.0, 0.40, 0.36, 0.40, UV_CONC)
    # Angled concrete brace strut on back side
    add_cylinder_between(ob, (0.0, 0.0, -0.78), (0.0, 2.35, -0.10), 0.095, 0.08, 4, UV_CONC, UV_CONC, cap0=False, cap1=False)
    # Steel collar clamp at strut junction
    add_obox(ob, 0.0, 2.35, -0.02, 0.28, 0.10, 0.32, UV_IRON)

    # 4 alternating steel climbing rungs
    for i in range(4):
        ry = 1.65 + i * 0.78
        side = -1.0 if (i % 2 == 0) else 1.0
        add_obox(ob, side * 0.17, ry, 0.0, 0.16, 0.035, 0.04, UV_IRON)

    # Upper steel crossarm (траверса) + diagonal braces
    add_obox(ob, 0.0, 4.92, 0.0, 1.96, 0.08, 0.10, UV_IRON)
    add_obox(ob, 0.0, 4.92, 0.0, 0.24, 0.18, 0.26, UV_IRON)
    add_cylinder_between(ob, (0.0, 4.44, 0.0), (-0.54, 4.90, 0.0), 0.025, 0.025, 4, UV_IRON, UV_IRON, cap0=False, cap1=False)
    add_cylinder_between(ob, (0.0, 4.44, 0.0), (0.54, 4.90, 0.0), 0.025, 0.025, 4, UV_IRON, UV_IRON, cap0=False, cap1=False)

    # Lower secondary lamp bracket arm pointing -X (toward road)
    add_obox(ob, -0.52, 4.40, 0.0, 1.02, 0.06, 0.07, UV_IRON)
    add_obox(ob, -0.92, 4.30, 0.0, 0.28, 0.10, 0.20, UV_IRON)

    # 3 ceramic pin insulators on crossarm + 1 top insulator on pole tip
    for ix in (-0.82, -0.34, 0.82):
        add_cylinder_between(ob, (ix, 4.96, 0.0), (ix, 5.10, 0.0), 0.038, 0.035, 4, UV_IRON, UV_IRON, cap0=False, cap1=False)
        add_cylinder_between(ob, (ix, 5.08, 0.0), (ix, 5.24, 0.0), 0.072, 0.038, 5, UV_INS, UV_INS, cap0=False)
    # Pole cap finial insulator
    add_cylinder_between(ob, (0.0, 5.40, 0.0), (0.0, 5.62, 0.0), 0.06, 0.032, 5, UV_INS, UV_INS, cap0=False)

    ob.write(out_path)


def build_cordon_campfire_obj(out_path: Path):
    """Detailed campfire: 10-stone ring, ash mound, 4 crossed charred logs, 3-leg tripod & hanging pot."""
    ob = ObjBuilder("Rookie Village Campfire (RH CCW, Y=0 base on courtyard pad)")
    UV_LOG   = (0.02, 0.52, 0.48, 0.98)  # TL: charred firewood w/ ember fissures
    UV_STONE = (0.52, 0.52, 0.73, 0.98)  # TR left: soot-darkened stones
    UV_IRON  = (0.77, 0.52, 0.98, 0.98)  # TR right: blackened cast iron

    # 1. Central ash / ember mound
    add_cylinder_between(ob, (0.0, 0.0, 0.0), (0.0, 0.14, 0.0), 0.54, 0.30, 8, UV_LOG, UV_LOG, cap0=False)

    # 2. 10 hearth stones forming a rough ring (radius ~0.62m)
    rng = random.Random(77)
    for i in range(10):
        ang = (2.0 * math.pi * i) / 10.0 + rng.uniform(-0.08, 0.08)
        rr = 0.62 + rng.uniform(-0.04, 0.05)
        sx = 0.24 + rng.uniform(-0.04, 0.06)
        sy = 0.18 + rng.uniform(-0.03, 0.06)
        sz = 0.19 + rng.uniform(-0.03, 0.05)
        cx = math.cos(ang) * rr
        cz = math.sin(ang) * rr
        yaw = math.degrees(ang) + rng.uniform(-22.0, 22.0)
        add_obox(ob, cx, sy * 0.48, cz, sx, sy, sz, UV_STONE, UV_STONE, UV_STONE,
                 rx_deg=rng.uniform(-6, 6), ry_deg=yaw, rz_deg=rng.uniform(-6, 6))

    # 3. 4 crossed charred logs leaning into the fire center
    log_angles = [18.0, 108.0, 205.0, 294.0]
    for idx, deg in enumerate(log_angles):
        rad = math.radians(deg)
        r_out = 0.56 if (idx % 2 == 0) else 0.52
        p_out = (math.cos(rad) * r_out, 0.08, math.sin(rad) * r_out)
        p_in  = (-math.cos(rad) * 0.14, 0.28 + (idx % 2) * 0.05, -math.sin(rad) * 0.14)
        add_cylinder_between(ob, p_out, p_in, 0.065, 0.052, 5, UV_LOG, UV_LOG)

    # 4. 3-legged iron tripod spanning outside the stones (legs meet at apex y = 1.16m)
    for i in range(3):
        ang = math.radians(30.0 + i * 120.0)
        foot = (math.cos(ang) * 0.80, 0.0, math.sin(ang) * 0.80)
        tip = (math.cos(ang) * (-0.08), 1.24, math.sin(ang) * (-0.08))
        add_cylinder_between(ob, foot, tip, 0.024, 0.020, 4, UV_IRON, UV_IRON, cap0=False, cap1=False)
    # Apex binding ring + chain rod
    add_obox(ob, 0.0, 1.14, 0.0, 0.11, 0.06, 0.11, UV_IRON)
    add_cylinder_between(ob, (0.0, 1.12, 0.0), (0.0, 0.82, 0.0), 0.015, 0.015, 4, UV_IRON, UV_IRON, cap0=False, cap1=False)

    # 5. Suspended blackened cast-iron cooking pot (котелок) above the embers (y = 0.54..0.76m)
    add_cylinder_between(ob, (0.0, 0.54, 0.0), (0.0, 0.74, 0.0), 0.13, 0.155, 8, UV_IRON, UV_IRON, cap1=False)
    # Pot flared rim & domed lid
    add_cylinder_between(ob, (0.0, 0.74, 0.0), (0.0, 0.78, 0.0), 0.168, 0.14, 8, UV_IRON, UV_IRON, cap0=False)
    # Pot bail handle
    add_cylinder_between(ob, (-0.15, 0.74, 0.0), (0.0, 0.85, 0.0), 0.012, 0.012, 4, UV_IRON, UV_IRON, cap0=False, cap1=False)
    add_cylinder_between(ob, (0.15, 0.74, 0.0), (0.0, 0.85, 0.0), 0.012, 0.012, 4, UV_IRON, UV_IRON, cap0=False, cap1=False)

    ob.write(out_path)


def build_cordon_fence_obj(out_path: Path):
    """Soviet PO-2 concrete fence section (3.80m wide x 1.78m tall x 0.16m thick) with 3D raised diamonds."""
    ob = ObjBuilder("Soviet PO-2 Concrete Fence Slab with Diamond Reliefs (RH CCW, Y=0 ground)")
    UV_PO2  = (0.02, 0.02, 0.48, 0.48)   # BL: PO-2 diamond concrete
    UV_CONC = (0.52, 0.27, 0.98, 0.48)   # BR top: plain weathered concrete

    # Base plinth footing & main wall slab
    add_obox(ob, 0.0, 0.12, 0.0, 3.84, 0.24, 0.28, UV_CONC)
    add_obox(ob, 0.0, 0.96, 0.0, 3.60, 1.48, 0.15, UV_PO2)
    # Top sloped cap coping
    add_obox(ob, 0.0, 1.74, 0.0, 3.88, 0.10, 0.26, UV_CONC)

    # 2 sturdy concrete end pilasters with pyramid caps
    for sx in (-1.82, 1.82):
        add_obox(ob, sx, 0.92, 0.0, 0.24, 1.84, 0.28, UV_CONC)
        add_obox(ob, sx, 1.86, 0.0, 0.30, 0.08, 0.34, UV_CONC)

    # 3D raised PO-2 diamond reliefs («ромбики») on BOTH +Z and -Z faces (5 columns x 2 rows = 10 per side)
    cols = [-1.28, -0.64, 0.0, 0.64, 1.28]
    rows = [0.64, 1.24]
    dw, dh, depth = 0.24, 0.22, 0.055
    for side in (-1.0, 1.0):
        z_base = side * 0.075
        z_tip = side * (0.075 + depth)
        for cx in cols:
            for cy in rows:
                pt_top = (cx, cy + dh, z_base)
                pt_r   = (cx + dw, cy, z_base)
                pt_bot = (cx, cy - dh, z_base)
                pt_l   = (cx - dw, cy, z_base)
                pt_tip = (cx, cy, z_tip)
                # 4 pyramid bevel facets facing outward
                uv_c = (0.25, 0.25)
                uv_a = (0.14, 0.25)
                uv_b = (0.36, 0.25)
                ob.add_tri(pt_top, pt_r, pt_tip, uv_a, uv_b, uv_c, (0.35, 0.35, side))
                ob.add_tri(pt_r, pt_bot, pt_tip, uv_a, uv_b, uv_c, (0.35, -0.35, side))
                ob.add_tri(pt_bot, pt_l, pt_tip, uv_a, uv_b, uv_c, (-0.35, -0.35, side))
                ob.add_tri(pt_l, pt_top, pt_tip, uv_a, uv_b, uv_c, (-0.35, 0.35, side))

    ob.write(out_path)


# ---------------------------------------------------------------------------
# Stage C: nature props (all reuse pine_tree.t360 -> no new texture slots)
# ---------------------------------------------------------------------------
# pine_tree.t360 right half = olive pine needles: reads as fine grass when stretched
UV_GRASS = (0.52, 0.36, 0.98, 0.64)
# narrow v-band keeps the texture's baked vertical gradient (and thus banding) low


def write_smooth_obj(tris, out_path: Path, comment: str, crease_deg: float = 52.0):
    """Write RH CCW triangles with area-weighted vertex normals.

    tris: [(p0, p1, p2, uv0, uv1, uv2)] already wound CCW-outward. Normals are
    smoothed across faces that meet within crease_deg (hard edge otherwise).
    Degenerate triangles are dropped."""
    face_n, face_a = [], []
    tris_ok = []
    by_pos: dict[tuple[float, float, float], list[int]] = {}
    for tri in tris:
        p0, p1, p2 = tri[0], tri[1], tri[2]
        n = v_cross(v_sub(p1, p0), v_sub(p2, p0))
        area2 = math.sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2])
        if area2 < 1e-9:
            continue
        fi = len(tris_ok)
        tris_ok.append(tri)
        face_n.append((n[0] / area2, n[1] / area2, n[2] / area2))
        face_a.append(area2)
        for p in (p0, p1, p2):
            by_pos.setdefault((round(p[0], 4), round(p[1], 4), round(p[2], 4)), []).append(fi)

    cos_crease = math.cos(math.radians(crease_deg))
    corners = list(_smooth_corners(tris_ok, face_n, face_a, by_pos, cos_crease))
    out_path.parent.mkdir(parents=True, exist_ok=True)
    with out_path.open("w", encoding="utf-8") as f:
        f.write(f"# {comment}\n")
        for p, uv, n in corners:
            f.write(f"v {p[0]:.5f} {p[1]:.5f} {p[2]:.5f}\n")
        for p, uv, n in corners:
            f.write(f"vt {uv[0]:.5f} {uv[1]:.5f}\n")
        for p, uv, n in corners:
            f.write(f"vn {n[0]:.5f} {n[1]:.5f} {n[2]:.5f}\n")
        for i in range(len(tris_ok)):
            a, b, c = 3 * i + 1, 3 * i + 2, 3 * i + 3
            f.write(f"f {a}/{a}/{a} {b}/{b}/{b} {c}/{c}/{c}\n")
    return len(tris_ok)


def _smooth_corners(tris_ok, face_n, face_a, by_pos, cos_crease):
    """Yield (pos, uv, normal) for every triangle corner (3 per triangle)."""
    corners = []
    for fi, tri in enumerate(tris_ok):
        fn = face_n[fi]
        for ci in range(3):
            p = tri[ci]
            uv = tri[3 + ci]
            sx = sy = sz = 0.0
            for fj in by_pos[(round(p[0], 4), round(p[1], 4), round(p[2], 4))]:
                nj = face_n[fj]
                if nj[0] * fn[0] + nj[1] * fn[1] + nj[2] * fn[2] >= cos_crease:
                    sx += nj[0] * face_a[fj]
                    sy += nj[1] * face_a[fj]
                    sz += nj[2] * face_a[fj]
            corners.append((p, uv, v_norm((sx, sy, sz))))
    return corners


def _tri_up(p0, p1, p2, uv0, uv1, uv2):
    """Triangle wound so its face normal points along +Y (heightfield convention)."""
    n = v_cross(v_sub(p1, p0), v_sub(p2, p0))
    if n[1] < 0.0:
        p1, p2 = p2, p1
        uv1, uv2 = uv2, uv1
    return (p0, p1, p2, uv0, uv1, uv2)


def _heightfield_tris(xs, zs, hfun, uvfun):
    """Rectangular heightfield -> upward triangles. Fully flat triangles are skipped
    (they would z-fight with the ground grid at y = 0)."""
    H = [[hfun(x, z) for z in zs] for x in xs]
    tris = []
    for ix in range(len(xs) - 1):
        for iz in range(len(zs) - 1):
            x0, x1, z0, z1 = xs[ix], xs[ix + 1], zs[iz], zs[iz + 1]
            ha, hb, hc, hd = H[ix][iz], H[ix + 1][iz], H[ix + 1][iz + 1], H[ix][iz + 1]
            A = (x0, ha, z0)
            B = (x1, hb, z0)
            C = (x1, hc, z1)
            D = (x0, hd, z1)
            # pick the diagonal through the two highest corners so both halves slope
            pair = [(A, D, C), (A, C, B)] if (ha + hc >= hb + hd) else [(A, D, B), (D, C, B)]
            for p0, p1, p2 in pair:
                if max(p0[1], p1[1], p2[1]) < 1e-6:
                    continue
                tris.append((p0, p1, p2, uvfun(p0[0], p0[2]), uvfun(p1[0], p1[2]), uvfun(p2[0], p2[2])))
    return tris


def build_cordon_bush_obj(out_path: Path):
    """Voluminous low-poly bush (~1.2 x 0.9 x 1.0 m): 6 crossed twigs + 5 jittered
    icosahedral foliage lumps (136 tris, flat shaded). Needles texture, box-mapped."""
    UV_BARK = (0.02, 0.02, 0.48, 0.98)  # pine_tree.t360 left half: dark fissured bark
    rng = random.Random(4242)
    ob = ObjBuilder("Low-poly voluminous bush: crossed twigs + foliage lumps (RH CCW, Y=0 ground)")

    # 1. Six crossed twigs fanning out of the root collar (3-sided, open ends)
    twig_tips = [
        (0.40, 0.60, 0.10), (-0.36, 0.56, 0.22), (0.10, 0.66, -0.40),
        (-0.24, 0.52, -0.30), (0.32, 0.48, -0.26), (-0.12, 0.68, 0.36),
    ]
    for k, tip in enumerate(twig_tips):
        ang = k * 1.047 + 0.3
        base = (0.05 * math.cos(ang), 0.0, 0.05 * math.sin(ang))
        add_cylinder_between(ob, base, tip, 0.036, 0.016, 3, UV_BARK, UV_BARK, cap0=False, cap1=False, smooth=False)

    # 2. Five irregular foliage lumps (jittered icosahedra, 20 tris each)
    phi = (1.0 + 5.0 ** 0.5) * 0.5
    ico = []
    for a in (-1.0, 1.0):
        for b in (-phi, phi):
            ico += [v_norm((0.0, a, b)), v_norm((a, b, 0.0)), v_norm((b, 0.0, a))]
    edge = 2.0 / math.sqrt(1.0 + phi * phi)
    ico_faces = [
        (i, j, k)
        for i in range(12) for j in range(i + 1, 12) for k in range(j + 1, 12)
        if all(
            abs(math.dist(ico[a], ico[b]) - edge) < 1e-3
            for a, b in ((i, j), (j, k), (i, k))
        )
    ]
    assert len(ico_faces) == 20, len(ico_faces)

    lumps = [  # (cx, cy, cz, rx, ry, rz)
        (0.00, 0.54, 0.00, 0.40, 0.30, 0.38),
        (0.30, 0.38, 0.16, 0.26, 0.21, 0.25),
        (-0.27, 0.40, 0.20, 0.25, 0.20, 0.24),
        (0.06, 0.36, -0.30, 0.27, 0.20, 0.24),
        (-0.16, 0.32, -0.22, 0.22, 0.17, 0.21),
    ]
    u0, v0, u1, v1 = UV_GRASS
    for cx, cy, cz, rx, ry, rz in lumps:
        yaw = rng.uniform(0.0, 6.2831853)
        cyw, syw = math.cos(yaw), math.sin(yaw)
        rad = max(rx, ry, rz)
        jit = [1.0 + rng.uniform(-0.16, 0.16) for _ in range(12)]
        pts = []
        for vi, d in enumerate(ico):
            lx, ly, lz = d[0] * rx * jit[vi], d[1] * ry * jit[vi], d[2] * rz * jit[vi]
            wx = cx + lx * cyw + lz * syw
            wz = cz - lx * syw + lz * cyw
            pts.append((wx, max(cy + ly, 0.045), wz))

        def uv_box(p, axis):
            if axis == 0:
                a, b = (p[2] - cz) / rad, (p[1] - cy) / ry
            elif axis == 1:
                a, b = (p[0] - cx) / rad, (p[2] - cz) / rad
            else:
                a, b = (p[0] - cx) / rad, (p[1] - cy) / ry
            return (u0 + (u1 - u0) * (0.5 + 0.5 * a), v0 + (v1 - v0) * (0.5 + 0.5 * b))

        for i, j, k in ico_faces:
            p0, p1, p2 = pts[i], pts[j], pts[k]
            fn = v_norm(v_cross(v_sub(p1, p0), v_sub(p2, p0)))
            hint = ((p0[0] + p1[0] + p2[0]) / 3.0 - cx, (p0[1] + p1[1] + p2[1]) / 3.0 - cy, (p0[2] + p1[2] + p2[2]) / 3.0 - cz)
            if fn[0] * hint[0] + fn[1] * hint[1] + fn[2] * hint[2] < 0.0:
                p1, p2 = p2, p1
                fn = (-fn[0], -fn[1], -fn[2])
            axis = max(range(3), key=lambda c: abs(fn[c]))
            ob.add_tri(p0, p1, p2, uv_box(p0, axis), uv_box(p1, axis), uv_box(p2, axis), fn)
    ob.write(out_path)


def build_cordon_hill_obj(out_path: Path):
    """Wide asymmetric hill for the map perimeter: ~56 x 18 x 43 m footprint, 242 tris,
    smooth normals. Radial heightfield: offset crest, irregular outline, secondary
    shoulder. Needle texture stretched top-down = distant grass."""
    rng = random.Random(31337)
    SECT, RINGS, H = 22, 6, 16.0
    AX, AZ = 25.0, 17.5            # footprint semi-axes before outline modulation
    apex = (5.5, 0.0, -3.5)        # crest sits east of the footprint centre (asymmetry)
    ts = [0.22, 0.42, 0.60, 0.75, 0.88, 1.0]
    u0, v0, u1, v1 = UV_GRASS

    def outline(theta):
        return 1.0 + 0.12 * math.sin(2.0 * theta + 0.7) + 0.07 * math.cos(3.0 * theta + 2.1) + 0.04 * math.sin(5.0 * theta + 1.3)

    def foot(theta):
        m = outline(theta)
        return (AX * math.cos(theta) * m, 0.0, AZ * math.sin(theta) * m)

    def peak_h(theta):
        return H * (1.0 + 0.16 * math.cos(theta - 0.9) + 0.08 * math.sin(2.0 * theta + 2.0))

    def shoulder(x, z):
        return 4.2 * math.exp(-(((x + 11.5) ** 2) / 70.0 + ((z - 6.5) ** 2) / 45.0))

    feet = [foot(2.0 * math.pi * i / SECT) for i in range(SECT)]
    pos = [[None] * SECT for _ in ts]
    for ri, t in enumerate(ts):
        for i in range(SECT):
            tj = t * (1.0 + rng.uniform(-0.02, 0.02))
            fx, _, fz = feet[i]
            x = apex[0] + (fx - apex[0]) * tj
            z = apex[2] + (fz - apex[2]) * tj
            theta = 2.0 * math.pi * i / SECT
            y = peak_h(theta) * max(0.0, 1.0 - tj * tj) ** 1.15 + shoulder(x, z) * (1.0 - tj * tj)
            pos[ri][i] = (x, y if ri < len(ts) - 1 else 0.0, z)
    top = (apex[0], H * 1.02, apex[2])

    xs = [p[0] for ring in pos for p in ring] + [top[0]]
    zs = [p[2] for ring in pos for p in ring] + [top[2]]
    minx, maxx, minz, maxz = min(xs), max(xs), min(zs), max(zs)

    def uv(x, z):
        return (u0 + (u1 - u0) * (x - minx) / (maxx - minx), v0 + (v1 - v0) * (z - minz) / (maxz - minz))

    def T(p0, p1, p2):
        return _tri_up(p0, p1, p2, uv(p0[0], p0[2]), uv(p1[0], p1[2]), uv(p2[0], p2[2]))

    tris = []
    for i in range(SECT):
        j = (i + 1) % SECT
        tris.append(T(top, pos[0][i], pos[0][j]))
    for ri in range(RINGS - 1):
        for i in range(SECT):
            j = (i + 1) % SECT
            a, b, c, d = pos[ri][i], pos[ri][j], pos[ri + 1][j], pos[ri + 1][i]
            tris.append(T(a, b, c))
            tris.append(T(a, c, d))
    n = write_smooth_obj(tris, out_path, "Perimeter hill: wide asymmetric radial heightfield (RH CCW, Y=0 ground)", crease_deg=85.0)
    assert n == SECT + SECT * (RINGS - 1) * 2, n


def build_cordon_bunker_mound_obj(out_path: Path):
    """Earthen mound over Sidorovich's bunker. Pivot = trader spot (-92.65, 0, -18),
    so in world space local +X points to the corridor exit (east) and local -X covers
    the concrete body. A smooth dome hides the body; a dirt "hood" caps the corridor
    lintel (top 2.725 m, ends at x=+2.25) and stays >= 2.725 m until x=+1.85, so the
    entrance, the door and the trader are never covered. ~166 tris, smooth normals
    with a crease at the hood rim."""
    u0, v0, u1, v1 = UV_GRASS
    # world offsets from the pivot (LH: +X east, +Z north); OBJ z = -world z
    XS = [-13.4, -11.6, -9.6, -7.4, -5.0, -2.6, -1.05, 0.55, 2.20]
    ZS = [-7.4, -5.6, -3.3, -2.6, -1.45, -1.42, 1.42, 1.45, 2.6, 3.3, 5.6, 7.4]
    CX, RX, RZ, HH = -5.4, 7.9, 7.2, 6.4   # dome over the body (body = x -8.65..-1.05, z +-3.3, h 2.7)
    HOOD_X0, HOOD_Y0, HOOD_SLOPE = -1.55, 3.95, 0.35   # hood(x) = 3.95 - 0.35*(x + 1.55)

    def dome(x, z):
        r2 = ((x - CX) / RX) ** 2 + (z / RZ) ** 2
        if r2 >= 1.0:
            return 0.0
        return HH * (1.0 - r2) ** 0.9 * (1.0 + 0.06 * math.sin(x * 0.35 + 1.2) * math.cos(z * 0.4 - 0.7))

    def hood(x):
        return HOOD_Y0 - HOOD_SLOPE * (x - HOOD_X0)

    def height(x, z_obj):
        z = -z_obj
        if abs(x - XS[-1]) < 1e-6 and abs(z) >= 1.45:
            return 0.0  # east rim rests on the ground right behind the portal
        d = dome(x, z)
        if abs(z) <= 1.42 and x >= HOOD_X0 - 1e-6:
            return max(d, hood(x))  # earth hood over the corridor lintel
        return d

    def uv(x, z_obj):
        return (u0 + (u1 - u0) * (x - XS[0]) / (XS[-1] - XS[0]), v0 + (v1 - v0) * (z_obj - ZS[0]) / (ZS[-1] - ZS[0]))

    # entrance / trader clearance is guaranteed by construction - verify it
    for x in (-1.05, 0.0, 0.55, 1.5, 1.85):
        assert height(x, 0.0) >= 2.725 - 1e-6, (x, height(x, 0.0))
    for x in (-8.65, -5.0, -1.05):
        for z in (-3.3, 0.0, 3.3):
            assert height(x, -z) >= 2.75, (x, z, height(x, -z))

    tris = _heightfield_tris(XS, ZS, height, uv)
    n = write_smooth_obj(tris, out_path, "Earthen mound over Sidorovich bunker (pivot = trader spot, RH CCW, Y=0 ground)", crease_deg=46.0)
    assert 140 <= n <= 180, n


def main() -> int:
    stage_c_only = "--stage-c" in sys.argv[1:]
    RAW_DIR.mkdir(parents=True, exist_ok=True)
    OUT_ASSETS.mkdir(parents=True, exist_ok=True)

    # 1. Two new 512x512 DXT1 textures -> .t360
    tex_jobs = [
        ("truck_rust", gen_truck_rust_texture),
        ("cordon_props_atlas", gen_cordon_props_atlas_texture),
    ]
    if not stage_c_only:
        for name, fn in tex_jobs:
            png = RAW_DIR / f"{name}.png"
            t360 = OUT_ASSETS / f"{name}.t360"
            fn(png)
            run_tool([sys.executable, str(CONVERT_TEX), str(png), str(t360), "--format", "dxt1", "--max-size", "512"])

    # 2. Four new detailed low-poly .obj models -> .m360
    mesh_jobs = [
        ("cordon_truck", "metal", build_cordon_truck_obj),
        ("cordon_pole", "concrete", build_cordon_pole_obj),
        ("cordon_campfire", "wood", build_cordon_campfire_obj),
        ("cordon_fence", "concrete", build_cordon_fence_obj),
    ]
    if not stage_c_only:
        for name, mat, fn in mesh_jobs:
            obj = RAW_DIR / f"{name}.obj"
            m360 = OUT_ASSETS / f"{name}.m360"
            fn(obj)
            run_tool([sys.executable, str(CONVERT_MESH), str(obj), str(m360), "--material", mat])
            validate_m360(m360)

    # 3. Stage C nature props (reuse pine_tree.t360) -> Data/Assets + Build/Data/Assets
    build_assets = ROOT / "Build" / "Data" / "Assets"
    stage_c_jobs = [
        ("cordon_bush", "wood", build_cordon_bush_obj, 120, 160),
        ("cordon_hill", "ground", build_cordon_hill_obj, 220, 300),
        ("cordon_bunker_mound", "ground", build_cordon_bunker_mound_obj, 140, 180),
    ]
    for name, mat, fn, lo, hi in stage_c_jobs:
        obj = RAW_DIR / f"{name}.obj"
        m360 = OUT_ASSETS / f"{name}.m360"
        fn(obj)
        run_tool([sys.executable, str(CONVERT_MESH), str(obj), str(m360), "--material", mat])
        validate_m360(m360)
        _, _, vc, ic = struct.unpack_from(">IIII", m360.read_bytes(), 0)
        assert lo <= ic // 3 <= hi, f"{name}: {ic // 3} tris outside {lo}..{hi}"
        build_assets.mkdir(parents=True, exist_ok=True)
        shutil.copy2(m360, build_assets / m360.name)
        print(f"[STAGE-C] {m360.name}: verts={vc} tris={ic // 3} -> {m360} + Build/Data/Assets")

    if stage_c_only:
        print("[DONE] Stage C: generated 3 nature .m360 models (no textures touched).")
    else:
        print("[DONE] Stage B+C: generated 2 new 512x512 .t360 textures, 4 detailed + 3 nature .m360 models.")
    return 0


if __name__ == "__main__":
    sys.exit(main())
