#!/usr/bin/env python3
"""
gen_cordon_1to1.py — Generate true 1:1 scale Cordon level (320m x 480m world)
matching the original S.T.A.L.K.E.R.: Shadow of Chernobyl reference video.

Coordinate convention (LH D3D9):
  +X = East, +Z = North, +Y = Up
  Exiting Sidorovich's bunker (-92.65, -18.0) heading East (+X) into Rookie Village
  puts +Z (North) on the player's LEFT -> Wolf (-63.2, -24.5) & campfire (-60.0, -24.5)
  stand cleanly on the LEFT side of Rookie Village street (Z = -32.0).

Stage C (graphics upgrade) adds solid=0 decor that costs no AABBs and no texture slots:
  - cordon_bush.m360 x57 along road shoulders / village / ATP / Elevator / railway
  - cordon_hill.m360 x15 around the perimeter (footprints outside the playable rectangle)
  - cordon_bunker_mound.m360 over Sidorovich's bunker (replaces the old flat earth slab)
"""

from __future__ import annotations

import math
import os
import struct
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
DATA_DIR = ROOT / "Stalker360_Native" / "Data"
OUT_LEVEL = DATA_DIR / "cordon_level.txt"


def fmt_box(cx, cy, cz, sx, sy, sz, rx, ry, rz, r, g, b, grain, tex, uvx, uvy, mat, emissive=0, solid=1):
    return (
        f"box  {cx:7.2f} {cy:5.2f} {cz:7.2f}  {sx:6.2f} {sy:5.2f} {sz:6.2f}  "
        f"{rx:5.1f} {ry:5.1f} {rz:5.1f}  {r:.2f} {g:.2f} {b:.2f} {grain:.1f}  "
        f"{tex:<8s} {uvx:5.1f} {uvy:4.1f} {mat:<8s} {emissive} {solid}"
    )


def fmt_mesh(path, x, y, z, rx, ry, rz, scale, tex, solid, mat):
    return (
        f"mesh {path} {x:7.2f} {y:5.2f} {z:7.2f}  "
        f"{rx:5.1f} {ry:5.1f} {rz:5.1f}  {scale:4.2f} {tex}  {solid} {mat}"
    )


def fmt_col(cx, cy, cz, sx, sy, sz, mat):
    return f"col  {cx:7.2f} {cy:5.2f} {cz:7.2f}  {sx:6.2f} {sy:5.2f} {sz:6.2f} {mat}"


def apply_photo_textures(lines):
    """Photo texture pass (Scripts/apply_photo_textures.py, idempotent): highway -> asphalt,
    dirt/paths/embankment -> trail, wooden boxes -> planks, hills/mound -> ground_mud_leaves.t360,
    tints lifted to near white. Keeps a regenerated level in sync with the photo .t360 assets."""
    import importlib.util

    path = Path(__file__).resolve().parent / "apply_photo_textures.py"
    spec = importlib.util.spec_from_file_location("apply_photo_textures", path)
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod.retarget_level_lines(lines)


# ---------------------------------------------------------------------------
# Stage C decor (all solid=0 -> no AABBs; bushes reuse pine_tree.t360 -> no extra texture slots;
# hills + bunker mound use the tiled ground_mud_leaves.t360 photo)
# ---------------------------------------------------------------------------
PINE_TEX = "Assets/pine_tree.t360"
MUD_TEX = "Assets/ground_mud_leaves.t360"
BUSH_MESH = "Assets/cordon_bush.m360"
HILL_MESH = "Assets/cordon_hill.m360"
MOUND_MESH = "Assets/cordon_bunker_mound.m360"

# Decorative bushes (x, z): road shoulders, Rookie Village, ATP, Elevator, railway embankment.
# Checked by validate(): clear of solids, NPC / item / anomaly keep-outs and the asphalt lane.
BUSH_SPOTS = [
    # Rookie Village & bunker surroundings (spawn view looks north over the first ones)
    (-88.5, -9.5), (-84.0, -6.0), (-88.0, 0.5), (-92.5, -27.5), (-97.5, -33.0),
    (-80.0, -36.8), (-82.0, -22.5), (-75.5, -13.0), (-61.0, -12.5), (-43.5, -12.0),
    (-30.0, -14.5), (-77.5, -48.5), (-63.0, -49.0), (-48.5, -56.5), (-36.0, -55.0),
    (-64.5, -40.0), (-47.0, -25.5), (-33.0, -22.0), (-22.0, -24.5), (-20.0, -40.5),
    (-68.0, -58.5),
    # Highway shoulders (asphalt lane X = 14..22 stays clear, poles at X = 23)
    (10.5, -52.0), (25.8, -44.0), (11.0, -30.0), (25.5, -8.0), (9.5, 10.0), (26.8, 18.5),
    (8.0, 40.0), (27.5, 44.0), (9.0, 72.0), (26.5, 70.0), (7.5, 104.0), (26.2, 126.0),
    (9.0, 152.0), (27.0, 168.0), (12.5, 176.0), (9.5, 196.0), (28.0, 190.0), (9.0, 232.0),
    (27.5, 228.0),
    # East ATP
    (58.0, 12.0), (57.5, 44.0), (77.0, 8.0), (95.5, 20.0), (72.0, 49.0), (52.0, 20.0),
    # Elevator
    (-38.0, 134.0), (-21.0, 128.0), (-40.0, 158.0), (-9.0, 176.0), (6.0, 144.0),
    # Railway embankment feet
    (-66.0, 236.0), (-12.0, 236.5), (48.0, 236.0), (-70.0, 260.5), (-16.0, 261.0), (58.0, 261.5),
]

# Perimeter hills (x, z, yaw, scale): relief horizon on all four sides. Footprints stay
# outside the playable rectangle (colliders at |X| = 142, Z = -100 / 326).
HILL_SPOTS = [
    (-118.0, -136.0, 4.0, 1.50), (-10.0, -133.0, -6.0, 1.45), (98.0, -136.0, 178.0, 1.50),     # South
    (-176.0, -82.0, 94.0, 1.55), (-178.0, 4.0, 86.0, 1.60), (-176.0, 90.0, 272.0, 1.50),
    (-178.0, 176.0, 88.0, 1.60), (-176.0, 262.0, 268.0, 1.55),                                 # West
    (176.0, -84.0, 266.0, 1.50), (178.0, 16.0, 94.0, 1.60), (176.0, 116.0, 272.0, 1.50),
    (178.0, 216.0, 86.0, 1.60),                                                               # East
    (-118.0, 362.0, 184.0, 1.50), (-8.0, 360.0, -4.0, 1.50), (102.0, 363.0, 176.0, 1.55),     # North
]
# Which side each hill must stay behind (collider line it is validated against)
HILL_SIDE = ["S", "S", "S"] + ["W"] * 5 + ["E"] * 4 + ["N"] * 3

# Playable rectangle bounded by the invisible perimeter colliders
PLAY_MIN_X, PLAY_MAX_X, PLAY_MIN_Z, PLAY_MAX_Z = -142.0, 142.0, -100.0, 326.0

# Sidorovich's bunker: earth mound replaces the old flat earth slab. Mesh pivot is the
# trader spot itself; the hood over the corridor lintel never drops below 2.725 m.
MOUND_POS = (-92.65, 0.0, -18.0)


def bush_yaw(i: int) -> float:
    return float((i * 137 + 41) % 360)


def bush_scale(i: int) -> float:
    return 0.90 + ((i * 53) % 7) * 0.07  # 0.90 .. 1.32


def fmt_enemy(kind, pat, x, y, z, yaw, hp):
    return f"enemy  {kind:<6s} {pat}  {x:7.2f} {y:4.1f} {z:7.2f}  {yaw:8.5f}  {hp:4.1f}"


def build_lines() -> list[str]:
    L: list[str] = []
    L.append("# Stalker360_Native - TRUE 1:1 Scale Cordon Layout (matches original SoC video)")
    L.append("# Generated by Scripts/gen_cordon_1to1.py (320m x 480m world, UTF-8 without BOM)")
    L.append("")
    L.append("player_spawn  -86.00 1.70 -18.00")
    L.append("bunker_lamp   -92.40 2.25 -18.00")
    L.append("campfire      -60.00 0.85 -24.50")
    L.append("")

    # 1. Main Asphalt Highway (X = 18.0, W = 8.0m, Z = -80..+320 -> 400m long!)
    L.append("# 1. Main Asphalt Highway (X=18.0, W=8.0m, 400m long)")
    L.append(fmt_box(18.0, 0.04, 120.0, 8.0, 0.06, 400.0, 0, 0, 0, 0.72, 0.74, 0.70, 0.5, "concrete", 2.0, 80.0, "concrete", 0, 0))
    # Subtle dirt shoulders near Elevator & Bridge
    L.append(fmt_box(11.5, 0.02, 165.0, 5.0, 0.04, 150.0, 0, 0, 0, 0.54, 0.48, 0.38, 0.8, "ground", 2.0, 32.0, "ground", 0, 0))
    L.append(fmt_box(24.5, 0.02, 165.0, 5.0, 0.04, 150.0, 0, 0, 0, 0.54, 0.48, 0.38, 0.8, "ground", 2.0, 32.0, "ground", 0, 0))
    L.append("")

    # 2. Sidorovich's Bunker in West Hill (-92.65, -18.0)
    L.append("# 2. Sidorovich's Bunker in West Hill (-92.65, -18.0)")
    L.append(fmt_box(-97.5, 1.35, -18.0, 7.6, 2.7, 6.6, 0, 0, 0, 0.84, 0.86, 0.82, 0.6, "concrete", 2.5, 1.0, "concrete", 0, 1))
    # Earthen mound over the bunker (Stage C mesh replaces the old flat earth slab; solid=0, pivot = trader spot)
    L.append(fmt_mesh(MOUND_MESH, MOUND_POS[0], MOUND_POS[1], MOUND_POS[2], 0, 0, 0, 1.0, MUD_TEX, 0, "ground"))
    L.append(fmt_box(-92.1, 1.20, -16.55, 3.6, 2.4, 0.45, 0, 0, 0, 0.84, 0.86, 0.82, 0.5, "concrete", 1.5, 1.0, "concrete", 0, 1))
    L.append(fmt_box(-92.1, 1.20, -19.45, 3.6, 2.4, 0.45, 0, 0, 0, 0.84, 0.86, 0.82, 0.5, "concrete", 1.5, 1.0, "concrete", 0, 1))
    L.append(fmt_box(-92.3, 2.55, -18.0, 3.8, 0.35, 3.35, 0, 0, 0, 0.78, 0.80, 0.76, 0.5, "concrete", 1.5, 1.5, "concrete", 0, 0))
    L.append(fmt_box(-93.65, 1.15, -18.0, 0.26, 2.15, 1.65, 0, 0, 0, 0.88, 0.80, 0.76, 0.5, "metal", 1.0, 1.0, "metal", 0, 1))
    L.append(fmt_box(-92.40, 2.30, -18.0, 0.24, 0.18, 0.24, 0, 0, 0, 1.00, 0.78, 0.40, 0.0, "white", 1.0, 1.0, "metal", 1, 0))
    L.append(fmt_mesh("Assets/cordon_crate.m360", -89.8, 0.0, -20.5, 0, 14, 0, 1.0, "Assets/crate_wood.t360", 1, "wood"))
    L.append(fmt_mesh("Assets/cordon_barrel.m360", -89.6, 0.0, -15.4, 0, 32, 0, 1.0, "Assets/barrel_rust.t360", 1, "metal"))
    L.append("")

    # 3. Rookie Village (X=-82..-22, Z=-52..-10) + 40m dirt exit road to highway (X=14..22)
    L.append("# 3. Rookie Village (Wolf & Campfire on LEFT / North side when walking East from bunker)")
    # Bunker path -> village street -> exit road to highway
    L.append(fmt_box(-76.0, 0.02, -24.5, 18.0, 0.04, 6.0, 0, 32, 0, 0.58, 0.52, 0.42, 0.8, "ground", 5.0, 2.0, "ground", 0, 0))
    L.append(fmt_box(-56.0, 0.03, -32.0, 56.0, 0.05, 8.2, 0, 0, 0, 0.56, 0.50, 0.41, 0.8, "ground", 16.0, 2.4, "ground", 0, 0))
    L.append(fmt_box(-7.0, 0.03, -32.0, 44.0, 0.05, 7.6, 0, 0, 0, 0.56, 0.50, 0.41, 0.8, "ground", 12.0, 2.2, "ground", 0, 0))
    # Campfire courtyard pad (North / LEFT side of street)
    L.append(fmt_box(-60.0, 0.03, -24.5, 9.5, 0.06, 6.4, 0, 0, 0, 0.62, 0.56, 0.46, 0.7, "ground", 3.5, 2.2, "ground", 0, 0))
    L.append(fmt_box(-60.0, 0.14, -24.5, 0.55, 0.18, 0.55, 0, 18, 0, 1.00, 0.48, 0.12, 0.0, "white", 1.0, 1.0, "wood", 1, 0))
    L.append(fmt_mesh("Assets/cordon_campfire.m360", -60.0, 0.06, -24.5, 0, 15, 0, 1.0, "Assets/cordon_props_atlas.t360", 0, "wood"))
    # 4 benches around campfire (clear of Wolf at (-63.2, -24.5))
    L.append(fmt_box(-57.95, 0.19, -24.05, 1.65, 0.38, 0.34, 0, 108, 0, 0.58, 0.47, 0.36, 0.5, "wood", 1.4, 0.4, "wood", 0, 1))
    L.append(fmt_box(-60.53, 0.19, -23.10, 1.55, 0.38, 0.34, 0, 195, 0, 0.58, 0.47, 0.36, 0.5, "wood", 1.4, 0.4, "wood", 0, 1))
    L.append(fmt_box(-61.85, 0.19, -25.10, 1.55, 0.38, 0.34, 0, 285, 0, 0.58, 0.47, 0.36, 0.5, "wood", 1.4, 0.4, "wood", 0, 1))
    L.append(fmt_box(-59.35, 0.19, -25.95, 1.55, 0.38, 0.34, 0, 375, 0, 0.58, 0.47, 0.36, 0.5, "wood", 1.4, 0.4, "wood", 0, 1))
    # Brick root-cellar ("podval") beside campfire courtyard (matches video 00:16)
    L.append(fmt_box(-55.2, 0.90, -20.5, 2.2, 1.8, 2.8, 0, 0, 0, 0.82, 0.64, 0.56, 0.6, "brick", 1.4, 1.0, "brick", 0, 1))
    L.append(fmt_box(-55.2, 1.82, -20.5, 2.4, 0.22, 3.0, 14, 0, 0, 0.66, 0.68, 0.64, 0.6, "concrete", 1.4, 1.4, "concrete", 0, 0))
    L.append(fmt_box(-55.2, 0.76, -21.92, 1.1, 1.48, 0.14, 0, 0, 0, 0.10, 0.10, 0.12, 0.1, "white", 1.0, 1.0, "concrete", 0, 0))
    # 6 village houses in 2 spacious rows flanking street Z=-32.0 (porch faces street)
    # North row (LEFT side): houses at X=-71, -48, -37
    for hx in (-71.0, -48.0, -37.0):
        L.append(fmt_mesh("Assets/cordon_house.m360", hx, 0.0, -17.5, 0, 0, 0, 1.05, "Assets/house_village.t360", 0, "wood"))
        L.append(fmt_col(hx, 1.4, -17.5, 5.9, 2.8, 4.6, "wood"))
    # South row (RIGHT side): houses at X=-72, -56, -40
    for hx in (-72.0, -56.0, -40.0):
        L.append(fmt_mesh("Assets/cordon_house.m360", hx, 0.0, -44.5, 0, 180, 0, 1.05, "Assets/house_village.t360", 0, "wood"))
        L.append(fmt_col(hx, 1.4, -44.5, 5.9, 2.8, 4.6, "wood"))
    # Blue-and-white Soviet PAZ bus on north side of village exit road (matches video 01:05)
    L.append(fmt_box(-28.0, 0.92, -24.0, 6.0, 1.30, 2.25, 0, 0, 0, 0.86, 0.88, 0.86, 0.2, "metal", 2.0, 0.8, "metal", 0, 1))
    L.append(fmt_box(-28.0, 1.65, -24.0, 5.8, 0.65, 2.28, 0, 0, 0, 0.28, 0.54, 0.72, 0.2, "metal", 2.0, 0.5, "metal", 0, 0))
    L.append(fmt_box(-28.0, 2.22, -24.0, 5.9, 0.56, 2.22, 0, 0, 0, 0.86, 0.88, 0.86, 0.2, "metal", 2.0, 0.5, "metal", 0, 0))
    L.append(fmt_box(-28.0, 0.34, -24.0, 4.6, 0.64, 2.36, 0, 0, 0, 0.16, 0.16, 0.16, 0.5, "concrete", 1.2, 0.5, "concrete", 0, 0))
    # Village street lantern pole + village props
    L.append(fmt_box(-52.5, 2.35, -26.5, 0.22, 4.7, 0.22, 0, 0, 0, 0.38, 0.30, 0.23, 0.6, "wood", 0.3, 2.2, "wood", 0, 1))
    L.append(fmt_box(-52.5, 4.35, -27.2, 0.26, 0.16, 0.26, 0, 0, 0, 1.00, 0.80, 0.42, 0.0, "white", 1.0, 1.0, "metal", 1, 0))
    L.append(fmt_mesh("Assets/cordon_crate.m360", -65.5, 0.0, -21.8, 0, 22, 0, 1.0, "Assets/crate_wood.t360", 1, "wood"))
    L.append(fmt_mesh("Assets/cordon_barrel.m360", -57.2, 0.06, -21.5, 0, -40, 0, 1.0, "Assets/barrel_rust.t360", 1, "metal"))
    L.append(fmt_mesh("Assets/cordon_barrel.m360", -44.2, 0.0, -37.2, 0, 18, 0, 1.0, "Assets/barrel_rust.t360", 1, "metal"))
    L.append(fmt_mesh("Assets/cordon_crate.m360", -67.8, 0.0, -37.8, 0, -15, 0, 1.0, "Assets/crate_wood.t360", 1, "wood"))
    # PO-2 concrete fences framing village road & south side
    for fx in (-74.0, -66.0, -58.0, -50.0, -42.0, -34.0):
        L.append(fmt_mesh("Assets/cordon_fence.m360", fx, 0.0, -50.5, 0, 0, 0.5 if fx % 16 else -0.8, 1.05, "Assets/cordon_props_atlas.t360", 0, "concrete"))
    L.append(fmt_col(-54.0, 0.9, -50.5, 48.0, 1.8, 0.35, "concrete"))
    L.append("")

    # 4. East ATP Complex ("Avtokooperativ Lokomotiv") at (77.0, 28.0) — 40m off the highway!
    L.append("# 4. East ATP Complex (X=62..92, Z=14..42; 40m dirt road from highway Z=28.0)")
    L.append(fmt_box(42.0, 0.02, 28.0, 41.0, 0.04, 6.4, 0, 0, 0, 0.54, 0.48, 0.38, 0.8, "ground", 12.0, 2.0, "ground", 0, 0))
    L.append(fmt_box(77.0, 0.04, 28.0, 30.0, 0.08, 28.0, 0, 0, 0, 0.66, 0.68, 0.64, 0.6, "concrete", 8.0, 7.5, "concrete", 0, 0))
    # West gatehouse walls (X=62.4, wide 5.6m entrance Z=25.2..30.8) + archway lintel
    L.append(fmt_box(62.4, 1.80, 19.6, 0.45, 3.6, 11.2, 0, 0, 0, 0.88, 0.82, 0.78, 0.6, "brick", 3.5, 1.5, "brick", 0, 1))
    L.append(fmt_box(62.4, 1.80, 36.4, 0.45, 3.6, 11.2, 0, 0, 0, 0.88, 0.82, 0.78, 0.6, "brick", 3.5, 1.5, "brick", 0, 1))
    L.append(fmt_box(62.4, 3.95, 28.0, 0.60, 1.0, 6.2, 0, 0, 0, 0.80, 0.78, 0.72, 0.6, "concrete", 2.2, 0.5, "concrete", 0, 0))
    # South 2-story brick main building (Z=14..21, X=63..91, doorway X=78.0..81.5)
    L.append(fmt_box(77.0, 2.6, 14.0, 28.0, 5.2, 0.45, 0, 0, 0, 0.86, 0.74, 0.66, 0.6, "brick", 8.0, 2.2, "brick", 0, 1))
    L.append(fmt_box(91.0, 2.6, 17.5, 0.45, 5.2, 7.4, 0, 0, 0, 0.86, 0.74, 0.66, 0.6, "brick", 2.4, 2.2, "brick", 0, 1))
    L.append(fmt_box(70.5, 2.6, 21.0, 15.0, 5.2, 0.45, 0, 0, 0, 0.86, 0.74, 0.66, 0.6, "brick", 4.5, 2.2, "brick", 0, 1))
    L.append(fmt_box(86.25, 2.6, 21.0, 9.5, 5.2, 0.45, 0, 0, 0, 0.86, 0.74, 0.66, 0.6, "brick", 3.0, 2.2, "brick", 0, 1))
    L.append(fmt_box(79.75, 4.3, 21.0, 3.8, 1.8, 0.45, 0, 0, 0, 0.86, 0.74, 0.66, 0.6, "brick", 1.5, 0.8, "brick", 0, 0))
    L.append(fmt_box(77.0, 5.35, 17.5, 29.0, 0.24, 8.2, 6, 0, 0, 0.64, 0.56, 0.52, 0.7, "metal", 8.0, 2.8, "metal", 0, 0))
    # Interior warm campfire barrel & Nimble's flash drive crate at (79.5, 0.14, 17.5)
    L.append(fmt_box(82.5, 0.14, 17.5, 0.75, 0.26, 0.75, 0, 20, 0, 1.00, 0.50, 0.14, 0.0, "white", 1.0, 1.0, "wood", 1, 0))
    L.append(fmt_mesh("Assets/cordon_crate.m360", 79.5, 0.14, 17.5, 0, 28, 0, 0.95, "Assets/crate_wood.t360", 1, "wood"))
    # North brick garage bays (Z=36..42, X=63..90)
    L.append(fmt_box(76.5, 2.1, 42.0, 27.0, 4.2, 0.45, 0, 0, 0, 0.84, 0.76, 0.70, 0.6, "brick", 8.0, 1.8, "brick", 0, 1))
    L.append(fmt_box(90.0, 2.1, 39.0, 0.45, 4.2, 6.4, 0, 0, 0, 0.84, 0.76, 0.70, 0.6, "brick", 2.2, 1.8, "brick", 0, 1))
    L.append(fmt_box(63.0, 2.1, 39.0, 0.45, 4.2, 6.4, 0, 0, 0, 0.84, 0.76, 0.70, 0.6, "brick", 2.2, 1.8, "brick", 0, 1))
    L.append(fmt_box(76.5, 4.35, 39.0, 28.0, 0.24, 7.2, -7, 0, 0, 0.66, 0.58, 0.52, 0.7, "metal", 8.0, 2.4, "metal", 0, 0))
    # East back courtyard wall
    L.append(fmt_box(91.5, 1.8, 28.5, 0.45, 3.6, 15.6, 0, 0, 0, 0.86, 0.78, 0.72, 0.6, "brick", 5.2, 1.5, "brick", 0, 1))
    # ZIL-130 truck parked inside East ATP gate (matches video 06:15)
    L.append(fmt_mesh("Assets/cordon_truck.m360", 70.5, 0.0, 28.5, 0, -72, 0, 1.0, "Assets/truck_rust.t360", 0, "metal"))
    L.append(fmt_col(70.5, 1.1, 28.5, 4.8, 2.2, 2.2, "metal"))
    # East ATP turnoff wooden poles
    L.append(fmt_box(38.0, 2.35, 24.0, 0.22, 4.7, 0.22, 0, 0, 0, 0.38, 0.30, 0.23, 0.6, "wood", 0.3, 2.2, "wood", 0, 1))
    L.append(fmt_box(52.0, 2.35, 32.0, 0.22, 4.7, 0.22, 0, 0, 0, 0.38, 0.30, 0.23, 0.6, "wood", 0.3, 2.2, "wood", 0, 1))
    L.append("")

    # 5. Concrete Power Poles along East Highway Shoulder (X=23.0, every 36m)
    L.append("# 5. Highway Concrete Power Poles (X=23.0, Z=-60..+300)")
    for pz in (-60.0, -24.0, 12.0, 48.0, 84.0, 120.0, 156.0, 192.0, 228.0, 264.0, 300.0):
        L.append(fmt_mesh("Assets/cordon_pole.m360", 23.0, 0.0, pz, 0, 0, 0, 1.0, "Assets/cordon_props_atlas.t360", 0, "concrete"))
        L.append(fmt_col(23.0, 2.6, pz, 0.36, 5.2, 0.36, "concrete"))
        L.append(fmt_box(22.15, 4.24, pz, 0.24, 0.14, 0.20, 0, 0, 0, 1.00, 0.80, 0.42, 0.0, "white", 1.0, 1.0, "metal", 1, 0))
    L.append("")

    # 6. Road Bridge Striped Guardrails (Z=68..92) & White UAZ "Bukhanka" Van
    L.append("# 6. Road Bridge Guardrails (black/white stripes, Z=68..92) & White Bukhanka")
    for idx in range(6):
        gz = 70.0 + idx * 4.0
        col_v = 0.90 if (idx % 2 == 0) else 0.16
        L.append(fmt_box(13.8, 0.40, gz, 0.24, 0.80, 4.0, 0, 0, 0, col_v, col_v, col_v, 0.2, "concrete", 1.2, 0.5, "concrete", 0, 1))
        L.append(fmt_box(22.2, 0.40, gz, 0.24, 0.80, 4.0, 0, 0, 0, col_v, col_v, col_v, 0.2, "concrete", 1.2, 0.5, "concrete", 0, 1))
    L.append(fmt_box(31.0, 0.98, 78.0, 1.9, 1.45, 4.1, 0, 18, 0, 0.86, 0.86, 0.82, 0.3, "metal", 1.4, 1.0, "metal", 0, 1))
    L.append(fmt_box(31.0, 1.38, 78.0, 1.94, 0.48, 3.6, 0, 18, 0, 0.18, 0.22, 0.24, 0.1, "white", 1.0, 1.0, "metal", 0, 0))
    L.append(fmt_box(31.0, 0.32, 78.0, 2.02, 0.64, 3.1, 0, 18, 0, 0.16, 0.16, 0.16, 0.5, "concrete", 1.0, 0.5, "concrete", 0, 0))
    L.append("")

    # 7. Elevator Complex (West side Z=138..170) & Soviet Bus Stop (East shoulder)
    L.append("# 7. Elevator Complex (West of highway, Z=138..170) & Soviet Bus Stop (East)")
    # Whitewashed brick mill garage (open East doorway facing road)
    L.append(fmt_box(-24.0, 2.3, 145.0, 0.45, 4.6, 14.0, 0, 0, 0, 0.84, 0.84, 0.80, 0.6, "concrete", 4.0, 1.8, "concrete", 0, 1))
    L.append(fmt_box(-15.0, 2.3, 138.0, 18.0, 4.6, 0.45, 0, 0, 0, 0.84, 0.84, 0.80, 0.6, "concrete", 5.5, 1.8, "concrete", 0, 1))
    L.append(fmt_box(-15.0, 2.3, 152.0, 18.0, 4.6, 0.45, 0, 0, 0, 0.84, 0.84, 0.80, 0.6, "concrete", 5.5, 1.8, "concrete", 0, 1))
    L.append(fmt_box(-15.0, 4.75, 145.0, 19.0, 0.24, 15.0, 5, 0, 0, 0.66, 0.62, 0.58, 0.7, "metal", 5.8, 4.5, "metal", 0, 0))
    # Tall Grain Hopper Tower (9.5m tall!)
    L.append(fmt_box(-14.0, 2.2, 164.0, 11.5, 4.4, 11.5, 0, 0, 0, 0.80, 0.76, 0.70, 0.6, "concrete", 3.8, 1.8, "concrete", 0, 1))
    L.append(fmt_box(-14.0, 6.8, 164.0, 11.8, 4.8, 11.8, 0, 0, 0, 0.76, 0.72, 0.66, 0.6, "metal", 3.8, 1.8, "metal", 0, 0))
    L.append(fmt_box(-14.0, 9.4, 164.0, 12.6, 0.26, 12.6, 0, 0, 10, 0.60, 0.56, 0.52, 0.7, "metal", 4.0, 4.0, "metal", 0, 0))
    # Abandoned ZIL-130 in Elevator yard
    L.append(fmt_mesh("Assets/cordon_truck.m360", -1.5, 0.0, 154.0, 0, 18, 0, 1.0, "Assets/truck_rust.t360", 0, "metal"))
    L.append(fmt_col(-1.5, 1.1, 154.0, 2.2, 2.2, 5.0, "metal"))
    # Soviet concrete Bus Stop across highway on East shoulder (27.5, 148.0)
    L.append(fmt_box(28.8, 1.35, 148.0, 0.28, 2.7, 6.2, 0, 0, 0, 0.78, 0.80, 0.76, 0.6, "concrete", 2.4, 1.2, "concrete", 0, 1))
    L.append(fmt_box(27.3, 1.35, 145.0, 3.0, 2.7, 0.28, 0, 0, 0, 0.78, 0.80, 0.76, 0.6, "concrete", 1.4, 1.2, "concrete", 0, 1))
    L.append(fmt_box(27.3, 1.35, 151.0, 3.0, 2.7, 0.28, 0, 0, 0, 0.78, 0.80, 0.76, 0.6, "concrete", 1.4, 1.2, "concrete", 0, 1))
    L.append(fmt_box(27.3, 2.82, 148.0, 3.6, 0.24, 7.0, 0, 0, -5, 0.70, 0.72, 0.68, 0.6, "concrete", 1.6, 2.6, "concrete", 0, 0))
    L.append(fmt_box(28.2, 0.42, 148.0, 0.48, 0.38, 4.4, 0, 0, 0, 0.48, 0.38, 0.28, 0.5, "wood", 1.8, 0.4, "wood", 0, 1))
    L.append("")

    # 8. Railway Embankment (Z=248.0, H=5.2m), Collapsed Truss Bridge & Bypass Tunnel
    L.append("# 8. Railway Embankment (Z=248.0, H=5.2m), Collapsed Bridge & West Bypass Tunnel (-42.0, 248.0)")
    # 3 embankment earth mounds spanning X in [-140, +140]:
    # Far-West [-140, -45.5], Mid-West [-38.5, 8.0], East [28.0, 140.0]
    for cx, w in ((-92.75, 94.5), (-15.25, 46.5), (84.0, 112.0)):
        L.append(fmt_box(cx, 2.6, 248.0, w, 5.2, 8.4, 0, 0, 0, 0.46, 0.42, 0.34, 0.8, "ground", w * 0.2, 2.0, "ground", 0, 0))
        L.append(fmt_box(cx, 2.1, 241.8, w, 0.7, 7.8, -38, 0, 0, 0.42, 0.44, 0.32, 0.8, "ground", w * 0.2, 2.2, "ground", 0, 0))
        L.append(fmt_box(cx, 2.1, 254.2, w, 0.7, 7.8, 38, 0, 0, 0.42, 0.44, 0.32, 0.8, "ground", w * 0.2, 2.2, "ground", 0, 0))
        L.append(fmt_col(cx, 2.6, 248.0, w, 5.2, 10.6, "ground"))
    # West Anomaly Bypass Culvert Tunnel (centered at -42.0, 248.0; clear 6.0m x 3.4m opening)
    L.append(fmt_box(-42.0, 0.03, 248.0, 6.8, 0.06, 12.6, 0, 0, 0, 0.58, 0.58, 0.56, 0.7, "concrete", 2.0, 3.6, "concrete", 0, 0))
    L.append(fmt_box(-45.25, 1.80, 248.0, 0.50, 3.6, 12.2, 0, 0, 0, 0.68, 0.70, 0.66, 0.6, "concrete", 3.4, 1.4, "concrete", 0, 1))
    L.append(fmt_box(-38.75, 1.80, 248.0, 0.50, 3.6, 12.2, 0, 0, 0, 0.68, 0.70, 0.66, 0.6, "concrete", 3.4, 1.4, "concrete", 0, 1))
    L.append(fmt_box(-42.0, 3.60, 248.0, 7.2, 0.50, 12.2, 0, 0, 0, 0.64, 0.66, 0.62, 0.6, "concrete", 2.4, 3.6, "concrete", 0, 0))
    L.append(fmt_box(-42.0, 4.55, 248.0, 7.2, 1.35, 8.6, 0, 0, 0, 0.46, 0.42, 0.34, 0.8, "ground", 2.4, 2.2, "ground", 0, 0))
    L.append(fmt_box(-42.0, 3.20, 248.0, 0.28, 0.16, 0.28, 0, 0, 0, 1.00, 0.76, 0.38, 0.0, "white", 1.0, 1.0, "metal", 1, 0))
    # Continuous steel rails across entire embankment (Y=5.28)
    L.append(fmt_box(0.0, 5.28, 247.0, 280.0, 0.14, 0.16, 0, 0, 0, 0.44, 0.38, 0.34, 0.5, "metal", 50.0, 0.3, "metal", 0, 0))
    L.append(fmt_box(0.0, 5.28, 249.0, 280.0, 0.14, 0.16, 0, 0, 0, 0.44, 0.38, 0.34, 0.5, "metal", 50.0, 0.3, "metal", 0, 0))
    for tx in range(-120, 121, 16):
        L.append(fmt_box(float(tx), 5.22, 248.0, 0.42, 0.12, 3.0, 0, 0, 0, 0.36, 0.28, 0.20, 0.6, "wood", 0.4, 1.2, "wood", 0, 0))
    # Collapsed Steel-Truss Railway Bridge piers (X=8.5 & 27.5)
    L.append(fmt_box(8.5, 2.6, 248.0, 2.0, 5.2, 8.2, 0, 0, 0, 0.74, 0.76, 0.72, 0.6, "concrete", 1.4, 2.2, "concrete", 0, 1))
    L.append(fmt_box(27.5, 2.6, 248.0, 2.0, 5.2, 8.2, 0, 0, 0, 0.74, 0.76, 0.72, 0.6, "concrete", 1.4, 2.2, "concrete", 0, 1))
    # West intact span + steel truss upper chords & vertical struts (V-gap around X=18.0)
    L.append(fmt_box(12.2, 5.05, 248.0, 9.2, 0.50, 7.2, 0, 0, 0, 0.66, 0.68, 0.64, 0.6, "concrete", 3.2, 2.2, "concrete", 0, 0))
    L.append(fmt_box(12.2, 7.65, 244.6, 9.2, 0.30, 0.30, 0, 0, 0, 0.46, 0.36, 0.30, 0.6, "metal", 3.2, 0.3, "metal", 0, 0))
    L.append(fmt_box(12.2, 7.65, 251.4, 9.2, 0.30, 0.30, 0, 0, 0, 0.46, 0.36, 0.30, 0.6, "metal", 3.2, 0.3, "metal", 0, 0))
    for sx in (8.6, 16.0):
        L.append(fmt_box(sx, 6.35, 244.6, 0.30, 2.6, 0.30, 0, 0, 0, 0.46, 0.36, 0.30, 0.6, "metal", 0.3, 1.4, "metal", 0, 0))
        L.append(fmt_box(sx, 6.35, 251.4, 0.30, 2.6, 0.30, 0, 0, 0, 0.46, 0.36, 0.30, 0.6, "metal", 0.3, 1.4, "metal", 0, 0))
    # Collapsed tilted East span + hanging derailed railcar + 2 freight cars on embankment
    L.append(fmt_box(22.5, 3.05, 247.5, 9.4, 0.48, 6.6, 5, 0, -24, 0.62, 0.64, 0.60, 0.7, "concrete", 3.2, 2.0, "concrete", 0, 0))
    L.append(fmt_box(22.5, 5.45, 244.3, 9.4, 0.28, 0.28, 5, 0, -24, 0.48, 0.36, 0.30, 0.6, "metal", 3.2, 0.3, "metal", 0, 0))
    L.append(fmt_box(21.5, 4.10, 247.4, 9.6, 2.45, 2.85, 0, 0, -26, 0.54, 0.42, 0.36, 0.6, "metal", 3.0, 1.0, "metal", 0, 0))
    L.append(fmt_box(-4.0, 6.50, 248.0, 10.5, 2.55, 2.95, 0, 0, 0, 0.58, 0.46, 0.40, 0.6, "metal", 3.4, 1.0, "metal", 0, 0))
    L.append(fmt_box(40.0, 6.50, 248.0, 10.5, 2.55, 2.95, 0, 0, 0, 0.50, 0.48, 0.42, 0.6, "metal", 3.4, 1.0, "metal", 0, 0))
    # Military checkpoint guard booth, warm lamps, campfire barrel & FBS cover under bridge
    L.append(fmt_box(11.5, 1.25, 241.0, 2.2, 2.5, 2.4, 0, 0, 0, 0.66, 0.68, 0.56, 0.6, "wood", 1.2, 1.2, "wood", 0, 1))
    L.append(fmt_box(11.5, 2.65, 241.0, 2.9, 0.20, 3.0, 0, 0, 8, 0.64, 0.52, 0.46, 0.7, "metal", 1.6, 1.6, "metal", 0, 0))
    L.append(fmt_box(12.8, 2.75, 241.0, 0.28, 0.18, 0.28, 0, 0, 0, 1.00, 0.80, 0.42, 0.0, "white", 1.0, 1.0, "metal", 1, 0))
    L.append(fmt_box(18.0, 4.60, 246.5, 0.34, 0.18, 0.34, 0, 0, 0, 1.00, 0.82, 0.46, 0.0, "white", 1.0, 1.0, "metal", 1, 0))
    L.append(fmt_box(20.0, 0.16, 243.5, 0.68, 0.34, 0.68, 0, 15, 0, 1.00, 0.48, 0.12, 0.0, "white", 1.0, 1.0, "wood", 1, 0))
    for bx, bz, bry in ((14.2, 237.2, 8), (21.5, 239.8, -14), (14.8, 245.6, 10), (22.0, 253.0, -10), (25.5, 247.5, 22)):
        L.append(fmt_mesh("Assets/cordon_block.m360", bx, 0.0, bz, 0, bry, 0, 1.0, "Assets/concrete_fbs.t360", 1, "concrete"))
    L.append(fmt_mesh("Assets/cordon_barrel.m360", 11.4, 0.0, 238.5, 0, 15, 0, 1.0, "Assets/barrel_rust.t360", 1, "metal"))
    L.append(fmt_mesh("Assets/cordon_crate.m360", 12.6, 0.0, 243.4, 0, -22, 0, 1.0, "Assets/crate_wood.t360", 1, "wood"))
    L.append(fmt_mesh("Assets/cordon_barrel.m360", 24.4, 0.0, 243.2, 0, 42, 0, 1.0, "Assets/barrel_rust.t360", 1, "metal"))
    L.append(fmt_mesh("Assets/cordon_crate.m360", 24.2, 0.0, 252.5, 0, 18, 0, 1.0, "Assets/crate_wood.t360", 1, "wood"))
    # Approach PO-2 concrete fences flanking highway before checkpoint
    for side_x in (10.5, 25.5):
        L.append(fmt_mesh("Assets/cordon_fence.m360", side_x, 0.0, 214.0, 0, 90, 0.6, 1.0, "Assets/cordon_props_atlas.t360", 0, "concrete"))
        L.append(fmt_mesh("Assets/cordon_fence.m360", side_x, 0.0, 217.8, 0, 90, -0.8, 1.0, "Assets/cordon_props_atlas.t360", 0, "concrete"))
        L.append(fmt_col(side_x, 0.9, 215.9, 0.32, 1.8, 7.6, "concrete"))
    L.append("")

    # 9. Natural Pine Forest Framing (1:1 valley sightlines) & Invisible Perimeter Walls
    L.append("# 9. Pine Forest Framing & World Perimeter Colliders")
    trees = [
        # Around Rookie Village & West hill
        (-102, -38, 1.25), (-98, 2, 1.18), (-82, -62, 1.22), (-54, -64, 1.30), (-26, -62, 1.20),
        (-74, 4, 1.25), (-48, 8, 1.18), (-22, 10, 1.22), (-8, -4, 1.15), (-14, -52, 1.28),
        # Highway corridor & East meadow
        (6, -12, 1.12), (4, 34, 1.24), (42, -8, 1.22), (56, 4, 1.28), (104, 16, 1.30),
        (106, 40, 1.25), (46, 56, 1.22), (58, 92, 1.28), (2, 86, 1.18), (-18, 88, 1.24),
        # Around Elevator & approach to railway embankment
        (-42, 134, 1.30), (-46, 168, 1.24), (46, 138, 1.22), (58, 178, 1.30), (-28, 198, 1.20),
        (44, 214, 1.25), (-68, 224, 1.28), (74, 228, 1.32),
        # Behind railway embankment (North horizon)
        (-62, 276, 1.30), (-24, 278, 1.25), (6, 282, 1.28), (36, 276, 1.32), (68, 280, 1.26), (102, 272, 1.30),
    ]
    for i, (tx, tz, sc) in enumerate(trees):
        L.append(fmt_mesh("Assets/cordon_tree.m360", tx, 0.0, tz, 0, (i * 47) % 360, 0, sc, "Assets/pine_tree.t360", 0, "wood"))
    # Outer perimeter invisible colliders
    L.append(fmt_col(-142.0, 2.5, 115.0, 2.0, 5.0, 440.0, "ground"))
    L.append(fmt_col(142.0, 2.5, 115.0, 2.0, 5.0, 440.0, "ground"))
    L.append(fmt_col(0.0, 2.5, -100.0, 286.0, 5.0, 2.0, "ground"))
    L.append(fmt_col(0.0, 2.5, 326.0, 286.0, 5.0, 2.0, "ground"))
    L.append("")

    # 9b. Stage C: decorative bushes (solid=0, varied yaw/scale) & perimeter hills (solid=0)
    L.append("# 9b. Decorative Bushes (solid=0) & Perimeter Hills (solid=0, outside the playable zone)")
    for i, (bx, bz) in enumerate(BUSH_SPOTS):
        L.append(fmt_mesh(BUSH_MESH, bx, 0.0, bz, 0, bush_yaw(i), 0, bush_scale(i), PINE_TEX, 0, "wood"))
    for hx, hz, hyaw, hs in HILL_SPOTS:
        L.append(fmt_mesh(HILL_MESH, hx, 0.0, hz, 0, hyaw, 0, hs, MUD_TEX, 0, "ground"))
    L.append("")

    # 10. Enemies (11 total: 2 ATP bandits, 4 Military under bridge, 1 highway bandit, 4 blind dogs)
    L.append("# 10. Enemies (2 East-ATP bandits, 4 Military under bridge, 1 road bandit, 4 blind dogs)")
    L.append(fmt_enemy("bandit", 0, 81.50, 0.0, 25.50, -1.57080, 70.0))   # ATP #1
    L.append(fmt_enemy("bandit", 0, 73.00, 0.0, 32.50, -1.57080, 70.0))   # ATP #2
    L.append(fmt_enemy("dog",    1, 44.00, 0.0, -4.00,  2.75000, 35.0))   # East meadow dog
    L.append(fmt_enemy("dog",    1, 38.00, 0.0, 86.00,  3.45000, 35.0))   # Road bridge east slope dog
    L.append(fmt_enemy("bandit", 1, 15.00, 0.0, 134.00, 3.14159, 70.0))   # Elevator highway guard
    L.append(fmt_enemy("bandit", 0, 13.80, 0.0, 239.00, 3.14159, 85.0))   # Military #1
    L.append(fmt_enemy("bandit", 0, 22.20, 0.0, 242.00, 3.14159, 85.0))   # Military #2
    L.append(fmt_enemy("bandit", 1, 17.50, 0.0, 250.50, 3.14159, 85.0))   # Military #3
    L.append(fmt_enemy("bandit", 0, 22.50, 0.0, 256.00, 3.14159, 85.0))   # Military #4
    L.append(fmt_enemy("dog",    1, -24.00, 0.0, 182.00, 2.60000, 35.0))  # Field north of Elevator
    L.append(fmt_enemy("dog",    1, 36.00, 0.0, 198.00, 3.50000, 35.0))   # Field east of highway
    L.append("")
    # Photo .t360 pass (must stay last: only retargets box tokens/tints + hill/mound textures)
    L = apply_photo_textures(L)
    return L


def validate(lvl_path: Path):
    solids = []
    enemies = []
    n_box = n_mesh = n_col = all_aabbs = 0
    uniq_m, uniq_t, missing = set(), set(), []
    bushes, hills, mounds, trees = [], [], [], []
    for ln, raw in enumerate(lvl_path.read_text(encoding="utf-8").splitlines(), 1):
        line = raw.strip()
        if not line or line.startswith("#"):
            continue
        p = line.split()
        cmd = p[0]
        if cmd == "box":
            n_box += 1
            cx, cy, cz, sx, sy, sz = map(float, p[1:7])
            ry = float(p[8])
            if int(p[19]):
                all_aabbs += 1
                if cy + sy * 0.5 > 0.12:
                    rad = math.radians(ry)
                    c, s = abs(math.cos(rad)), abs(math.sin(rad))
                    hx, hz = 0.5 * (sx * c + sz * s), 0.5 * (sx * s + sz * c)
                    solids.append((f"box@{ln}", cx - hx, cx + hx, cz - hz, cz + hz))
        elif cmd == "col":
            n_col += 1
            all_aabbs += 1
            cx, cy, cz, sx, sy, sz = map(float, p[1:7])
            if cy + sy * 0.5 > 0.12:
                solids.append((f"col@{ln}", cx - sx * 0.5, cx + sx * 0.5, cz - sz * 0.5, cz + sz * 0.5))
        elif cmd == "mesh":
            n_mesh += 1
            m_rel, t_rel = p[1], p[9]
            uniq_m.add(m_rel)
            uniq_t.add(t_rel)
            stem = Path(m_rel).stem
            if stem == "cordon_bush":
                bushes.append((f"bush@{ln}", float(p[2]), float(p[4]), float(p[6]), float(p[8]), int(p[10])))
            elif stem == "cordon_hill":
                hills.append((f"hill@{ln}", float(p[2]), float(p[4]), float(p[6]), float(p[8]), int(p[10])))
            elif stem == "cordon_bunker_mound":
                mounds.append((f"mound@{ln}", float(p[2]), float(p[3]), float(p[4]), float(p[6]), float(p[8]), int(p[10])))
            elif stem == "cordon_tree":
                trees.append((float(p[2]), float(p[4]), float(p[8])))
            if not (DATA_DIR / m_rel).exists():
                missing.append(m_rel)
            if not (DATA_DIR / t_rel).exists():
                missing.append(t_rel)
            if int(p[10]):
                all_aabbs += 1
                cx, cz, scale = float(p[2]), float(p[4]), float(p[8])
                r = 0.55 * scale if "crate" in m_rel else 0.45 * scale
                if "block" in m_rel:
                    rad = math.radians(float(p[6]))
                    c, s = abs(math.cos(rad)), abs(math.sin(rad))
                    hx = 1.2 * scale * c + 0.35 * scale * s
                    hz = 1.2 * scale * s + 0.35 * scale * c
                    solids.append((f"mesh(block)@{ln}", cx - hx, cx + hx, cz - hz, cz + hz))
                else:
                    solids.append((f"mesh({Path(m_rel).stem})@{ln}", cx - r, cx + r, cz - r, cz + r))
        elif cmd == "enemy":
            enemies.append((p[1], int(p[2]), float(p[3]), float(p[5]), float(p[7])))

    sz = lvl_path.stat().st_size
    print(f"[1:1 STATS] size={sz} B ({sz/1024:.2f} KB) | boxes={n_box} meshes={n_mesh} cols={n_col} enemies={len(enemies)} AABBs={all_aabbs}/512")
    print(f"[1:1 ASSETS] unique .m360={len(uniq_m)}/64 | unique .t360={len(uniq_t)}/48 | missing={missing}")
    assert sz < 131072 and n_box <= 512 and n_mesh <= 256 and n_col <= 256 and all_aabbs <= 450 and not missing
    assert len(uniq_m) <= 64 and len(uniq_t) <= 48

    # ATP quest count check
    atp_b = [e for e in enemies if e[0] == "bandit" and math.hypot(e[2] - 77.0, e[3] - 28.0) <= 18.0]
    print(f"[1:1 ATP] Quest bandits near (77, 28, r=18): {len(atp_b)} (must be 2)")
    assert len(atp_b) == 2

    # Key clearances
    checks = [
        ("PlayerSpawn", -86.0, -18.0, 0.55),
        ("Wolf", -63.2, -24.5, 0.55),
        ("Campfire", -60.0, -24.5, 0.60),
        ("Medkit1", -69.0, -35.0, 0.35),
        ("ATP_Gate", 62.4, 28.0, 1.00),
        ("ATP_SouthDoor", 79.75, 21.0, 0.80),
        ("ATP_Flash", 79.5, 17.5, 0.30),
        ("Medkit2_ATP", 86.0, 29.0, 0.35),
        ("ATP_Prop1", 66.5, 23.0, 0.45),
        ("ATP_Prop2", 84.0, 23.5, 0.45),
        ("ATP_Prop3", 85.0, 33.0, 0.45),
        ("ATP_Prop4", 67.0, 33.5, 0.45),
        ("VProp1", -57.0, -27.2, 0.45),
        ("VProp2", -58.5, -27.0, 0.45),
        ("VProp3", -62.5, -27.2, 0.45),
        ("VProp4", -61.0, -27.0, 0.45),
        ("HProp1", 24.5, 22.0, 0.45),
        ("HProp2", 30.0, 32.5, 0.45),
        ("Art_Medusa", 30.5, 5.5, 0.45),
        ("Art_Vyvert", -12.0, 126.0, 0.45),
        ("RoadBridge_Mid", 18.0, 80.0, 1.50),
        ("RailBridge_Mid", 18.0, 248.0, 0.55),
        ("BypassTun_S", -42.0, 243.5, 0.55),
        ("BypassTun_Mid", -42.0, 248.0, 0.55),
        ("BypassTun_N", -42.0, 252.5, 0.55),
    ]
    for i, (kind, pat, x, z, hp) in enumerate(enemies):
        checks.append((f"Enemy{i}_{kind}", x, z, 0.45))

    overlaps = 0
    for name, x, z, r in checks:
        hits = [t for t, x0, x1, z0, z1 in solids if x + r > x0 and x - r < x1 and z + r > z0 and z - r < z1]
        if name == "ATP_Flash":
            hits = [h for h in hits if "cordon_crate" not in h]
        if hits:
            print(f"  [OVERLAP] {name} ({x}, {z}) r={r}: {hits}")
            overlaps += 1
    print(f"[1:1 CLEARANCE] Total overlaps: {overlaps}")
    assert overlaps == 0

    # Stage C decor: bushes must stay clear of solids, passages, NPCs, items, anomalies;
    # perimeter hills must keep their whole footprint outside the playable rectangle.
    anomalies = [(32.0, -18.0), (28.0, 4.0), (-10.0, 124.0), (4.0, 58.0), (36.0, 62.0), (42.0, 108.0),
                 (-32.0, 162.0), (-6.0, 206.0), (-42.0, 243.5), (-42.0, 252.5)]
    keepouts = [(name, x, z, max(2.2, r + 1.0)) for name, x, z, r in checks]
    keepouts.append(("Sidorovich", MOUND_POS[0], MOUND_POS[2], 3.0))

    def m360_bounds(rel):
        return struct.unpack(">6f", (DATA_DIR / rel).read_bytes()[:40][16:40])

    _, _, _, bush_rx, _, bush_rz = m360_bounds(BUSH_MESH)
    mnx, _, mnz, mxx, _, mxz = m360_bounds(MOUND_MESH)
    mound_rect = (MOUND_POS[0] + mnx - 0.5, MOUND_POS[0] + mxx + 0.5, MOUND_POS[2] + mnz - 0.5, MOUND_POS[2] + mxz + 0.5)

    decor_bad = 0
    placed = []
    for name, bx, bz, ry, sc, solid in bushes:
        rb = max(abs(bush_rx), abs(bush_rz)) * sc
        why = []
        if solid:
            why.append("must be solid=0")
        hits = [t[0] for t, x0, x1, z0, z1 in solids if bx + rb > x0 and bx - rb < x1 and bz + rb > z0 and bz - rb < z1]
        if hits:
            why.append(f"inside solid {hits}")
        for kname, kx, kz, kr in keepouts:
            if math.hypot(bx - kx, bz - kz) < kr + rb:
                why.append(f"blocks {kname}")
        for ax, az in anomalies:
            if math.hypot(bx - ax, bz - az) < 4.2:
                why.append(f"hides anomaly ({ax},{az})")
        for tx, tz, tsc in trees:
            if math.hypot(bx - tx, bz - tz) < 1.2 + 0.35 * tsc:
                why.append(f"in tree ({tx},{tz})")
        if 14.5 <= bx <= 21.5 and -80.0 <= bz <= 320.0:
            why.append("on the asphalt lane")
        if mound_rect[0] <= bx <= mound_rect[1] and mound_rect[2] <= bz <= mound_rect[3]:
            why.append("on the bunker mound")
        for px_, pz_ in placed:
            if math.hypot(bx - px_, bz - pz_) < 1.8:
                why.append(f"overlaps bush ({px_},{pz_})")
        placed.append((bx, bz))
        if why:
            decor_bad += 1
            print(f"  [DECOR] {name} ({bx}, {bz}): {why}")

    hminx, _, hminz, hmaxx, _, hmaxz = m360_bounds(HILL_MESH)
    for k, (name, hx, hz, ry, sc, solid) in enumerate(hills):
        why = []
        if solid:
            why.append("must be solid=0")
        if not (hx < -135.0 or hx > 135.0 or hz < -95.0 or hz > 320.0):
            why.append("centre inside the play zone")
        rad = math.radians(ry)
        c, s = math.cos(rad), math.sin(rad)
        corners = []
        for lx, lz in ((hminx, hminz), (hmaxx, hminz), (hmaxx, hmaxz), (hminx, hmaxz)):
            lx, lz = lx * sc, lz * sc
            corners.append((hx + lx * c + lz * s, hz - lx * s + lz * c))  # XMMatrixRotationY (LH)
        side = HILL_SIDE[k] if k < len(HILL_SIDE) else "?"
        if side == "W" and max(p[0] for p in corners) > PLAY_MIN_X:
            why.append("foot enters the play zone")
        if side == "E" and min(p[0] for p in corners) < PLAY_MAX_X:
            why.append("foot enters the play zone")
        if side == "S" and max(p[1] for p in corners) > PLAY_MIN_Z:
            why.append("foot enters the play zone")
        if side == "N" and min(p[1] for p in corners) < PLAY_MAX_Z:
            why.append("foot enters the play zone")
        if side == "?" or abs(hx) > 200.0 or hz < -160.0 or hz > 400.0:
            why.append("outside the map envelope")
        if why:
            decor_bad += 1
            print(f"  [DECOR] {name} ({hx}, {hz}): {why}")

    for name, mx, my, mz, ry, sc, solid in mounds:
        why = []
        if solid or abs(mx - MOUND_POS[0]) > 0.01 or abs(my - MOUND_POS[1]) > 0.01 or abs(mz - MOUND_POS[2]) > 0.01 \
                or abs(ry) > 0.01 or abs(sc - 1.0) > 0.01:
            why.append("bunker mound must sit at the trader pivot, ry=0, scale=1, solid=0")
        if why:
            decor_bad += 1
            print(f"  [DECOR] {name}: {why}")

    print(f"[1:1 DECOR] bushes={len(bushes)}/60 hills={len(hills)} mound={len(mounds)} | violations: {decor_bad}")
    assert 50 <= len(bushes) <= 60 and 14 <= len(hills) <= 16 and len(mounds) == 1 and decor_bad == 0

    raw = lvl_path.read_bytes()
    assert not raw.startswith(b"\xef\xbb\xbf")
    raw.decode("utf-8")
    print("[1:1 ENCODING] UTF-8 without BOM OK")


def main():
    lines = build_lines()
    OUT_LEVEL.write_text("\n".join(lines) + "\n", encoding="utf-8", newline="\n")
    validate(OUT_LEVEL)
    print(f"[DONE] Wrote {OUT_LEVEL}")


if __name__ == "__main__":
    main()
