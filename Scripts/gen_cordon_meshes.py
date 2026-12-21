#!/usr/bin/env python3
"""
gen_cordon_meshes.py — Generate low-poly Cordon .obj models and procedural .png textures,
then convert them to Xbox 360 Big-Endian .m360 / .t360 using convert_mesh.py & convert_tex.py.
"""

from __future__ import annotations

import math
import random
import struct
import subprocess
import sys
from pathlib import Path
from PIL import Image, ImageDraw, ImageFilter

ROOT = Path(__file__).resolve().parent.parent
RAW_DIR = ROOT / "AssetsRaw" / "CordonMeshes"
ENV_TEX_DIR = ROOT / "AssetsRaw" / "Textures" / "Environment"
OUT_ASSETS = ROOT / "Stalker360_Native" / "Data" / "Assets"
CONVERT_MESH = ROOT / "Scripts" / "convert_mesh.py"
CONVERT_TEX = ROOT / "Scripts" / "convert_tex.py"


def v_sub(a, b):
    return (a[0] - b[0], a[1] - b[1], a[2] - b[2])


def v_cross(a, b):
    return (
        a[1] * b[2] - a[2] * b[1],
        a[2] * b[0] - a[0] * b[2],
        a[0] * b[1] - a[1] * b[0],
    )


def v_norm(a):
    l = math.sqrt(a[0] * a[0] + a[1] * a[1] + a[2] * a[2])
    if l < 1e-8:
        return (0.0, 1.0, 0.0)
    return (a[0] / l, a[1] / l, a[2] / l)


def v_dot(a, b):
    return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]


def clamp8(x: float) -> int:
    return max(0, min(255, int(round(x))))


class ObjBuilder:
    """Clean RH CCW outward-facing OBJ builder with explicit normals & UVs."""

    def __init__(self, comment: str = ""):
        self.comment = comment
        self.verts: list[tuple[float, float, float]] = []
        self.uvs: list[tuple[float, float]] = []
        self.norms: list[tuple[float, float, float]] = []
        self.faces: list[list[tuple[int, int, int]]] = []

    def add_quad(self, p0, p1, p2, p3, uv_rect=(0.0, 0.0, 1.0, 1.0), outward_hint=None):
        """Add quad in RH CCW order facing outward_hint (or natural right-hand normal)."""
        n = v_norm(v_cross(v_sub(p1, p0), v_sub(p2, p0)))
        if outward_hint is not None and v_dot(n, outward_hint) < 0.0:
            p1, p3 = p3, p1
            n = (-n[0], -n[1], -n[2])
        u0, v0, u1, v1 = uv_rect
        uvs = [(u0, v0), (u1, v0), (u1, v1), (u0, v1)]
        pts = [p0, p1, p2, p3]
        ni = len(self.norms) + 1
        self.norms.append(n)
        face = []
        for p, uv in zip(pts, uvs):
            vi = len(self.verts) + 1
            ti = len(self.uvs) + 1
            self.verts.append(p)
            self.uvs.append(uv)
            face.append((vi, ti, ni))
        self.faces.append(face)

    def add_quad_uv(self, p0, p1, p2, p3, uv0, uv1, uv2, uv3, n0=None, n1=None, n2=None, n3=None):
        fn = v_norm(v_cross(v_sub(p1, p0), v_sub(p2, p0)))
        ns = [n0 or fn, n1 or fn, n2 or fn, n3 or fn]
        pts = [p0, p1, p2, p3]
        uvs = [uv0, uv1, uv2, uv3]
        face = []
        for p, uv, n in zip(pts, uvs, ns):
            vi = len(self.verts) + 1
            ti = len(self.uvs) + 1
            ni = len(self.norms) + 1
            self.verts.append(p)
            self.uvs.append(uv)
            self.norms.append(v_norm(n))
            face.append((vi, ti, ni))
        self.faces.append(face)

    def add_tri(self, p0, p1, p2, uv0, uv1, uv2, outward_hint=None):
        n = v_norm(v_cross(v_sub(p1, p0), v_sub(p2, p0)))
        if outward_hint is not None and v_dot(n, outward_hint) < 0.0:
            p1, p2 = p2, p1
            uv1, uv2 = uv2, uv1
            n = (-n[0], -n[1], -n[2])
        ni = len(self.norms) + 1
        self.norms.append(n)
        face = []
        for p, uv in zip((p0, p1, p2), (uv0, uv1, uv2)):
            vi = len(self.verts) + 1
            ti = len(self.uvs) + 1
            self.verts.append(p)
            self.uvs.append(uv)
            face.append((vi, ti, ni))
        self.faces.append(face)

    def add_box(self, cx, cy, cz, sx, sy, sz, uv_top, uv_side=None, uv_bottom=None, pitch_x_deg=0.0):
        hx, hy, hz = sx * 0.5, sy * 0.5, sz * 0.5
        if uv_side is None:
            uv_side = uv_top
        if uv_bottom is None:
            uv_bottom = uv_side

        rad = math.radians(pitch_x_deg)
        ca, sa = math.cos(rad), math.sin(rad)

        def xform(x, y, z):
            ry = y * ca - z * sa
            rz = y * sa + z * ca
            return (cx + x, cy + ry, cz + rz)

        def xdir(x, y, z):
            return (x, y * ca - z * sa, y * sa + z * ca)

        # +Z front
        self.add_quad(
            xform(-hx, -hy, hz), xform(hx, -hy, hz), xform(hx, hy, hz), xform(-hx, hy, hz),
            uv_side, xdir(0, 0, 1))
        # -Z back
        self.add_quad(
            xform(hx, -hy, -hz), xform(-hx, -hy, -hz), xform(-hx, hy, -hz), xform(hx, hy, -hz),
            uv_side, xdir(0, 0, -1))
        # +X right
        self.add_quad(
            xform(hx, -hy, hz), xform(hx, -hy, -hz), xform(hx, hy, -hz), xform(hx, hy, hz),
            uv_side, xdir(1, 0, 0))
        # -X left
        self.add_quad(
            xform(-hx, -hy, -hz), xform(-hx, -hy, hz), xform(-hx, hy, hz), xform(-hx, hy, -hz),
            uv_side, xdir(-1, 0, 0))
        # +Y top
        self.add_quad(
            xform(-hx, hy, hz), xform(hx, hy, hz), xform(hx, hy, -hz), xform(-hx, hy, -hz),
            uv_top, xdir(0, 1, 0))
        # -Y bottom
        self.add_quad(
            xform(-hx, -hy, -hz), xform(hx, -hy, -hz), xform(hx, -hy, hz), xform(-hx, -hy, hz),
            uv_bottom, xdir(0, -1, 0))

    def add_cylinder_frustum(
        self, y0, y1, r0, r1, segs, uv_rect, angle_offset=0.0, cap_bottom=True, cap_top=True, smooth=True
    ):
        u0, v0, u1, v1 = uv_rect
        slope = (r0 - r1) / max(1e-5, (y1 - y0))
        for i in range(segs):
            a0 = angle_offset + (2.0 * math.pi * i) / segs
            a1 = angle_offset + (2.0 * math.pi * (i + 1)) / segs
            c0, s0 = math.cos(a0), math.sin(a0)
            c1, s1 = math.cos(a1), math.sin(a1)
            # In RH Y-up: increasing angle clockwise when viewed from +Y if using (cos, sin) ->
            # (cos(a), 0, -sin(a)) increases CCW when viewed from +Y!
            p00 = (r0 * c0, y0, -r0 * s0)
            p10 = (r0 * c1, y0, -r0 * s1)
            p11 = (r1 * c1, y1, -r1 * s1)
            p01 = (r1 * c0, y1, -r1 * s0)

            tu0 = u0 + (u1 - u0) * (i / segs)
            tu1 = u0 + (u1 - u0) * ((i + 1) / segs)
            if smooth:
                n0 = v_norm((c0, slope, -s0))
                n1 = v_norm((c1, slope, -s1))
                self.add_quad_uv(p00, p10, p11, p01, (tu0, v0), (tu1, v0), (tu1, v1), (tu0, v1), n0, n1, n1, n0)
            else:
                am = 0.5 * (a0 + a1)
                self.add_quad_uv(
                    p00, p10, p11, p01, (tu0, v0), (tu1, v0), (tu1, v1), (tu0, v1),
                    v_norm((math.cos(am), slope, -math.sin(am))),
                )

            if cap_bottom and r0 > 1e-4:
                self.add_tri(
                    (0.0, y0, 0.0), p10, p00,
                    (0.5 * (u0 + u1), v0), (tu1, v0 + 0.05 * (v1 - v0)), (tu0, v0 + 0.05 * (v1 - v0)),
                    (0.0, -1.0, 0.0),
                )
            if cap_top and r1 > 1e-4:
                self.add_tri(
                    (0.0, y1, 0.0), p01, p11,
                    (0.5 * (u0 + u1), v1), (tu0, v1 - 0.05 * (v1 - v0)), (tu1, v1 - 0.05 * (v1 - v0)),
                    (0.0, 1.0, 0.0),
                )

    def write(self, path: Path):
        path.parent.mkdir(parents=True, exist_ok=True)
        with path.open("w", encoding="utf-8") as f:
            if self.comment:
                f.write(f"# {self.comment}\n")
            for x, y, z in self.verts:
                f.write(f"v {x:.5f} {y:.5f} {z:.5f}\n")
            for u, v in self.uvs:
                f.write(f"vt {u:.5f} {v:.5f}\n")
            for nx, ny, nz in self.norms:
                f.write(f"vn {nx:.5f} {ny:.5f} {nz:.5f}\n")
            for face in self.faces:
                f.write("f " + " ".join(f"{vi}/{ti}/{ni}" for vi, ti, ni in face) + "\n")


# ---------------------------------------------------------------------------
# Procedural Texture Generators (256x256 PNG)
# ---------------------------------------------------------------------------
def gen_house_texture(out_path: Path):
    rng = random.Random(101)
    img = Image.new("RGB", (256, 256), (96, 92, 84))
    draw = ImageDraw.Draw(img)

    # Top-left (0..127, 0..127): weathered Soviet plaster / pale olive-ochre stucco with dampness
    for y in range(128):
        damp = max(0.0, (y - 84) / 44.0)
        for x in range(128):
            n = rng.randint(-12, 12) + int(6.0 * math.sin(x * 0.14) * math.cos(y * 0.09))
            r = clamp8(152 - damp * 38 + n)
            g = clamp8(146 - damp * 32 + n)
            b = clamp8(126 - damp * 34 + n)
            img.putpixel((x, y), (r, g, b))
    # Subtle horizontal cracks/plaster joints
    for cy in (28, 64, 96):
        draw.line([(0, cy), (127, cy + rng.randint(-2, 2))], fill=(104, 98, 86), width=1)

    # Top-right (128..255, 0..127): corrugated grey-brown Soviet asbestos slate roof
    for y in range(128):
        seam = 0.80 if (y % 42 == 0) else 1.0
        for x in range(128, 256):
            wave = math.sin((x - 128) * (2.0 * math.pi / 10.6))
            moss = 12 if (wave < -0.5 and rng.random() < 0.25) else 0
            n = rng.randint(-8, 8)
            r = clamp8((108 + wave * 20 - moss * 0.5 + n) * seam)
            g = clamp8((108 + wave * 20 + moss * 0.7 + n) * seam)
            b = clamp8((104 + wave * 18 - moss * 0.4 + n) * seam)
            img.putpixel((x, y), (r, g, b))

    # Bottom-left (0..127, 128..255): aged dark timber planks (door / porch / window frames)
    for y in range(128, 256):
        for x in range(128):
            plank = x % 16
            seam = 0.58 if plank in (0, 15) else 1.0
            grain = math.sin(y * 0.25 + (x // 16) * 2.1) * 8.0 + math.sin(x * 0.9) * 5.0
            n = rng.randint(-6, 6)
            r = clamp8((114 + grain + n) * seam)
            g = clamp8((86 + grain * 0.8 + n) * seam)
            b = clamp8((62 + grain * 0.6 + n) * seam)
            img.putpixel((x, y), (r, g, b))

    # Bottom-right left half (128..191, 128..255): dark dusty window glass with wood crossbars
    draw.rectangle([128, 128, 191, 255], fill=(24, 30, 34))
    for y in range(132, 252):
        for x in range(132, 188):
            ref = int(12.0 * max(0.0, 1.0 - abs((x - 148) + (y - 170) * 0.4) / 18.0))
            n = rng.randint(-4, 4)
            img.putpixel((x, y), (clamp8(24 + ref + n), clamp8(32 + ref + n), clamp8(38 + ref + n)))
    draw.rectangle([128, 128, 191, 255], outline=(108, 82, 58), width=5)
    draw.line([(159, 128), (159, 255)], fill=(108, 82, 58), width=4)
    draw.line([(128, 186), (191, 186)], fill=(108, 82, 58), width=4)

    # Bottom-right top-right (192..255, 128..191): weathered red-brown chimney brick
    draw.rectangle([192, 128, 255, 191], fill=(78, 72, 66))
    for row in range(6):
        y0 = 128 + row * 11
        y1 = min(191, y0 + 8)
        off = 8 if (row % 2) else 0
        for bx in range(-8, 64, 18):
            x0 = max(192, 192 + bx + off)
            x1 = min(255, 192 + bx + off + 15)
            if x1 > x0:
                tone = rng.randint(-12, 12)
                draw.rectangle([x0, y0, x1, y1], fill=(clamp8(136 + tone), clamp8(80 + tone // 2), clamp8(62 + tone // 2)))

    # Bottom-right bottom-right (192..255, 192..255): concrete foundation plinth
    for y in range(192, 256):
        damp = (y - 192) / 64.0
        for x in range(192, 256):
            n = rng.randint(-10, 10)
            v = 122 - damp * 26 + n
            img.putpixel((x, y), (clamp8(v), clamp8(v + 3), clamp8(v - 2)))

    out_path.parent.mkdir(parents=True, exist_ok=True)
    img.save(out_path)


def gen_pine_texture(out_path: Path):
    rng = random.Random(202)
    img = Image.new("RGB", (256, 256), (52, 64, 42))

    # Left half (0..127): dark fissured pine bark
    for y in range(256):
        for x in range(128):
            fissure = math.sin(x * 0.42 + math.sin(y * 0.08) * 1.4)
            dark = 0.65 if fissure < -0.55 else 1.0
            n = rng.randint(-8, 8)
            r = clamp8((92 + fissure * 14 + n) * dark)
            g = clamp8((68 + fissure * 10 + n) * dark)
            b = clamp8((48 + fissure * 7 + n) * dark)
            img.putpixel((x, y), (r, g, b))

    # Right half (128..255): muted olive-green pine needles with vertical shadow gradient
    for y in range(256):
        tip_light = 1.0 - (y / 255.0) * 0.34
        for x in range(128, 256):
            tuft = math.sin(x * 0.35 + y * 0.12) * math.cos(y * 0.28 - x * 0.15)
            n = rng.randint(-11, 11)
            r = clamp8((54 + tuft * 12 + n) * tip_light)
            g = clamp8((78 + tuft * 18 + n) * tip_light)
            b = clamp8((44 + tuft * 9 + n) * tip_light)
            img.putpixel((x, y), (r, g, b))

    img = img.filter(ImageFilter.SMOOTH)
    out_path.parent.mkdir(parents=True, exist_ok=True)
    img.save(out_path)


def gen_fbs_concrete_texture(out_path: Path):
    src = ENV_TEX_DIR / "cracked_concrete.png"
    if src.exists():
        img = Image.open(src).convert("RGB").resize((256, 256), Image.Resampling.LANCZOS)
    else:
        rng = random.Random(303)
        img = Image.new("RGB", (256, 256), (138, 140, 134))
        for y in range(256):
            for x in range(256):
                n = rng.randint(-14, 14)
                img.putpixel((x, y), (clamp8(138 + n), clamp8(140 + n), clamp8(134 + n)))

    # Add weathered formwork seams & bottom grime gradient
    draw = ImageDraw.Draw(img)
    for y in range(256):
        mult = 0.72 + 0.28 * (1.0 - y / 255.0)
        for x in range(256):
            r, g, b = img.getpixel((x, y))
            img.putpixel((x, y), (clamp8(r * mult), clamp8(g * mult * 1.01), clamp8(b * mult * 0.96)))
    draw.rectangle([2, 2, 253, 253], outline=(82, 84, 78), width=3)
    draw.line([(0, 128), (255, 128)], fill=(86, 88, 82), width=2)
    out_path.parent.mkdir(parents=True, exist_ok=True)
    img.save(out_path)


# ---------------------------------------------------------------------------
# Low-Poly OBJ Model Generators (RH CCW, ground pivot Y = 0.0)
# ---------------------------------------------------------------------------
def build_cordon_house_obj(out_path: Path):
    ob = ObjBuilder("Soviet Rookie Village House (RH CCW, porch faces +Z -> LH -Z when ry=0)")
    UV_WALL = (0.02, 0.52, 0.48, 0.98)
    UV_ROOF = (0.52, 0.52, 0.98, 0.98)
    UV_WOOD = (0.02, 0.02, 0.48, 0.48)
    UV_WIN = (0.52, 0.02, 0.73, 0.48)
    UV_BRICK = (0.77, 0.27, 0.98, 0.48)
    UV_CONC = (0.77, 0.02, 0.98, 0.23)

    # Concrete plinth & main stucco walls
    ob.add_box(0.0, 0.15, 0.0, 5.76, 0.30, 4.56, UV_CONC, UV_CONC, UV_CONC)
    ob.add_box(0.0, 1.56, 0.0, 5.60, 2.52, 4.40, UV_WALL, UV_WALL, UV_CONC)

    # True triangular gables on +X and -X ends (Y = 2.82..4.06)
    y_eave = 2.82
    y_peak = 4.06
    hz = 2.20
    hx = 2.80
    ob.add_tri((hx, y_eave, hz), (hx, y_eave, -hz), (hx, y_peak, 0.0), (0.04, 0.54), (0.46, 0.54), (0.25, 0.94), (1, 0, 0))
    ob.add_tri((-hx, y_eave, -hz), (-hx, y_eave, hz), (-hx, y_peak, 0.0), (0.04, 0.54), (0.46, 0.54), (0.25, 0.94), (-1, 0, 0))

    # Pitched overhanging slate gable roof (solid slabs meeting at ridge)
    rx_half = 3.16
    rz_eave = 2.60
    dy = y_peak - y_eave  # 1.24
    # Extend roof slope slightly past eave (to z=+-2.60)
    slope_len = math.hypot(rz_eave, dy * (rz_eave / hz))
    slope_deg = math.degrees(math.atan2(dy, hz))
    y_mid = y_peak - 0.5 * (dy * (rz_eave / hz)) + 0.04
    z_mid = 0.5 * rz_eave
    ob.add_box(0.0, y_mid, z_mid, rx_half * 2.0, 0.13, slope_len, UV_ROOF, UV_WOOD, UV_WOOD, pitch_x_deg=slope_deg)
    ob.add_box(0.0, y_mid, -z_mid, rx_half * 2.0, 0.13, slope_len, UV_ROOF, UV_WOOD, UV_WOOD, pitch_x_deg=-slope_deg)
    # Ridge cap beam
    ob.add_box(0.0, y_peak + 0.10, 0.0, rx_half * 2.0 + 0.06, 0.14, 0.28, UV_ROOF, UV_ROOF, UV_WOOD)

    # Brick chimney with concrete cap
    ob.add_box(1.35, 3.92, -0.78, 0.56, 1.38, 0.56, UV_CONC, UV_BRICK, UV_BRICK)
    ob.add_box(1.35, 4.66, -0.78, 0.68, 0.11, 0.68, UV_CONC, UV_CONC, UV_CONC)

    # Front porch on OBJ +Z side (faces street)
    ob.add_box(0.65, 0.10, 2.80, 1.88, 0.20, 1.20, UV_WOOD, UV_CONC, UV_CONC)
    ob.add_box(-0.15, 1.15, 3.24, 0.14, 2.08, 0.14, UV_WOOD, UV_WOOD, UV_WOOD)
    ob.add_box(1.45, 1.15, 3.24, 0.14, 2.08, 0.14, UV_WOOD, UV_WOOD, UV_WOOD)
    ob.add_box(0.65, 2.22, 2.82, 2.10, 0.12, 1.38, UV_ROOF, UV_WOOD, UV_WOOD, pitch_x_deg=11.0)

    # Front wooden door + frame lintel
    ob.add_box(0.65, 1.18, 2.23, 1.06, 2.06, 0.09, UV_WOOD, UV_WOOD, UV_WOOD)
    ob.add_box(0.65, 2.24, 2.26, 1.24, 0.11, 0.12, UV_WOOD, UV_WOOD, UV_WOOD)

    # Recessed framed windows: 1 front (+Z), 1 back (-Z), 1 right (+X), 1 left (-X)
    ob.add_box(-1.35, 1.48, 2.22, 1.10, 0.96, 0.06, UV_WIN, UV_WOOD, UV_WOOD)
    ob.add_box(-1.35, 1.99, 2.25, 1.26, 0.09, 0.10, UV_WOOD, UV_WOOD, UV_WOOD)
    ob.add_box(-1.35, 0.97, 2.25, 1.26, 0.09, 0.10, UV_WOOD, UV_WOOD, UV_WOOD)

    ob.add_box(0.0, 1.48, -2.22, 1.14, 0.96, 0.06, UV_WIN, UV_WOOD, UV_WOOD)
    ob.add_box(0.0, 1.99, -2.25, 1.30, 0.09, 0.10, UV_WOOD, UV_WOOD, UV_WOOD)
    ob.add_box(0.0, 0.97, -2.25, 1.30, 0.09, 0.10, UV_WOOD, UV_WOOD, UV_WOOD)

    ob.add_box(2.82, 1.48, 0.0, 0.06, 0.96, 1.22, UV_WIN, UV_WOOD, UV_WOOD)
    ob.add_box(2.85, 1.99, 0.0, 0.10, 0.09, 1.38, UV_WOOD, UV_WOOD, UV_WOOD)
    ob.add_box(2.85, 0.97, 0.0, 0.10, 0.09, 1.38, UV_WOOD, UV_WOOD, UV_WOOD)

    ob.add_box(-2.82, 1.48, 0.0, 0.06, 0.96, 1.22, UV_WIN, UV_WOOD, UV_WOOD)
    ob.add_box(-2.85, 1.99, 0.0, 0.10, 0.09, 1.38, UV_WOOD, UV_WOOD, UV_WOOD)
    ob.add_box(-2.85, 0.97, 0.0, 0.10, 0.09, 1.38, UV_WOOD, UV_WOOD, UV_WOOD)

    ob.write(out_path)


def build_cordon_tree_obj(out_path: Path):
    ob = ObjBuilder("Low-poly Cordon Pine/Spruce (RH CCW, ground pivot Y=0)")
    UV_BARK = (0.02, 0.02, 0.48, 0.98)
    UV_PINE = (0.52, 0.02, 0.98, 0.98)

    # Tapered trunk with root flare
    ob.add_cylinder_frustum(0.00, 0.55, 0.34, 0.24, 8, UV_BARK, 0.0, True, False, True)
    ob.add_cylinder_frustum(0.55, 3.65, 0.24, 0.11, 8, UV_BARK, 0.0, False, True, True)

    # 3 staggered conical pine foliage tiers with closed undersides
    ob.add_cylinder_frustum(1.65, 3.45, 1.85, 0.18, 8, UV_PINE, 0.0, True, True, False)
    ob.add_cylinder_frustum(2.85, 4.65, 1.42, 0.14, 8, UV_PINE, math.pi / 8.0, True, True, False)
    ob.add_cylinder_frustum(4.05, 5.85, 0.96, 0.03, 8, UV_PINE, 0.0, True, False, False)

    ob.write(out_path)


def build_cordon_block_obj(out_path: Path):
    ob = ObjBuilder("Soviet FBS Concrete Block with Chamfers & Rebar Lugs (2.80 x 1.10 x 0.78)")
    UV_ALL = (0.02, 0.02, 0.98, 0.98)
    UV_RIM = (0.05, 0.05, 0.95, 0.25)

    hx, hy, hz = 1.40, 1.10, 0.39
    ch = 0.09
    bx, bz = hx - ch, hz - ch

    # Bottom flat slab (0..0.98) + chamfered top cap (0.98..1.10)
    rings = [
        (-bx, 0.00, bz), (bx, 0.00, bz), (bx, 0.00, -bz), (-bx, 0.00, -bz),
    ]
    # 8-vertex chamfered octagon profile in XZ for beveled vertical corners
    oct_bot = [
        (-bx, 0.0, hz), (bx, 0.0, hz),
        (hx, 0.0, bz), (hx, 0.0, -bz),
        (bx, 0.0, -hz), (-bx, 0.0, -hz),
        (-hx, 0.0, -bz), (-hx, 0.0, bz),
    ]
    y_mid = hy - ch
    oct_mid = [(x, y_mid, z) for (x, _, z) in oct_bot]
    sc = 0.93
    oct_top = [(x * sc, hy, z * sc) for (x, _, z) in oct_bot]

    n_pts = len(oct_bot)
    for i in range(n_pts):
        j = (i + 1) % n_pts
        p0, p1 = oct_bot[i], oct_bot[j]
        p2, p3 = oct_mid[j], oct_mid[i]
        out = v_norm((p0[0] + p1[0], 0.0, p0[2] + p1[2]))
        ob.add_quad(p0, p1, p2, p3, (0.04, 0.04, 0.96, 0.88), out)

        q0, q1 = oct_mid[i], oct_mid[j]
        q2, q3 = oct_top[j], oct_top[i]
        q_out = v_norm((q0[0] + q1[0], 0.7, q0[2] + q1[2]))
        ob.add_quad(q0, q1, q2, q3, (0.04, 0.84, 0.96, 0.98), q_out)

    # Top & bottom caps (fan around center)
    c_top = (0.0, hy, 0.0)
    c_bot = (0.0, 0.0, 0.0)
    for i in range(n_pts):
        j = (i + 1) % n_pts
        ob.add_tri(c_top, oct_top[i], oct_top[j], (0.5, 0.5), (0.08, 0.08), (0.92, 0.08), (0, 1, 0))
        ob.add_tri(c_bot, oct_bot[j], oct_bot[i], (0.5, 0.5), (0.08, 0.08), (0.92, 0.08), (0, -1, 0))

    # Top rebar lifting lugs (2 low-poly loops)
    for lx in (-0.85, 0.85):
        ob.add_box(lx, hy + 0.045, -0.055, 0.04, 0.09, 0.04, UV_RIM, UV_RIM, UV_RIM)
        ob.add_box(lx, hy + 0.045,  0.055, 0.04, 0.09, 0.04, UV_RIM, UV_RIM, UV_RIM)
        ob.add_box(lx, hy + 0.095,  0.000, 0.04, 0.035, 0.15, UV_RIM, UV_RIM, UV_RIM)

    ob.write(out_path)


def build_cordon_barrel_obj(out_path: Path):
    ob = ObjBuilder("Soviet 200L Steel Barrel with Stiffening Ribs (r=0.37, h=1.16)")
    segs = 16
    # Bottom rolled rim -> lower body -> rib 1 -> mid body -> rib 2 -> upper body -> top rim
    profile = [
        (0.00, 0.355),
        (0.04, 0.378),
        (0.07, 0.355),
        (0.35, 0.355),
        (0.38, 0.382),
        (0.41, 0.355),
        (0.75, 0.355),
        (0.78, 0.382),
        (0.81, 0.355),
        (1.09, 0.355),
        (1.12, 0.378),
        (1.16, 0.350),
    ]
    for k in range(len(profile) - 1):
        y0, r0 = profile[k]
        y1, r1 = profile[k + 1]
        v0 = y0 / 1.16
        v1 = y1 / 1.16
        ob.add_cylinder_frustum(
            y0, y1, r0, r1, segs, (0.0, v0, 1.0, v1),
            cap_bottom=(k == 0),
            cap_top=(k == len(profile) - 2),
            smooth=True,
        )
    # Filler bung cap on top lid
    ob.add_cylinder_frustum(1.155, 1.195, 0.055, 0.052, 8, (0.4, 0.4, 0.6, 0.6), cap_bottom=False, cap_top=True, smooth=False)
    ob.write(out_path)


def build_cordon_crate_obj(out_path: Path):
    ob = ObjBuilder("Soviet Military Wooden Crate with Edge Framing (1.12 x 0.62 x 0.74)")
    UV_BODY = (0.04, 0.08, 0.96, 0.92)
    UV_TRIM = (0.02, 0.02, 0.98, 0.16)

    # Bottom skids
    ob.add_box(-0.46, 0.03, 0.0, 0.12, 0.06, 0.70, UV_TRIM, UV_TRIM, UV_TRIM)
    ob.add_box( 0.46, 0.03, 0.0, 0.12, 0.06, 0.70, UV_TRIM, UV_TRIM, UV_TRIM)
    # Main recessed plank box (0.04..0.55)
    ob.add_box(0.0, 0.295, 0.0, 1.02, 0.51, 0.64, UV_BODY, UV_BODY, UV_BODY)
    # Overhanging lid (0.55..0.62 -> exact total height 0.62m!)
    ob.add_box(0.0, 0.585, 0.0, 1.12, 0.07, 0.74, UV_BODY, UV_TRIM, UV_TRIM)

    # 4 vertical corner trim posts
    for sx in (-0.50, 0.50):
        for sz in (-0.31, 0.31):
            ob.add_box(sx, 0.30, sz, 0.09, 0.52, 0.09, UV_TRIM, UV_TRIM, UV_TRIM)
    # Horizontal top/bottom side edge bands
    for fy in (0.08, 0.52):
        ob.add_box(0.0, fy,  0.335, 1.08, 0.06, 0.04, UV_TRIM, UV_TRIM, UV_TRIM)
        ob.add_box(0.0, fy, -0.335, 1.08, 0.06, 0.04, UV_TRIM, UV_TRIM, UV_TRIM)
    # Front clasp latches
    for lx in (-0.28, 0.28):
        ob.add_box(lx, 0.535, 0.375, 0.06, 0.11, 0.03, UV_TRIM, UV_TRIM, UV_TRIM)

    ob.write(out_path)


def run_tool(cmd: list[str]):
    res = subprocess.run(cmd, check=False, capture_output=True, text=True)
    if res.stdout:
        print(res.stdout.strip())
    if res.returncode != 0:
        if res.stderr:
            print(res.stderr.strip(), file=sys.stderr)
        raise RuntimeError(f"Command failed ({res.returncode}): {' '.join(cmd)}")


def validate_m360(path: Path):
    blob = path.read_bytes()
    magic, ver, vc, ic, minx, miny, minz, maxx, maxy, maxz, mat, res = struct.unpack(">IIII3f3fII", blob[:48])
    assert magic == 0x4D333630 and ver == 1, f"Bad header in {path}"
    assert ic % 3 == 0 and vc > 0, f"Bad counts in {path}"
    expected_sz = 48 + vc * 32 + ic * 2
    assert len(blob) == expected_sz, f"Size mismatch in {path}: {len(blob)} != {expected_sz}"
    for val in (minx, miny, minz, maxx, maxy, maxz):
        assert math.isfinite(val), f"Non-finite bound in {path}"
    idxs = struct.unpack(f">{ic}H", blob[48 + vc * 32:])
    max_idx = max(idxs)
    assert max_idx < vc, f"Index out of range in {path}: {max_idx} >= {vc}"
    print(
        f"[M360 OK] {path.name}: {len(blob)} B | verts={vc} tris={ic // 3} "
        f"bounds=[{minx:.2f}..{maxx:.2f}, {miny:.2f}..{maxy:.2f}, {minz:.2f}..{maxz:.2f}] maxIdx={max_idx}/{vc-1}"
    )


def main() -> int:
    RAW_DIR.mkdir(parents=True, exist_ok=True)
    OUT_ASSETS.mkdir(parents=True, exist_ok=True)

    # 1. Procedural textures -> .t360 (DXT1, 256x256, full mips + color verification)
    tex_jobs = [
        ("house_village", gen_house_texture),
        ("pine_tree", gen_pine_texture),
        ("concrete_fbs", gen_fbs_concrete_texture),
    ]
    for name, fn in tex_jobs:
        png = RAW_DIR / f"{name}.png"
        t360 = OUT_ASSETS / f"{name}.t360"
        fn(png)
        run_tool([sys.executable, str(CONVERT_TEX), str(png), str(t360), "--format", "dxt1", "--max-size", "256"])

    # 2. Low-poly .obj models -> .m360 (Big-Endian PowerPC)
    mesh_jobs = [
        ("cordon_house", "wood", build_cordon_house_obj),
        ("cordon_tree", "wood", build_cordon_tree_obj),
        ("cordon_block", "concrete", build_cordon_block_obj),
        ("cordon_barrel", "metal", build_cordon_barrel_obj),
        ("cordon_crate", "wood", build_cordon_crate_obj),
    ]
    for name, mat, fn in mesh_jobs:
        obj = RAW_DIR / f"{name}.obj"
        m360 = OUT_ASSETS / f"{name}.m360"
        fn(obj)
        run_tool([sys.executable, str(CONVERT_MESH), str(obj), str(m360), "--material", mat])
        validate_m360(m360)

    print("[DONE] Generated all 3 .t360 textures and 5 .m360 models.")
    return 0


if __name__ == "__main__":
    sys.exit(main())
