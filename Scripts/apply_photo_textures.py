#!/usr/bin/env python3
"""
apply_photo_textures.py — Photo texture pass for Stalker360_Native (Xbox 360 / Xenos).

Run AFTER the procedural generators (gen_hd_textures.py, gen_cordon_props_hd.py):
  1. Photo _diff_ maps -> 512x512 DXT1 .t360 tiles for the built-in TEX_* slots
     (ground / concrete / brick / metal / asphalt / trail / planks). Missing files
     fall back to the procedural textures in Textures360.cpp.
  2. Rebuilds the procedural mesh atlases with photo material inside the SAME UV
     regions (glass, tyres, insulators, iron straps stay procedural), so the
     existing .m360 UV layouts keep working:
       house_village / crate_wood / barrel_rust / concrete_fbs / truck_rust / cordon_props_atlas
  3. Re-exports cordon_house.m360 for the new house atlas layout (wall + roof are
     full-width strips that tile 2x in U) and cordon_hill / cordon_bunker_mound
     with tiled mud UVs (they no longer borrow the pine needle region).
  4. Retargets level lines: highway -> asphalt, dirt/paths/embankment -> trail,
     wooden boxes -> planks, hills/mound -> ground_mud_leaves.t360; tints of the
     photo-textured boxes are lifted to near white (photos carry their own colour).

Outputs: Stalker360_Native/Data/Assets + Build/Data/Assets (+ Build/Data/*.txt).
Usage: python -I Scripts/apply_photo_textures.py [--photo-dir DIR] [--level-only] [--no-sync]
"""

from __future__ import annotations

import argparse
import importlib.util
import math
import shutil
import struct
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
from PIL import Image, ImageDraw, ImageEnhance

SCRIPTS = Path(__file__).resolve().parent
ROOT = SCRIPTS.parent
NATIVE = ROOT / "Stalker360_Native"
DATA_DIR = NATIVE / "Data"
ASSETS = DATA_DIR / "Assets"
BUILD_DATA = ROOT / "Build" / "Data"
BUILD_ASSETS = BUILD_DATA / "Assets"
RAW = ROOT / "AssetsRaw" / "PhotoTextures"
CONVERT_TEX = SCRIPTS / "convert_tex.py"
CONVERT_MESH = SCRIPTS / "convert_mesh.py"
DEFAULT_PHOTO_DIR = Path(r"C:\Users\Admin\Desktop\texture")

# Seamless Poly Haven diffuse maps. PHOTO_METRES = approximate real-world width
# (m) covered by one full map; only used to keep the crop aspect/scale honest.
PHOTO_FILES = {
    "asphalt":  "worn_asphalt_1k/textures/worn_asphalt_diff_1k.jpg",
    "mud":      "brown_mud_leaves_01_4k/textures/brown_mud_leaves_01_diff_4k.jpg",
    "trail":    "rocky_trail_02_4k/textures/rocky_trail_02_diff_4k.jpg",
    "brick":    "broken_brick_wall_1k/textures/broken_brick_wall_diff_1k.jpg",
    "plaster":  "damaged_plaster_1k/textures/damaged_plaster_diff_1k.jpg",
    "concrete": "rebar_reinforced_concrete_1k/textures/rebar_reinforced_concrete_diff_1k.jpg",
    "rust04":   "rusty_metal_04_1k/textures/rusty_metal_04_diff_1k.jpg",
    "rust05":   "rusty_metal_05_1k/textures/rusty_metal_05_diff_1k.jpg",
    "planks":   "black_painted_planks_1k/textures/black_painted_planks_diff_1k.jpg",
    "rocks":    "gray_rocks_4k/textures/gray_rocks_diff_4k.jpg",
}
PHOTO_METRES = {
    "asphalt": 3.5, "mud": 4.0, "trail": 4.0, "brick": 2.3, "plaster": 2.4,
    "concrete": 2.6, "rust04": 2.8, "rust05": 2.4, "planks": 2.2, "rocks": 2.6,
}

# Built-in TextureId slots (Textures360.h) -> .t360 file. TEX_WHITE / TEX_WOOD keep
# their procedural textures (weapon furniture / flat emissive tints).
TILE_JOBS = [
    ("asphalt",  "asphalt_worn.t360", 1.0),
    ("mud",      "ground_mud_leaves.t360", 1.0),
    ("trail",    "trail_rocky.t360", 1.0),
    ("brick",    "brick_broken.t360", 1.0),
    ("concrete", "concrete_rebar.t360", 0.12),  # source map is pink paint -> neutral concrete
    ("rust04",   "metal_rust_04.t360", 1.0),
    ("rust05",   "metal_rust_05.t360", 1.0),
    ("planks",   "planks_black.t360", 1.0),
]

MUD_TEX = "Assets/ground_mud_leaves.t360"

_photo_cache: dict = {}


# ---------------------------------------------------------------------------
# Photo helpers
# ---------------------------------------------------------------------------
def load_photo(photo_dir: Path, key: str) -> Image.Image:
    if key not in _photo_cache:
        img = Image.open(photo_dir / PHOTO_FILES[key])
        img.draft("RGB", (1024, 1024))  # fast JPEG DCT downscale for the 4k maps
        _photo_cache[key] = img.convert("RGB")
    return _photo_cache[key]


def wrap_crop(img: Image.Image, w: int, h: int, ox: int = 0, oy: int = 0) -> Image.Image:
    """Crop w x h from a seamless tile, wrapping around the edges."""
    W, H = img.size
    out = Image.new("RGB", (w, h))
    y = -(oy % H)
    while y < h:
        x = -(ox % W)
        while x < w:
            out.paste(img, (x, y))
            x += W
        y += H
    return out


def photo_fit(photo_dir: Path, key: str, size, metres: float, aspect: float = 1.0,
              rotate: int = 0, desat: float = 1.0, ox: float = 0.5, oy: float = 0.5,
              gain: float = 1.0) -> Image.Image:
    """Correct-aspect crop covering `metres` (width) x `metres / aspect` (height),
    resampled to `size`. rotate = 90/270 turns vertical planks/streaks horizontal."""
    img = load_photo(photo_dir, key)
    if rotate:
        img = img.rotate(rotate, expand=True)
    W, _ = img.size
    ppm = W / PHOTO_METRES[key]
    cw = max(8, int(round(metres * ppm)))
    ch = max(8, int(round(cw / aspect)))
    crop = wrap_crop(img, cw, ch, int(ox * W), int(oy * img.size[1]))
    if desat != 1.0:
        crop = ImageEnhance.Color(crop).enhance(desat)
    if gain != 1.0:
        crop = ImageEnhance.Brightness(crop).enhance(gain)
    return crop.resize(size, Image.Resampling.LANCZOS)


def vgrad_mask(size: tuple, y0: float, y1: float, v0: int = 0, v1: int = 255) -> Image.Image:
    """Vertical gradient L-mask: v0 above y0, v1 below y1 (fractions of height)."""
    w, h = size
    mask = Image.new("L", (1, h))
    px = mask.load()
    for y in range(h):
        t = (y / max(1, h - 1) - y0) / max(1e-6, y1 - y0)
        t = 0.0 if t < 0.0 else (1.0 if t > 1.0 else t)
        px[0, y] = int(v0 + (v1 - v0) * t)
    return mask.resize(size, Image.BILINEAR)


def damp_bottom(img: Image.Image, start: float, keep: float) -> Image.Image:
    dark = ImageEnhance.Brightness(img).enhance(keep)
    return Image.composite(dark, img, vgrad_mask(img.size, start, 1.0))


# ---------------------------------------------------------------------------
# Legacy generator modules (imported lazily, nothing is executed on import)
# ---------------------------------------------------------------------------
def load_legacy(name: str):
    path = SCRIPTS / f"{name}.py"
    spec = importlib.util.spec_from_file_location(name, path)
    mod = importlib.util.module_from_spec(spec)
    sys.modules[name] = mod
    spec.loader.exec_module(mod)
    return mod


def run_tool(cmd: list) -> str:
    res = subprocess.run(cmd, check=False, capture_output=True, text=True)
    out = (res.stdout or "") + (res.stderr or "")
    if res.returncode != 0:
        raise RuntimeError(f"Tool failed ({res.returncode}): {' '.join(str(c) for c in cmd)}\n{out}")
    return out


def convert_tex_job(png: Path, t360: Path) -> str:
    return run_tool([sys.executable, "-I", str(CONVERT_TEX), str(png), str(t360),
                     "--format", "dxt1", "--max-size", "512"])


# ---------------------------------------------------------------------------
# 1. Standalone tiles
# ---------------------------------------------------------------------------
def build_tiles(photo_dir: Path) -> list:
    jobs = []
    for key, out_name, desat in TILE_JOBS:
        png = RAW / (Path(out_name).stem + "_512.png")
        t360 = ASSETS / out_name
        photo_fit(photo_dir, key, (512, 512), PHOTO_METRES[key], desat=desat).save(png)
        jobs.append((png, t360))
    return jobs


# ---------------------------------------------------------------------------
# 2. Atlas rebuilds
# ---------------------------------------------------------------------------
def build_house_atlas(photo_dir: Path, out: Path):
    """512x512 house atlas (image coords, V is flipped by convert_mesh):
         y   0..255  full width          plaster/brick wall strip (tiles in U)
         y 256..383  full width          rusty metal roof strip (tiles in U)
         y 384..511  x 0..127 planks | 128..255 window | 256..383 brick | 384..511 concrete
    """
    img = Image.new("RGB", (512, 512))
    # Wall: one U tile = 2.8 m x 2.52 m of the 5.6 x 2.52 m wall
    img.paste(damp_bottom(photo_fit(photo_dir, "plaster", (512, 256), 2.8, 2.8 / 2.52), 0.68, 0.70), (0, 0))
    # Roof: one U tile = 3.16 m (along the ridge) x 2.86 m (down the slope)
    img.paste(photo_fit(photo_dir, "rust04", (512, 128), 3.16, 3.16 / 2.86, gain=0.88), (0, 256))
    # Planks (door, frames, porch posts) - vertical boards like the source map
    img.paste(photo_fit(photo_dir, "planks", (128, 128), 1.06, 1.06 / 2.06), (0, 384))

    # Dusty dark window glass with one soft diagonal reflection
    glass = Image.new("RGB", (128, 128), (20, 25, 31))
    refl = Image.new("RGB", (128, 128), (52, 60, 70))
    band = Image.new("L", (128, 128), 0)
    ImageDraw.Draw(band).polygon([(6, 118), (44, 118), (104, 8), (78, 8)], fill=150)
    glass = Image.composite(refl, glass, band)
    glass = damp_bottom(glass, 0.55, 1.35)
    img.paste(glass, (128, 384))

    # Chimney brick (0.56 x 1.38 m) and concrete plinth / caps
    img.paste(photo_fit(photo_dir, "brick", (128, 128), 0.56, 0.56 / 1.38), (256, 384))
    img.paste(photo_fit(photo_dir, "concrete", (128, 128), 1.6, 3.2, desat=0.12), (384, 384))

    # Window wood frame & mullions (plank brown, like the door)
    draw = ImageDraw.Draw(img)
    frame = (74, 62, 50)
    draw.rectangle([128, 384, 255, 511], outline=frame, width=9)
    draw.line([(192, 384), (192, 511)], fill=frame, width=7)
    draw.line([(128, 448), (255, 448)], fill=frame, width=7)

    out.parent.mkdir(parents=True, exist_ok=True)
    img.save(out)


def build_crate_atlas(photo_dir: Path, out: Path):
    """crate_wood.t360: horizontal black planks + the original iron straps/rivets/stencil."""
    img = photo_fit(photo_dir, "planks", (512, 512), 1.5, 1.0, rotate=90, gain=1.12)
    draw = ImageDraw.Draw(img)
    # Dark iron corner straps & perimeter rim
    draw.rectangle([0, 0, 511, 511], outline=(56, 54, 48), width=22)
    draw.rectangle([22, 22, 489, 489], outline=(82, 74, 62), width=3)
    for rx in (12, 499):
        for ry in (12, 128, 256, 384, 499):
            draw.ellipse([rx - 4, ry - 4, rx + 4, ry + 4], fill=(104, 98, 88), outline=(28, 26, 24))
    for rx in (128, 256, 384):
        for ry in (12, 499):
            draw.ellipse([rx - 4, ry - 4, rx + 4, ry + 4], fill=(104, 98, 88), outline=(28, 26, 24))
    # Faded pale stencil
    stencil = (168, 160, 138)
    draw.rectangle([168, 218, 344, 242], outline=stencil, width=3)
    draw.line([(186, 230), (326, 230)], fill=stencil, width=5)
    draw.rectangle([196, 268, 316, 290], outline=stencil, width=2)
    out.parent.mkdir(parents=True, exist_ok=True)
    img.save(out)


def build_barrel_atlas(photo_dir: Path, out: Path):
    """barrel_rust.t360: heavy oxide rust + rolled rib shadow lines."""
    img = photo_fit(photo_dir, "rust05", (512, 512), 2.0)
    draw = ImageDraw.Draw(img)
    for ry in (160, 176, 336, 352):
        draw.line([(0, ry), (511, ry)], fill=(34, 24, 20), width=2)
    out.parent.mkdir(parents=True, exist_ok=True)
    img.save(out)


def build_fbs_atlas(photo_dir: Path, out: Path):
    """concrete_fbs.t360: neutral weathered concrete + formwork seams."""
    img = photo_fit(photo_dir, "concrete", (512, 512), 2.4, desat=0.12)
    draw = ImageDraw.Draw(img)
    draw.rectangle([3, 3, 508, 508], outline=(68, 70, 64), width=6)
    draw.line([(0, 256), (511, 256)], fill=(74, 76, 70), width=4)
    out.parent.mkdir(parents=True, exist_ok=True)
    img.save(out)


def build_truck_atlas(photo_dir: Path, out: Path, props) -> None:
    """truck_rust.t360: TL cab -> rusty galvanised steel, BL cargo bed -> dark planks.
    TR (windshield / grille / headlight) and BR (tyre / chassis) stay procedural."""
    base = RAW / "_proc_truck_rust.png"
    props.gen_truck_rust_texture(base)
    img = Image.open(base).convert("RGB")
    img.paste(photo_fit(photo_dir, "rust04", (256, 256), 2.2), (0, 0))
    img.paste(photo_fit(photo_dir, "planks", (256, 256), 1.7, rotate=90, gain=1.12), (0, 256))
    draw = ImageDraw.Draw(img)
    for sx in (18, 124, 232):
        draw.rectangle([sx - 4, 256, sx + 4, 511], fill=(78, 52, 38), outline=(44, 30, 22))
    out.parent.mkdir(parents=True, exist_ok=True)
    img.save(out)


def build_props_atlas(photo_dir: Path, out: Path, props) -> None:
    """cordon_props_atlas.t360 (campfire / PO-2 fence / utility pole):
         TR-left  hearth stones -> gray rocks
         BL       PO-2 fence slab -> concrete (diamond relief is geometry)
         BR-top   concrete pole -> concrete,  BR-bottom-left steel -> heavy rust
    """
    base = RAW / "_proc_cordon_props_atlas.png"
    props.gen_cordon_props_atlas_texture(base)
    img = Image.open(base).convert("RGB")
    img.paste(photo_fit(photo_dir, "rocks", (128, 256), 0.9, 0.9 / 1.8, gain=0.78), (256, 0))
    img.paste(damp_bottom(photo_fit(photo_dir, "concrete", (256, 256), 2.8, desat=0.12), 0.70, 0.78), (0, 256))
    img.paste(photo_fit(photo_dir, "concrete", (256, 128), 3.0, 2.0, desat=0.12, oy=0.8), (256, 256))
    img.paste(photo_fit(photo_dir, "rust05", (128, 128), 1.0), (256, 384))
    draw = ImageDraw.Draw(img)
    draw.line([(384, 0), (384, 255)], fill=(22, 20, 18), width=2)
    draw.rectangle([3, 259, 252, 508], outline=(78, 80, 74), width=4)
    draw.line([(256, 384), (511, 384)], fill=(42, 38, 34), width=2)
    draw.line([(384, 384), (384, 511)], fill=(42, 38, 34), width=2)
    out.parent.mkdir(parents=True, exist_ok=True)
    img.save(out)


def build_atlas_jobs(photo_dir: Path) -> list:
    RAW.mkdir(parents=True, exist_ok=True)
    props = load_legacy("gen_cordon_props_hd")
    builders = [
        ("house_village", lambda p: build_house_atlas(photo_dir, p)),
        ("crate_wood", lambda p: build_crate_atlas(photo_dir, p)),
        ("barrel_rust", lambda p: build_barrel_atlas(photo_dir, p)),
        ("concrete_fbs", lambda p: build_fbs_atlas(photo_dir, p)),
        ("truck_rust", lambda p: build_truck_atlas(photo_dir, p, props)),
        ("cordon_props_atlas", lambda p: build_props_atlas(photo_dir, p, props)),
    ]
    jobs = []
    for name, fn in builders:
        png = RAW / f"{name}_photo_512.png"
        t360 = ASSETS / f"{name}.t360"
        fn(png)
        jobs.append((png, t360))
    return jobs


# ---------------------------------------------------------------------------
# 3. Mesh re-exports
# ---------------------------------------------------------------------------
def build_house_mesh() -> str:
    """cordon_house.m360 for the photo house atlas: walls and roof tile 2x in U
    across the full-width strips, so bricks and rust keep a true world scale."""
    meshes = load_legacy("gen_cordon_meshes")
    ob = meshes.ObjBuilder("Soviet Rookie Village House (photo atlas: tiled plaster wall + rust roof)")
    UV_WALL  = (0.0, 0.52, 2.0, 0.98)
    UV_ROOF  = (0.0, 0.27, 2.0, 0.48)
    UV_WOOD  = (0.02, 0.02, 0.23, 0.23)
    UV_WIN   = (0.27, 0.02, 0.48, 0.23)
    UV_BRICK = (0.52, 0.02, 0.73, 0.23)
    UV_CONC  = (0.77, 0.02, 0.98, 0.23)

    # Concrete plinth & main plaster-over-brick walls
    ob.add_box(0.0, 0.15, 0.0, 5.76, 0.30, 4.56, UV_CONC, UV_CONC, UV_CONC)
    ob.add_box(0.0, 1.56, 0.0, 5.60, 2.52, 4.40, UV_WALL, UV_WALL, UV_CONC)

    # True triangular gables on +X and -X ends (Y = 2.82..4.06)
    y_eave = 2.82
    y_peak = 4.06
    hz = 2.20
    hx = 2.80
    ob.add_tri((hx, y_eave, hz), (hx, y_eave, -hz), (hx, y_peak, 0.0), (0.04, 0.52), (0.46, 0.52), (0.25, 0.94), (1, 0, 0))
    ob.add_tri((-hx, y_eave, -hz), (-hx, y_eave, hz), (-hx, y_peak, 0.0), (0.04, 0.52), (0.46, 0.52), (0.25, 0.94), (-1, 0, 0))

    # Pitched overhanging rusty-steel gable roof (solid slabs meeting at ridge)
    rx_half = 3.16
    rz_eave = 2.60
    dy = y_peak - y_eave  # 1.24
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

    # Front porch
    ob.add_box(0.65, 0.10, 2.80, 1.88, 0.20, 1.20, UV_WOOD, UV_CONC, UV_CONC)
    ob.add_box(-0.15, 1.15, 3.24, 0.14, 2.08, 0.14, UV_WOOD, UV_WOOD, UV_WOOD)
    ob.add_box(1.45, 1.15, 3.24, 0.14, 2.08, 0.14, UV_WOOD, UV_WOOD, UV_WOOD)
    ob.add_box(0.65, 2.22, 2.82, 2.10, 0.12, 1.38, UV_ROOF, UV_WOOD, UV_WOOD, pitch_x_deg=11.0)

    # Front plank door + frame lintel
    ob.add_box(0.65, 1.18, 2.23, 1.06, 2.06, 0.09, UV_WOOD, UV_WOOD, UV_WOOD)
    ob.add_box(0.65, 2.24, 2.26, 1.24, 0.11, 0.12, UV_WOOD, UV_WOOD, UV_WOOD)

    # Recessed framed windows: front (+Z), back (-Z), right (+X), left (-X)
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

    obj = RAW / "cordon_house_photo.obj"
    m360 = ASSETS / "cordon_house.m360"
    ob.write(obj)
    return run_tool([sys.executable, "-I", str(CONVERT_MESH), str(obj), str(m360), "--material", "wood"])


def retile_obj_uv(obj: Path, kx: float, ky: float, cx: float, cy: float) -> None:
    """Scale every vt around (cx, cy) so the mesh UVs repeat k times (WRAP addressing)."""
    out = []
    for line in obj.read_text(encoding="utf-8").splitlines():
        if line.startswith("vt "):
            _, u, v = line.split()
            out.append(f"vt {cx + (float(u) - cx) * kx:.5f} {cy + (float(v) - cy) * ky:.5f}")
        else:
            out.append(line)
    obj.write_text("\n".join(out) + "\n", encoding="utf-8", newline="\n")


def build_terrain_meshes() -> list:
    """cordon_hill / cordon_bunker_mound: the needle sub-rect (UV_GRASS) becomes a
    repeating mud tile (~3.6 m per tile) so the photo ground does not smear."""
    props = load_legacy("gen_cordon_props_hd")
    u0, v0, u1, v1 = props.UV_GRASS
    cu, cv = 0.5 * (u0 + u1), 0.5 * (v0 + v1)
    logs = []
    for name, fn, extent_x, extent_z in (
        ("cordon_hill", props.build_cordon_hill_obj, 56.0, 43.0),
        ("cordon_bunker_mound", props.build_cordon_bunker_mound_obj, 15.6, 14.8),
    ):
        obj = RAW / f"{name}_photo.obj"
        m360 = ASSETS / f"{name}.m360"
        fn(obj)
        tile = 3.6
        retile_obj_uv(obj, extent_x / (u1 - u0) / tile, extent_z / (v1 - v0) / tile, cu, cv)
        logs.append(run_tool([sys.executable, "-I", str(CONVERT_MESH), str(obj), str(m360), "--material", "ground"]))
    return logs


# ---------------------------------------------------------------------------
# 4. Level retargeting (shared with gen_cordon_1to1.py)
# ---------------------------------------------------------------------------
def fmt_box(cx, cy, cz, sx, sy, sz, rx, ry, rz, r, g, b, grain, tex, uvx, uvy, mat, emissive=0, solid=1):
    return (
        f"box  {cx:7.2f} {cy:5.2f} {cz:7.2f}  {sx:6.2f} {sy:5.2f} {sz:6.2f}  "
        f"{rx:5.1f} {ry:5.1f} {rz:5.1f}  {r:.2f} {g:.2f} {b:.2f} {grain:.1f}  "
        f"{tex:<8s} {uvx:5.1f} {uvy:4.1f} {mat:<8s} {emissive} {solid}"
    )


PHOTO_TINT = 0.94


def retarget_level_lines(lines: list) -> list:
    """Photo texture pass over level lines (idempotent):
       - main highway (concrete, 8 x 400 m)      -> asphalt
       - dirt shoulders / paths / embankment     -> trail
       - wooden boxes (sleepers, shed, posts)    -> planks
       - hills + bunker mound                    -> ground_mud_leaves.t360
       - neutral grey/brown tints of photo boxes -> PHOTO_TINT (photos carry their own colour);
         dark accent tints (guardrail stripes, windows) and emissive fills are left alone."""
    out = []
    for raw in lines:
        p = raw.split()
        if len(p) >= 20 and p[0] == "box":
            cx, cy, cz, sx, sy, sz = map(float, p[1:7])
            rx, ry, rz = map(float, p[7:10])
            r, g, b, grain = map(float, p[10:14])
            tex = p[14]
            uvx, uvy = float(p[15]), float(p[16])
            mat, emissive, solid = p[17], int(p[18]), int(p[19])
            new_tex, tint = tex, (r, g, b)
            if emissive == 0:
                if tex == "concrete" and abs(sx - 8.0) < 0.1 and sz > 300.0:
                    new_tex, tint = "asphalt", (PHOTO_TINT, PHOTO_TINT, PHOTO_TINT)
                elif tex == "ground":
                    new_tex, tint = "trail", (PHOTO_TINT, PHOTO_TINT, PHOTO_TINT)
                elif tex == "wood":
                    new_tex, tint = "planks", (0.90, 0.90, 0.90)
                elif tex in ("concrete", "brick", "metal") and (max(r, g, b) - min(r, g, b)) < 0.08 and min(r, g, b) > 0.5:
                    tint = (PHOTO_TINT, PHOTO_TINT, PHOTO_TINT)
            if new_tex != tex or tint != (r, g, b):
                raw = fmt_box(cx, cy, cz, sx, sy, sz, rx, ry, rz, tint[0], tint[1], tint[2], grain,
                              new_tex, uvx, uvy, mat, emissive, solid)
        elif len(p) >= 10 and p[0] == "mesh":
            stem = Path(p[1]).stem
            if stem in ("cordon_hill", "cordon_bunker_mound") and p[9].lower().endswith("pine_tree.t360"):
                p[9] = MUD_TEX
                raw = fmt_mesh_like(p)
        out.append(raw)
    return out


def fmt_mesh_like(p: list) -> str:
    """Re-format a mesh line with gen_cordon_1to1.fmt_mesh spacing."""
    return (
        f"mesh {p[1]} {float(p[2]):7.2f} {float(p[3]):5.2f} {float(p[4]):7.2f}  "
        f"{float(p[5]):5.1f} {float(p[6]):5.1f} {float(p[7]):5.1f}  {float(p[8]):4.2f} {p[9]}  {p[10]} {p[11]}"
    )


def apply_to_level_file(path: Path) -> int:
    text = path.read_text(encoding="utf-8")
    new_lines = retarget_level_lines(text.split("\n"))
    new_text = "\n".join(new_lines)
    changed = sum(1 for a, b in zip(text.split("\n"), new_lines) if a != b)
    if new_text != text:
        path.write_text(new_text, encoding="utf-8", newline="\n")
    return changed


# ---------------------------------------------------------------------------
# Verification / sync
# ---------------------------------------------------------------------------
def verify_t360(path: Path) -> tuple:
    blob = path.read_bytes()
    magic, ver, w, h, mips, fmt_id, _flags, dsize = struct.unpack(">IIHHBBHI", blob[:20])
    assert magic == 0x54333630 and ver == 1, f"Bad header in {path}"
    assert (w, h) == (512, 512) and fmt_id == 1 and mips == 10, f"Expected 512x512 DXT1 x10 mips: {path.name} {w}x{h} mips={mips} fmt={fmt_id}"
    assert len(blob) == 20 + dsize == 174796, f"Size mismatch in {path.name}: {len(blob)}"
    return w, h, mips


def sync_build() -> list:
    """Mirror Data/Assets + Data/*.txt into Build/Data (what the Xbox actually loads)."""
    BUILD_ASSETS.mkdir(parents=True, exist_ok=True)
    copied = []
    for src in sorted(ASSETS.iterdir()):
        if src.suffix.lower() in (".t360", ".m360"):
            shutil.copy2(src, BUILD_ASSETS / src.name)
            copied.append(src.name)
    for name in ("cordon_level.txt", "game_config.txt"):
        shutil.copy2(DATA_DIR / name, BUILD_DATA / name)
        copied.append(name)
    return copied


def main() -> int:
    parser = argparse.ArgumentParser(description="Photo texture pass for Stalker360_Native")
    parser.add_argument("--photo-dir", type=Path, default=DEFAULT_PHOTO_DIR)
    parser.add_argument("--level-only", action="store_true", help="Only retarget Data/cordon_level.txt and sync")
    parser.add_argument("--no-sync", action="store_true", help="Do not mirror into Build/Data")
    parser.add_argument("--jobs", type=int, default=6, help="Parallel convert_tex.py workers")
    args = parser.parse_args()

    if args.level_only:
        changed = apply_to_level_file(DATA_DIR / "cordon_level.txt")
        print(f"[PHOTO][LEVEL] retargeted {changed} lines")
        if not args.no_sync:
            sync_build()
        return 0

    RAW.mkdir(parents=True, exist_ok=True)
    ASSETS.mkdir(parents=True, exist_ok=True)
    missing = [k for k, f in PHOTO_FILES.items() if not (args.photo_dir / f).is_file()]
    if missing:
        print(f"[PHOTO][ERROR] missing photo maps: {missing}", file=sys.stderr)
        return 2

    tiles = build_tiles(args.photo_dir)
    atlases = build_atlas_jobs(args.photo_dir)
    print(f"[PHOTO] prepared {len(tiles)} standalone tiles + {len(atlases)} photo atlases")
    jobs = tiles + atlases

    with ThreadPoolExecutor(max_workers=max(1, args.jobs)) as pool:
        logs = list(pool.map(lambda j: convert_tex_job(*j), jobs))
    for line in "\n".join(logs).splitlines():
        if "[T360" in line:
            print(line)
    for _, t360 in jobs:
        verify_t360(t360)
    print(f"[PHOTO][T360] verified {len(jobs)} photo .t360 (512x512 DXT1, 10 mips)")

    print(build_house_mesh().strip())
    for line in build_terrain_meshes():
        print(line.strip())

    changed = apply_to_level_file(DATA_DIR / "cordon_level.txt")
    print(f"[PHOTO][LEVEL] retargeted {changed} lines")

    if not args.no_sync:
        copied = sync_build()
        print(f"[PHOTO][SYNC] {len(copied)} files -> {BUILD_DATA}")
    print("[DONE] Photo texture pass complete.")
    return 0


if __name__ == "__main__":
    sys.exit(main())
