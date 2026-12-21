#!/usr/bin/env python3
"""
gen_hd_textures.py — Generate detailed 512x512 S.T.A.L.K.E.R.-style textures
and convert them to Xbox 360 Big-Endian DXT1 .t360 (10 mips) via convert_tex.py.
"""

from __future__ import annotations

import math
import random
import subprocess
import sys
from pathlib import Path
from PIL import Image, ImageDraw, ImageFilter

ROOT = Path(__file__).resolve().parent.parent
HD_RAW = ROOT / "AssetsRaw" / "HDTextures"
ENV_DIR = ROOT / "AssetsRaw" / "Textures" / "Environment"
OUT_ASSETS = ROOT / "Stalker360_Native" / "Data" / "Assets"
CONVERT_TEX = ROOT / "Scripts" / "convert_tex.py"


def c8(v: float) -> int:
    if v < 0:
        return 0
    if v > 255:
        return 255
    return int(v)


def hash_noise(x: int, y: int, seed: int) -> float:
    n = (x * 374761393 + y * 668265263 + seed * 1442695041) & 0xFFFFFFFF
    n = ((n ^ (n >> 13)) * 1274126177) & 0xFFFFFFFF
    n = n ^ (n >> 16)
    return (n & 0xFFFF) / 32767.5 - 1.0


def value_fbm(x: float, y: float, seed: int, octaves: int = 3) -> float:
    amp = 0.55
    freq = 1.0
    total = 0.0
    norm = 0.0
    for o in range(octaves):
        fx = x * freq
        fy = y * freq
        ix = int(math.floor(fx))
        iy = int(math.floor(fy))
        tx = fx - ix
        ty = fy - iy
        ux = tx * tx * (3.0 - 2.0 * tx)
        uy = ty * ty * (3.0 - 2.0 * ty)
        a = hash_noise(ix, iy, seed + o * 17)
        b = hash_noise(ix + 1, iy, seed + o * 17)
        c = hash_noise(ix, iy + 1, seed + o * 17)
        d = hash_noise(ix + 1, iy + 1, seed + o * 17)
        ab = a + (b - a) * ux
        cd = c + (d - c) * ux
        total += (ab + (cd - ab) * uy) * amp
        norm += amp
        amp *= 0.5
        freq *= 2.03
    return total / norm


def gen_house_village_hd(out_path: Path):
    """512x512 4-quadrant house atlas matching cordon_house.m360 UVs."""
    W = H = 512
    buf = bytearray(W * H * 3)
    rng = random.Random(401)

    for y in range(H):
        row = y * W * 3
        for x in range(W):
            idx = row + x * 3
            if x < 256 and y < 256:
                # Top-left: peeling weathered Soviet whitewash/plaster over damp wall
                damp = max(0.0, (y - 145) / 111.0)
                patch = value_fbm(x * 0.025, y * 0.025, 11, 3)
                micro = hash_noise(x, y, 19) * 8.0
                streak = max(0.0, value_fbm(x * 0.09, y * 0.012, 23, 2))
                if patch < -0.24 and y > 130:
                    # Exposed weathered brick patch under peeled plaster
                    by = y % 12
                    bx = (x + (8 if (y // 12) % 2 else 0)) % 24
                    if by == 0 or bx == 0:
                        r, g, b = 78 + micro, 72 + micro, 66 + micro
                    else:
                        r, g, b = 122 + micro, 74 + micro * 0.6, 58 + micro * 0.5
                else:
                    grime = damp * 46.0 + streak * 24.0 + patch * 14.0
                    r = 166 - grime + micro
                    g = 160 - grime * 0.96 + micro
                    b = 148 - grime * 1.04 + micro
            elif x >= 256 and y < 256:
                # Top-right: corrugated Soviet asbestos slate roof with overlapping sheets & moss
                lx = x - 256
                wave = math.sin(lx * (2.0 * math.pi / 16.0))
                ridge_ao = 0.72 + 0.28 * (wave * 0.5 + 0.5)
                sheet_seam = 0.62 if (y % 64 in (0, 1)) else (1.08 if (y % 64 == 2) else 1.0)
                moss = max(0.0, value_fbm(lx * 0.055, y * 0.045, 31, 3) - 0.18)
                micro = hash_noise(x, y, 37) * 9.0
                r = (114 * ridge_ao - moss * 28.0 + micro) * sheet_seam
                g = (113 * ridge_ao + moss * 14.0 + micro) * sheet_seam
                b = (108 * ridge_ao - moss * 30.0 + micro) * sheet_seam
            elif x < 256 and y >= 256:
                # Bottom-left: aged weathered timber planks with knots, grain & seams
                ly = y - 256
                pw = x % 32
                pid = x // 32
                seam = 0.45 if pw in (0, 31) else (0.76 if pw in (1, 30) else 1.0)
                tone = hash_noise(pid, 7, 41) * 14.0
                grain = math.sin(ly * 0.14 + pid * 3.1 + value_fbm(x * 0.04, ly * 0.02, 43, 2) * 3.2) * 10.0
                fine = math.sin(x * 1.1 + grain * 0.2) * 4.5
                micro = hash_noise(x, y, 47) * 6.0
                r = (104 + tone + grain + fine + micro) * seam
                g = (78 + tone * 0.78 + grain * 0.76 + fine * 0.7 + micro) * seam
                b = (56 + tone * 0.58 + grain * 0.58 + fine * 0.5 + micro) * seam
            else:
                # Bottom-right: subdivided into window (256..383), brick (384..511, 256..383), concrete plinth (384..511, 384..511)
                lx = x - 256
                ly = y - 256
                micro = hash_noise(x, y, 53) * 7.0
                if lx < 128:
                    # Dusty dark window glass
                    ref = max(0.0, 1.0 - abs((lx - 42) + (ly - 90) * 0.42) / 36.0) * 20.0
                    dust = max(0.0, (ly - 180) / 76.0) * 14.0
                    r = 22 + ref * 0.7 + dust + micro * 0.5
                    g = 28 + ref * 0.9 + dust + micro * 0.5
                    b = 34 + ref * 1.1 + dust * 0.8 + micro * 0.5
                elif ly < 128:
                    # Weathered red-brown chimney brick
                    row_i = ly // 16
                    ry = ly % 16
                    rx = (lx - 128 + (16 if row_i % 2 else 0)) % 32
                    if ry in (0, 1) or rx in (0, 1):
                        r, g, b = 74 + micro, 68 + micro, 62 + micro
                    else:
                        bt = hash_noise(rx // 32 + row_i * 7, row_i, 59) * 18.0
                        r = 128 + bt + micro
                        g = 76 + bt * 0.55 + micro * 0.7
                        b = 58 + bt * 0.45 + micro * 0.6
                else:
                    # Concrete plinth with dampness gradient
                    damp = (ly - 128) / 128.0
                    fb = value_fbm(lx * 0.05, ly * 0.05, 61, 3) * 18.0
                    r = 122 - damp * 32.0 + fb + micro
                    g = 123 - damp * 29.0 + fb + micro
                    b = 116 - damp * 34.0 + fb + micro
            buf[idx] = c8(r)
            buf[idx + 1] = c8(g)
            buf[idx + 2] = c8(b)

    img = Image.frombytes("RGB", (W, H), bytes(buf))
    draw = ImageDraw.Draw(img)
    # Plaster cracks
    draw.line([(42, 34), (66, 98), (58, 148), (82, 194)], fill=(86, 80, 72), width=2)
    draw.line([(168, 22), (186, 76), (176, 128)], fill=(90, 84, 76), width=1)
    # Window wood frame & mullions
    draw.rectangle([256, 256, 383, 511], outline=(98, 72, 48), width=10)
    draw.line([(320, 256), (320, 511)], fill=(98, 72, 48), width=8)
    draw.line([(256, 372), (383, 372)], fill=(98, 72, 48), width=8)
    # Plank nail heads
    for px in range(16, 256, 32):
        for py in (274, 386, 492):
            draw.ellipse([px - 2, py - 2, px + 2, py + 2], fill=(42, 34, 28))
    # Subtle slate rivets
    for sy in range(58, 256, 64):
        for sx in range(264, 512, 32):
            draw.ellipse([sx - 1, sy - 1, sx + 1, sy + 1], fill=(64, 62, 58))
    out_path.parent.mkdir(parents=True, exist_ok=True)
    img.save(out_path)


def gen_pine_tree_hd(out_path: Path):
    """512x512 pine bark (left half) + muted autumn olive needles (right half)."""
    W = H = 512
    buf = bytearray(W * H * 3)
    for y in range(H):
        row = y * W * 3
        tip_light = 1.04 - (y / 511.0) * 0.40
        for x in range(W):
            idx = row + x * 3
            micro = hash_noise(x, y, 71) * 9.0
            if x < 256:
                # Deeply fissured scaly dark pine bark
                warp = value_fbm(x * 0.03, y * 0.015, 73, 2) * 3.0
                fiss = math.sin(x * 0.28 + warp)
                plate = value_fbm(x * 0.08, y * 0.035, 79, 3)
                dark = 0.56 if (fiss < -0.52 or (plate < -0.35 and (y % 28 < 3))) else 1.0
                r = (92 + fiss * 14.0 + plate * 12.0 + micro) * dark
                g = (66 + fiss * 10.0 + plate * 8.0 + micro * 0.8) * dark
                b = (46 + fiss * 7.0 + plate * 5.0 + micro * 0.6) * dark
            else:
                # Layered olive-pine needle clusters with deep interior shadow
                lx = x - 256
                tuft = value_fbm(lx * 0.075, y * 0.075, 83, 3)
                needle = math.sin(lx * 0.65 + y * 0.42 + tuft * 3.5) * 0.5 + math.cos(y * 0.58 - lx * 0.28) * 0.5
                shadow = 0.70 + 0.30 * (tuft * 0.5 + 0.5)
                r = (56 + needle * 14.0 + micro * 0.8) * tip_light * shadow
                g = (76 + needle * 19.0 + micro) * tip_light * shadow
                b = (40 + needle * 8.0 + micro * 0.6) * tip_light * shadow
            buf[idx] = c8(r)
            buf[idx + 1] = c8(g)
            buf[idx + 2] = c8(b)

    img = Image.frombytes("RGB", (W, H), bytes(buf))
    out_path.parent.mkdir(parents=True, exist_ok=True)
    img.save(out_path)


def gen_concrete_fbs_hd(out_path: Path):
    """512x512 weathered cracked FBS concrete with formwork seams, aggregate & rust drips."""
    src = ENV_DIR / "cracked_concrete.png"
    if src.exists():
        img = Image.open(src).convert("RGB").resize((512, 512), Image.Resampling.LANCZOS)
    else:
        img = Image.new("RGB", (512, 512), (128, 130, 122))

    raw = bytearray(img.tobytes())
    W = H = 512
    for y in range(H):
        damp = 0.68 + 0.32 * (1.0 - y / 511.0)
        row = y * W * 3
        for x in range(W):
            idx = row + x * 3
            micro = hash_noise(x, y, 89) * 8.0
            drip = max(0.0, value_fbm(x * 0.08, y * 0.015, 97, 2) - 0.30) * max(0.0, 1.0 - y / 220.0)
            r = raw[idx] * damp + micro + drip * 45.0
            g = raw[idx + 1] * damp * 1.01 + micro + drip * 12.0
            b = raw[idx + 2] * damp * 0.94 + micro - drip * 16.0
            raw[idx] = c8(r)
            raw[idx + 1] = c8(g)
            raw[idx + 2] = c8(b)

    img = Image.frombytes("RGB", (W, H), bytes(raw))
    draw = ImageDraw.Draw(img)
    draw.rectangle([3, 3, 508, 508], outline=(68, 70, 64), width=6)
    draw.line([(0, 256), (511, 256)], fill=(74, 76, 70), width=4)
    draw.line([(128, 0), (144, 96), (132, 168)], fill=(62, 62, 56), width=2)
    draw.line([(390, 256), (376, 355), (392, 440)], fill=(60, 60, 54), width=2)
    out_path.parent.mkdir(parents=True, exist_ok=True)
    img.save(out_path)


def gen_barrel_rust_hd(out_path: Path):
    """512x512 dark Soviet olive-slate steel drum with chipped paint, layered rust & oil drips."""
    W = H = 512
    buf = bytearray(W * H * 3)
    for y in range(H):
        # Wear near rolled rims and central stiffening ribs
        rib_wear = 0.0
        for ry in (14, 168, 344, 498):
            d = abs(y - ry)
            if d < 18:
                rib_wear = max(rib_wear, 1.0 - d / 18.0)
        row = y * W * 3
        for x in range(W):
            idx = row + x * 3
            fb = value_fbm(x * 0.025, y * 0.025, 103, 4)
            rust_mask = max(0.0, min(1.0, (fb + 0.14 + rib_wear * 0.35) * 2.1))
            drip = max(0.0, value_fbm(x * 0.12, y * 0.014, 107, 2) - 0.25)
            micro = hash_noise(x, y, 109) * 8.0
            # Base weathered Soviet olive-grey painted steel
            pr = 74 + micro + rib_wear * 18.0
            pg = 84 + micro + rib_wear * 18.0
            pb = 78 + micro + rib_wear * 16.0
            # Deep layered orange-brown oxide rust
            rr = 118 + fb * 24.0 + micro
            rg = 58 + fb * 12.0 + micro * 0.6
            rb = 32 + fb * 8.0 + micro * 0.4
            oil = 1.0 - drip * 0.38
            r = (pr + (rr - pr) * rust_mask) * oil
            g = (pg + (rg - pg) * rust_mask) * oil
            b = (pb + (rb - pb) * rust_mask) * oil
            buf[idx] = c8(r)
            buf[idx + 1] = c8(g)
            buf[idx + 2] = c8(b)

    img = Image.frombytes("RGB", (W, H), bytes(buf))
    draw = ImageDraw.Draw(img)
    # Darkened seam shadows along stiffening ribs
    for ry in (160, 176, 336, 352):
        draw.line([(0, ry), (511, ry)], fill=(34, 24, 20), width=2)
    # Subtle faded red warning stripe band
    for y in range(226, 266):
        for x in range(W):
            if hash_noise(x, y, 113) < 0.45:
                r, g, b = img.getpixel((x, y))
                img.putpixel((x, y), (c8(r * 0.65 + 62), c8(g * 0.62 + 16), c8(b * 0.62 + 14)))
    out_path.parent.mkdir(parents=True, exist_ok=True)
    img.save(out_path)


def gen_crate_wood_hd(out_path: Path):
    """512x512 Soviet military wooden supply crate with plank grain, iron straps & stencil."""
    W = H = 512
    buf = bytearray(W * H * 3)
    for y in range(H):
        plank_id = y // 85
        py = y % 85
        seam = 0.40 if py in (0, 84) else (0.72 if py in (1, 83) else 1.0)
        tone = hash_noise(3, plank_id, 127) * 14.0
        row = y * W * 3
        for x in range(W):
            idx = row + x * 3
            fb = value_fbm(x * 0.015, y * 0.07, 131, 3)
            grain = math.sin(y * 0.35 + fb * 5.0) * 11.0
            dirt = max(0.0, value_fbm(x * 0.025, y * 0.025, 137, 2)) * 22.0
            micro = hash_noise(x, y, 139) * 7.0
            r = (118 + tone + grain - dirt + micro) * seam
            g = (98 + tone * 0.85 + grain * 0.82 - dirt * 0.9 + micro) * seam
            b = (68 + tone * 0.65 + grain * 0.62 - dirt * 0.8 + micro) * seam
            buf[idx] = c8(r)
            buf[idx + 1] = c8(g)
            buf[idx + 2] = c8(b)

    img = Image.frombytes("RGB", (W, H), bytes(buf))
    draw = ImageDraw.Draw(img)
    # Dark iron corner straps & perimeter rim
    draw.rectangle([0, 0, 511, 511], outline=(56, 54, 48), width=22)
    draw.rectangle([22, 22, 489, 489], outline=(82, 74, 62), width=3)
    # Corner rivets
    for rx in (12, 499):
        for ry in (12, 128, 256, 384, 499):
            draw.ellipse([rx - 4, ry - 4, rx + 4, ry + 4], fill=(104, 98, 88), outline=(28, 26, 24))
    for rx in (128, 256, 384):
        for ry in (12, 499):
            draw.ellipse([rx - 4, ry - 4, rx + 4, ry + 4], fill=(104, 98, 88), outline=(28, 26, 24))
    # Subtle faded dark stencil bar
    draw.rectangle([168, 218, 344, 242], outline=(52, 48, 38), width=3)
    draw.line([(186, 230), (326, 230)], fill=(52, 48, 38), width=5)
    draw.rectangle([196, 268, 316, 290], outline=(52, 48, 38), width=2)
    out_path.parent.mkdir(parents=True, exist_ok=True)
    img.save(out_path)


def run_convert_tex(png_path: Path, t360_path: Path):
    res = subprocess.run(
        [sys.executable, str(CONVERT_TEX), str(png_path), str(t360_path), "--format", "dxt1", "--max-size", "512"],
        check=False,
        capture_output=True,
        text=True,
    )
    if res.stdout:
        print(res.stdout.strip())
    if res.returncode != 0:
        if res.stderr:
            print(res.stderr.strip(), file=sys.stderr)
        raise RuntimeError(f"convert_tex failed ({res.returncode}) for {png_path.name}")


def main() -> int:
    HD_RAW.mkdir(parents=True, exist_ok=True)
    OUT_ASSETS.mkdir(parents=True, exist_ok=True)

    jobs = [
        ("house_village", gen_house_village_hd),
        ("pine_tree", gen_pine_tree_hd),
        ("concrete_fbs", gen_concrete_fbs_hd),
        ("barrel_rust", gen_barrel_rust_hd),
        ("crate_wood", gen_crate_wood_hd),
    ]
    for name, fn in jobs:
        png = HD_RAW / f"{name}_512.png"
        t360 = OUT_ASSETS / f"{name}.t360"
        fn(png)
        run_convert_tex(png, t360)

    print("[DONE] Upgraded all 5 world .t360 textures to 512x512 DXT1 (10 mips).")
    return 0


if __name__ == "__main__":
    sys.exit(main())
