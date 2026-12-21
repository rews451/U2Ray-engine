#!/usr/bin/env python3
"""
Procedural seamless tileable texture & normal-map generator for StalkerRemake (Cordon).

Uses Pillow's C-accelerated filters and multi-octave periodic bicubic noise pyramids
(zero extra dependencies beyond Pillow) to generate 512x512 Albedo + tangent-space
Normal Map pairs into /AssetsRaw/Textures/Environment:
  - cracked_concrete (+ _n): weathered Soviet concrete with cracks, moss, and water streaks
  - rusty_metal      (+ _n): corroded corrugated roofing iron with peeling paint
  - zone_ground      (+ _n): damp mud with dead grass and scattered gravel
  - weathered_wood   (+ _n): aged horizontal planks with grain and nail heads
  - brick_wall       (+ _n): decayed Soviet brickwork with mortar joints and grime
"""

from __future__ import annotations

import math
import random
import sys
import time
from pathlib import Path
from typing import Tuple

try:
    from PIL import Image, ImageChops, ImageDraw, ImageEnhance, ImageFilter, ImageOps
except ImportError:
    print("[ERROR] Pillow is required. Install via: pip install Pillow")
    sys.exit(1)

PROJECT_ROOT = Path(__file__).resolve().parent.parent
OUT_DIR = PROJECT_ROOT / "AssetsRaw" / "Textures" / "Environment"
TEX_SIZE = 512


def tileable_noise_octave(grid_size: int, out_size: int, seed: int) -> Image.Image:
    """
    Generate a 100% seamless tileable smooth noise octave using 3x3 periodic wrapping
    and Pillow's C-level BICUBIC interpolation (fast and memory-friendly).
    """
    rng = random.Random(seed)
    raw = bytes(rng.randint(0, 255) for _ in range(grid_size * grid_size))
    base = Image.frombytes("L", (grid_size, grid_size), raw)

    # Tile 3x3 so bicubic filtering wraps seamlessly across all borders
    tiled = Image.new("L", (grid_size * 3, grid_size * 3))
    for gy in range(3):
        for gx in range(3):
            tiled.paste(base, (gx * grid_size, gy * grid_size))

    scaled = tiled.resize((out_size * 3, out_size * 3), Image.Resampling.BICUBIC)
    return scaled.crop((out_size, out_size, out_size * 2, out_size * 2))


def tileable_fbm(size: int, seed: int, octaves: Tuple[Tuple[int, float], ...]) -> Image.Image:
    """Combine multiple seamless noise octaves into an fBm height/variation map."""
    acc = [0.0] * (size * size)
    total_w = 0.0
    for idx, (grid, weight) in enumerate(octaves):
        layer = tileable_noise_octave(grid, size, seed + idx * 97)
        data = layer.tobytes()
        for i in range(len(acc)):
            acc[i] += data[i] * weight
        total_w += weight

    inv = 1.0 / max(total_w, 1e-6)
    out_bytes = bytes(max(0, min(255, int(v * inv))) for v in acc)
    return Image.frombytes("L", (size, size), out_bytes)


def tileable_streak_noise(size: int, seed: int, horiz_grid: int, vert_grid: int) -> Image.Image:
    """Anisotropic seamless noise for wood grain, vertical water streaks, or metal ribs."""
    rng = random.Random(seed)
    raw = bytes(rng.randint(0, 255) for _ in range(horiz_grid * vert_grid))
    base = Image.frombytes("L", (horiz_grid, vert_grid), raw)
    tiled = Image.new("L", (horiz_grid * 3, vert_grid * 3))
    for gy in range(3):
        for gx in range(3):
            tiled.paste(base, (gx * horiz_grid, gy * vert_grid))
    scaled = tiled.resize((size * 3, size * 3), Image.Resampling.BICUBIC)
    return scaled.crop((size, size, size * 2, size * 2))


def colorize_from_map(
    height_map: Image.Image,
    dark_rgb: Tuple[int, int, int],
    mid_rgb: Tuple[int, int, int],
    light_rgb: Tuple[int, int, int],
) -> Image.Image:
    """Map an 8-bit grayscale image through a 3-stop RGB gradient."""
    return ImageOps.colorize(height_map, black=dark_rgb, mid=mid_rgb, white=light_rgb).convert("RGB")


def height_to_normal_map(height_img: Image.Image, strength: float = 2.4) -> Image.Image:
    """
    Convert a seamless grayscale height map to a tangent-space RGB normal map
    using 3x3 wrap-padded Sobel gradients (fast C-level ImageFilter.Kernel).
    """
    w, h = height_img.size
    # Pad by 2px with wrapped borders so Sobel edges remain 100% seamless
    pad = 2
    padded = Image.new("L", (w + pad * 2, h + pad * 2))
    padded.paste(height_img, (pad, pad))
    # Wrap edges
    padded.paste(height_img.crop((0, h - pad, w, h)), (pad, 0))
    padded.paste(height_img.crop((0, 0, w, pad)), (pad, h + pad))
    padded.paste(height_img.crop((w - pad, 0, w, h)), (0, pad))
    padded.paste(height_img.crop((0, 0, pad, h)), (w + pad, pad))

    scale = max(0.2, 8.0 / max(strength, 0.1))
    sobel_x = ImageFilter.Kernel((3, 3), (-1, 0, 1, -2, 0, 2, -1, 0, 1), scale=scale, offset=128)
    sobel_y = ImageFilter.Kernel((3, 3), (-1, -2, -1, 0, 0, 0, 1, 2, 1), scale=scale, offset=128)

    gx = padded.filter(sobel_x).crop((pad, pad, pad + w, pad + h))
    gy = padded.filter(sobel_y).crop((pad, pad, pad + w, pad + h))

    # Compute crisp Z channel so normal vectors stay normalized around ~235..255
    gx_b = gx.tobytes()
    gy_b = gy.tobytes()
    gz_list = bytearray(w * h)
    for i in range(w * h):
        nx = (gx_b[i] - 128) / 128.0
        ny = (gy_b[i] - 128) / 128.0
        nz_sq = max(0.05, 1.0 - nx * nx - ny * ny)
        gz_list[i] = max(128, min(255, int((math.sqrt(nz_sq) * 0.5 + 0.5) * 255.0)))

    gz = Image.frombytes("L", (w, h), bytes(gz_list))
    return Image.merge("RGB", (gx, gy, gz))


def generate_cracked_concrete(size: int) -> Tuple[Image.Image, Image.Image]:
    """Weathered Soviet concrete panels with cracks, damp water streaks, and moss."""
    base_h = tileable_fbm(size, 1001, ((6, 0.40), (16, 0.30), (48, 0.20), (128, 0.10)))
    streaks = tileable_streak_noise(size, 1055, horiz_grid=36, vert_grid=4)
    moss_mask = tileable_fbm(size, 1099, ((5, 0.55), (14, 0.30), (32, 0.15)))

    # Add subtle panel seams + jagged cracks into height map
    crack_layer = Image.new("L", (size, size), 255)
    draw = ImageDraw.Draw(crack_layer)
    # Concrete slab joints
    draw.line([(0, size // 2), (size, size // 2)], fill=125, width=3)
    draw.line([(size // 2, 0), (size // 2, size)], fill=135, width=2)

    rng = random.Random(1010)
    for _ in range(16):
        x = rng.randint(0, size - 1)
        y = rng.randint(0, size - 1)
        angle = rng.uniform(0.0, math.tau)
        steps = rng.randint(10, 26)
        for _s in range(steps):
            nx = x + math.cos(angle) * rng.uniform(4.0, 11.0)
            ny = y + math.sin(angle) * rng.uniform(4.0, 11.0)
            # Draw wrapped for seamless tiling
            for ox in (-size, 0, size):
                for oy in (-size, 0, size):
                    draw.line([(x + ox, y + oy), (nx + ox, ny + oy)], fill=55, width=rng.choice([1, 2]))
            x, y = nx % size, ny % size
            angle += rng.uniform(-0.65, 0.65)

    crack_soft = crack_layer.filter(ImageFilter.GaussianBlur(radius=0.6))
    height = ImageChops.multiply(base_h, crack_soft)
    height = ImageChops.blend(height, streaks, 0.18)

    albedo = colorize_from_map(height, (58, 60, 56), (118, 121, 115), (162, 165, 158))

    # Overlay damp dark streaks
    damp = colorize_from_map(streaks, (42, 46, 40), (115, 118, 110), (145, 148, 142))
    albedo = ImageChops.blend(albedo, damp, 0.22)

    # Blend subtle moss patches in damp recesses
    moss_color = colorize_from_map(base_h, (38, 52, 28), (64, 82, 44), (88, 102, 58))
    moss_alpha = moss_mask.point(lambda p: max(0, min(170, (p - 150) * 3)))
    albedo = Image.composite(moss_color, albedo, moss_alpha)

    normal = height_to_normal_map(height, strength=3.0)
    return albedo, normal


def generate_rusty_metal(size: int) -> Tuple[Image.Image, Image.Image]:
    """Corroded Soviet corrugated roofing iron with peeling green-gray paint and rust."""
    corrugation = Image.new("L", (size, size))
    row = bytearray(size)
    waves = 16
    for x in range(size):
        val = 0.5 + 0.5 * math.sin((x / float(size)) * math.tau * waves)
        row[x] = int(95 + val * 115)
    corrugation = Image.frombytes("L", (size, size), bytes(row) * size)

    rust_fbm = tileable_fbm(size, 2002, ((6, 0.42), (18, 0.30), (52, 0.18), (128, 0.10)))
    grain = tileable_fbm(size, 2050, ((24, 0.5), (96, 0.5)))

    height = ImageChops.blend(corrugation, rust_fbm, 0.32)
    height = ImageChops.blend(height, grain, 0.15)

    # Peeling Soviet industrial paint (faded grey-green) + heavy iron oxide rust
    paint_col = colorize_from_map(height, (46, 54, 48), (82, 94, 84), (114, 124, 114))
    rust_col = colorize_from_map(rust_fbm, (58, 22, 12), (126, 54, 24), (176, 86, 36))

    rust_mask = rust_fbm.point(lambda p: 255 if p > 132 else (0 if p < 98 else int((p - 98) * 255 / 34)))
    albedo = Image.composite(rust_col, paint_col, rust_mask)

    # Subtle vertical rib shading on albedo
    rib_shade = colorize_from_map(corrugation, (165, 165, 165), (220, 220, 220), (255, 255, 255))
    albedo = ImageChops.multiply(albedo, rib_shade)

    normal = height_to_normal_map(height, strength=3.4)
    return albedo, normal


def generate_zone_ground(size: int) -> Tuple[Image.Image, Image.Image]:
    """Damp Chernobyl earth with dry dead autumn grass tufts and scattered gravel."""
    earth_h = tileable_fbm(size, 3003, ((6, 0.42), (16, 0.28), (48, 0.18), (128, 0.12)))
    grass_patch = tileable_fbm(size, 3044, ((8, 0.50), (24, 0.35), (64, 0.15)))
    gravel = tileable_fbm(size, 3088, ((48, 0.55), (128, 0.45)))

    # Add crisp pebbles & dead grass blades onto height/albedo
    blade_h = earth_h.copy()
    draw_h = ImageDraw.Draw(blade_h)
    rng = random.Random(3012)
    for _ in range(900):
        x = rng.randint(0, size - 1)
        y = rng.randint(0, size - 1)
        r = rng.randint(1, 3)
        shade = rng.randint(155, 235)
        draw_h.ellipse([x - r, y - r, x + r, y + r], fill=shade)

    height = ImageChops.blend(blade_h, gravel, 0.28)

    mud_col = colorize_from_map(height, (44, 38, 29), (78, 68, 52), (112, 100, 78))
    grass_col = colorize_from_map(grass_patch, (46, 50, 28), (82, 86, 46), (118, 114, 66))

    grass_mask = grass_patch.point(lambda p: max(0, min(225, (p - 108) * 2)))
    albedo = Image.composite(grass_col, mud_col, grass_mask)

    # Scatter subtle light-gray gravel specks
    draw_a = ImageDraw.Draw(albedo)
    for _ in range(550):
        x = rng.randint(0, size - 1)
        y = rng.randint(0, size - 1)
        g = rng.randint(95, 145)
        draw_a.rectangle([x, y, x + 1, y + 1], fill=(g, g - 2, g - 6))

    normal = height_to_normal_map(height, strength=2.6)
    return albedo, normal


def generate_weathered_wood(size: int) -> Tuple[Image.Image, Image.Image]:
    """Aged horizontal wooden planks with grain streaks, dark gaps, and nail heads."""
    grain = tileable_streak_noise(size, 4004, horiz_grid=6, vert_grid=64)
    knots = tileable_fbm(size, 4040, ((10, 0.55), (32, 0.45)))
    height = ImageChops.blend(grain, knots, 0.25)

    draw = ImageDraw.Draw(height)
    planks = 8
    plank_h = size // planks
    rng = random.Random(4011)

    for idx in range(planks):
        y = idx * plank_h
        # Dark bevel groove between planks
        draw.line([(0, y), (size, y)], fill=20, width=3)
        draw.line([(0, y + 2), (size, y + 2)], fill=190, width=1)
        # Vertical staggered plank joint + nail heads
        joint_x = (idx * 173 + 64) % size
        draw.line([(joint_x, y), (joint_x, y + plank_h)], fill=28, width=2)
        for nx_off in (-10, 10):
            nx = (joint_x + nx_off) % size
            for ny_off in (plank_h // 4, (plank_h * 3) // 4):
                draw.ellipse([nx - 2, y + ny_off - 2, nx + 2, y + ny_off + 2], fill=45)

    albedo = colorize_from_map(height, (46, 34, 23), (96, 74, 50), (138, 112, 80))

    # Slight per-plank tint variation for realism
    tint = Image.new("RGB", (size, size), (255, 255, 255))
    tdraw = ImageDraw.Draw(tint)
    for idx in range(planks):
        y = idx * plank_h
        f = rng.randint(215, 255)
        tdraw.rectangle([0, y + 2, size, y + plank_h - 1], fill=(f, f - 4, f - 8))
    albedo = ImageChops.multiply(albedo, tint)

    normal = height_to_normal_map(height, strength=2.8)
    return albedo, normal


def generate_brick_wall(size: int) -> Tuple[Image.Image, Image.Image]:
    """Decayed Soviet red-brown brick masonry with recessed mortar and damp soot."""
    brick_noise = tileable_fbm(size, 5005, ((8, 0.40), (24, 0.35), (64, 0.25)))
    soot = tileable_fbm(size, 5077, ((5, 0.6), (14, 0.4)))

    height = Image.new("L", (size, size), 58)  # Mortar base height
    albedo = Image.new("RGB", (size, size), (108, 106, 98))  # Aged grey mortar

    h_draw = ImageDraw.Draw(height)
    a_draw = ImageDraw.Draw(albedo)

    rows = 16
    cols = 8
    row_h = size // rows
    col_w = size // cols
    mortar = 3
    rng = random.Random(5015)

    for r in range(rows):
        y0 = r * row_h + mortar // 2
        y1 = (r + 1) * row_h - mortar // 2 - 1
        offset_x = (col_w // 2) if (r % 2 == 1) else 0

        for c in range(-1, cols + 1):
            x0 = c * col_w + offset_x + mortar // 2
            x1 = (c + 1) * col_w + offset_x - mortar // 2 - 1

            # Deterministic per-brick color & slight protrusion
            wrap_c = c % cols
            br_rng = random.Random(5000 + r * 31 + wrap_c)
            b_height = br_rng.randint(175, 228)
            red = br_rng.randint(112, 154)
            green = br_rng.randint(58, 82)
            blue = br_rng.randint(44, 62)

            # Occasional weathered pale/dark brick
            if br_rng.random() < 0.14:
                red = int(red * 0.72)
                green = int(green * 0.75)
                blue = int(blue * 0.78)

            h_draw.rectangle([x0, y0, x1, y1], fill=b_height)
            a_draw.rectangle([x0, y0, x1, y1], fill=(red, green, blue))

    # Blend surface roughness & damp grime across bricks and mortar
    height = ImageChops.blend(height, brick_noise, 0.28)
    grime = colorize_from_map(soot, (145, 148, 140), (218, 220, 214), (255, 255, 255))
    albedo = ImageChops.multiply(albedo, grime)
    rough_shade = colorize_from_map(brick_noise, (185, 185, 185), (228, 228, 228), (255, 255, 255))
    albedo = ImageChops.multiply(albedo, rough_shade)

    normal = height_to_normal_map(height, strength=3.2)
    return albedo, normal


def main() -> int:
    started = time.perf_counter()
    OUT_DIR.mkdir(parents=True, exist_ok=True)

    generators = [
        ("cracked_concrete", generate_cracked_concrete),
        ("rusty_metal", generate_rusty_metal),
        ("zone_ground", generate_zone_ground),
        ("weathered_wood", generate_weathered_wood),
        ("brick_wall", generate_brick_wall),
    ]

    for name, fn in generators:
        t0 = time.perf_counter()
        albedo, normal = fn(TEX_SIZE)
        albedo_path = OUT_DIR / f"{name}.png"
        normal_path = OUT_DIR / f"{name}_n.png"
        albedo.convert("RGB").save(albedo_path, format="PNG", optimize=True)
        normal.convert("RGB").save(normal_path, format="PNG", optimize=True)
        dt = time.perf_counter() - t0
        print(f"  [GEN] {name:<18} ({TEX_SIZE}x{TEX_SIZE} Albedo + Normal) -> {dt:.2f}s")

    total = time.perf_counter() - started
    print(f"\n[DONE] Generated {len(generators) * 2} seamless textures in '{OUT_DIR}' ({total:.2f}s)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
