#!/usr/bin/env python3
"""
gen_village.py — Procedural generator for Rookie Village (Деревня новичков)
Outputs Stalker360_Native/Data/cordon_level.txt using ONLY directives supported
by Engine/DataLoader360.cpp, preserving Sidorovich's Bunker, Main Road, ATP,
KPP, Anomalous Barrels, and existing enemies while replacing the test collider
with a full Rookie Village layout.
"""

import math
import os

SCRIPT_DIR = os.path.dirname(os.path.abspath(__file__))
PROJECT_ROOT = os.path.dirname(SCRIPT_DIR)
OUT_PATH = os.path.join(PROJECT_ROOT, "Stalker360_Native", "Data", "cordon_level.txt")

# Engine hard limits (must stay strictly within these bounds)
MAX_LEVEL_BOXES = 512
MAX_LEVEL_MESHES = 256
MAX_LEVEL_COLLIDERS = 256
MAX_LEVEL_ENEMIES = 32
MAX_WORLD_AABBS = 512
MAX_STATIC_BATCH_RUNS = 128
DATA_BUF_SIZE = 131072

# Shared surface/material palette: (r, g, b, grain, tex, mat, emissive)
# Keeping a compact palette prevents exceeding MAX_STATIC_BATCH_RUNS = 128.
PALETTE = {
    "dirt_street":  (0.56, 0.50, 0.41, 0.75, "ground",   "ground",   0),
    "dirt_path":    (0.62, 0.56, 0.46, 0.70, "ground",   "ground",   0),
    "foundation":   (0.66, 0.68, 0.64, 0.60, "concrete", "concrete", 0),
    "wall_plaster": (0.82, 0.80, 0.72, 0.58, "concrete", "concrete", 0),
    "wall_brick":   (0.88, 0.76, 0.70, 0.55, "brick",    "brick",    0),
    "wall_wood":    (0.74, 0.62, 0.48, 0.55, "wood",     "wood",     0),
    "wall_ruin":    (0.64, 0.54, 0.48, 0.65, "brick",    "brick",    0),
    "roof_slate":   (0.54, 0.56, 0.55, 0.65, "concrete", "concrete", 0),
    "roof_rust":    (0.78, 0.62, 0.54, 0.65, "metal",    "metal",    0),
    "wood_trim":    (0.58, 0.47, 0.36, 0.50, "wood",     "wood",     0),
    "wood_dark":    (0.38, 0.30, 0.23, 0.55, "wood",     "wood",     0),
    "win_dark":     (0.12, 0.15, 0.17, 0.10, "white",    "concrete", 0),
    "chimney":      (0.70, 0.56, 0.48, 0.65, "brick",    "brick",    0),
    "metal_door":   (0.64, 0.60, 0.56, 0.55, "metal",    "metal",    0),
    "ember_glow":   (1.00, 0.48, 0.12, 0.00, "white",    "wood",     1),
    "lamp_warm":    (1.00, 0.80, 0.42, 0.00, "white",    "metal",    1),
}


class LevelBuilder:
    def __init__(self):
        self.lines = []
        self.boxes = []       # list of dicts for stats/validation
        self.meshes = []
        self.cols = []
        self.enemies = []
        self.tree_rings = []
        self.bunker_lamp_count = 0
        self.campfire_count = 0
        self.emissive_lamp_count = 0
        self.player_spawn = (0.0, 1.7, -10.5)

    def comment(self, text):
        self.lines.append(f"# {text}")

    def blank(self):
        self.lines.append("")

    def raw_line(self, line):
        self.lines.append(line)

    def set_spawn(self, x, y, z):
        self.player_spawn = (x, y, z)
        self.lines.append(f"player_spawn  {x:.2f} {y:.2f} {z:.2f}")

    def set_bunker_lamp(self, x, y, z):
        self.bunker_lamp_count += 1
        self.lines.append(f"bunker_lamp  {x:.2f} {y:.2f} {z:.2f}")

    def set_campfire(self, x, y, z):
        self.campfire_count += 1
        self.lines.append(f"campfire     {x:.2f} {y:.2f} {z:.2f}")

    def add_box_raw(
        self, cx, cy, cz, sx, sy, sz, rx, ry, rz,
        r, g, b, grain, tex, uvx, uvy, mat, emissive, solid,
        is_lamp=False, note=None
    ):
        line = (
            f"box  {cx:6.2f} {cy:5.2f} {cz:6.2f}  "
            f"{sx:5.2f} {sy:5.2f} {sz:5.2f}  "
            f"{rx:5.1f} {ry:5.1f} {rz:5.1f}  "
            f"{r:.2f} {g:.2f} {b:.2f} {grain:.1f}  "
            f"{tex:<8s} {uvx:4.1f} {uvy:4.1f} {mat:<8s} {emissive} {solid}"
        )
        if note:
            line += f"  # {note}"
        self.lines.append(line)
        self.boxes.append({
            "cx": cx, "cy": cy, "cz": cz,
            "sx": sx, "sy": sy, "sz": sz,
            "rx": rx, "ry": ry, "rz": rz,
            "key": (tex, int(emissive), round(r, 2), round(g, 2), round(b, 2), round(grain, 2)),
            "emissive": int(emissive),
            "solid": int(solid),
        })
        if is_lamp:
            self.emissive_lamp_count += 1

    def add_box(
        self, pal_name, cx, cy, cz, sx, sy, sz,
        rx=0.0, ry=0.0, rz=0.0, uvx=1.0, uvy=1.0, solid=1, is_lamp=False, note=None
    ):
        r, g, b, grain, tex, mat, emissive = PALETTE[pal_name]
        self.add_box_raw(
            cx, cy, cz, sx, sy, sz, rx, ry, rz,
            r, g, b, grain, tex, uvx, uvy, mat, emissive, solid,
            is_lamp=is_lamp, note=note
        )

    def add_tree_ring(self, count, radius, z_offset, avoid_road_x):
        self.lines.append(f"tree_ring  {count} {radius:.1f} {z_offset:.1f} {avoid_road_x:.1f}")
        self.tree_rings.append((count, radius, z_offset, avoid_road_x))

    def add_mesh(self, mesh_path, x, y, z, rx, ry, rz, scale, tex_path, solid, mat):
        self.lines.append(
            f"mesh {mesh_path} {x:6.2f} {y:5.2f} {z:6.2f}  "
            f"{rx:5.1f} {ry:5.1f} {rz:5.1f}  {scale:4.2f} {tex_path}  {solid} {mat}"
        )
        self.meshes.append({"x": x, "y": y, "z": z, "solid": int(solid)})

    def add_col(self, cx, cy, cz, sx, sy, sz, mat="concrete"):
        self.lines.append(f"col  {cx:6.2f} {cy:5.2f} {cz:6.2f}  {sx:5.2f} {sy:5.2f} {sz:5.2f} {mat}")
        self.cols.append({"cx": cx, "cy": cy, "cz": cz, "sx": sx, "sy": sy, "sz": sz})

    def add_enemy(self, kind, patrols, x, y, z, yaw, max_hp):
        self.lines.append(f"enemy  {kind:<6s} {patrols}  {x:6.2f} {y:4.1f} {z:6.2f}  {yaw:7.5f} {max_hp:5.1f}")
        self.enemies.append({"kind": kind, "x": x, "y": y, "z": z})


def add_window_patch(lb, cx, cy, cz, w, h, face_dir, boarded=True):
    """
    Place a recessed dark window panel slightly proud of an intact wall face
    with wooden trim/boards so there is zero Z-fighting.
    face_dir: '+Z', '-Z', '+X', '-X' (normal pointing outward from wall).
    """
    if face_dir in ("+Z", "-Z"):
        s = 1.0 if face_dir == "+Z" else -1.0
        # Dark pane proud by 0.03m
        lb.add_box("win_dark", cx, cy, cz + s * 0.03, w, h, 0.06, uvx=1.0, uvy=1.0, solid=0)
        # Upper & lower frame sills
        lb.add_box("wood_trim", cx, cy + h * 0.5 + 0.05, cz + s * 0.04, w + 0.16, 0.09, 0.08, uvx=1.0, uvy=0.4, solid=0)
        if boarded:
            # Diagonal/slanted wooden plank across window
            lb.add_box("wood_dark", cx, cy + 0.04, cz + s * 0.075, w + 0.14, 0.13, 0.04, rz=14.0, uvx=1.2, uvy=0.4, solid=0)
        else:
            lb.add_box("wood_trim", cx, cy - h * 0.5 - 0.05, cz + s * 0.04, w + 0.16, 0.09, 0.08, uvx=1.0, uvy=0.4, solid=0)
    else:
        s = 1.0 if face_dir == "+X" else -1.0
        lb.add_box("win_dark", cx + s * 0.03, cy, cz, 0.06, h, w, uvx=1.0, uvy=1.0, solid=0)
        lb.add_box("wood_trim", cx + s * 0.04, cy + h * 0.5 + 0.05, cz, 0.08, 0.09, w + 0.16, uvx=1.0, uvy=0.4, solid=0)
        if boarded:
            lb.add_box("wood_dark", cx + s * 0.075, cy + 0.04, cz, 0.04, 0.13, w + 0.14, rx=14.0, uvx=1.2, uvy=0.4, solid=0)
        else:
            lb.add_box("wood_trim", cx + s * 0.04, cy - h * 0.5 - 0.05, cz, 0.08, 0.09, w + 0.16, uvx=1.0, uvy=0.4, solid=0)


def add_intact_house(
    lb, name, hx, hz, face_dir="-Z",
    wall_pal="wall_plaster", roof_pal="roof_slate", enterable=False, chimney_side=1
):
    """
    Build a village house centered at (hx, hz), footprint 5.6m (X) x 4.4m (Z),
    wall height 2.55m, pitched gable roof along East-West ridge (peak 3.85m).
    face_dir: '-Z' (North row facing street) or '+Z' (South row facing street).
    """
    lb.comment(f"Village House {name} ({'enterable' if enterable else 'boarded'}) at ({hx:.1f}, {hz:.1f})")
    w = 5.6
    d = 4.4
    wall_h = 2.55
    wall_t = 0.28
    fz = 1.0 if face_dir == "+Z" else -1.0  # front direction sign along Z

    if enterable:
        # Flush wooden floor (top at 0.04, solid=0) so player steps smoothly inside
        lb.add_box("wood_trim", hx, 0.02, hz, w - 0.30, 0.04, d - 0.30, uvx=2.4, uvy=2.0, solid=0)
        # Back wall (solid)
        lb.add_box(wall_pal, hx, wall_h * 0.5, hz - fz * (d * 0.5 - wall_t * 0.5),
                   w, wall_h, wall_t, uvx=2.5, uvy=1.3, solid=1)
        # Left & right side walls
        lb.add_box(wall_pal, hx - w * 0.5 + wall_t * 0.5, wall_h * 0.5, hz,
                   wall_t, wall_h, d - 2 * wall_t, uvx=2.0, uvy=1.3, solid=1)
        lb.add_box(wall_pal, hx + w * 0.5 - wall_t * 0.5, wall_h * 0.5, hz,
                   wall_t, wall_h, d - 2 * wall_t, uvx=2.0, uvy=1.3, solid=1)
        # Front wall with 1.3m doorway centered at hx + 0.65 (leaves room for front window on other side)
        front_z = hz + fz * (d * 0.5 - wall_t * 0.5)
        # Left front section: X from -w/2 to -0.10 -> width = 2.70, center = hx - 1.45
        lb.add_box(wall_pal, hx - 1.45, wall_h * 0.5, front_z, 2.70, wall_h, wall_t, uvx=1.2, uvy=1.3, solid=1)
        # Right front section: X from +1.25 to +w/2 -> width = 1.55, center = hx + 2.025
        lb.add_box(wall_pal, hx + 2.025, wall_h * 0.5, front_z, 1.55, wall_h, wall_t, uvx=0.8, uvy=1.3, solid=1)
        # Doorway gap is X in [-0.10, +1.25] => width 1.35m, height 2.08m
        lb.add_box(wall_pal, hx + 0.575, 2.315, front_z, 1.35, 0.47, wall_t, uvx=0.6, uvy=0.3, solid=0)
        # Ajar wooden door swung inside the room so doorway stays wide open
        lb.add_box("wood_trim", hx - 0.04, 1.03, hz + fz * (d * 0.5 - 0.68),
                   0.10, 2.04, 0.96, ry=fz * 22.0, uvx=0.6, uvy=1.1, solid=1)
        # Simple interior table & bench inside the enterable house
        lb.add_box("wood_trim", hx - 1.45, 0.74, hz - fz * 0.90, 1.35, 0.08, 0.75, uvx=1.0, uvy=0.6, solid=1)
        lb.add_box("wood_dark", hx - 1.45, 0.36, hz - fz * 0.90, 1.15, 0.68, 0.55, uvx=0.8, uvy=0.6, solid=1)

        # Exterior front window (left of door) + 1 outer side window
        add_window_patch(lb, hx - 1.45, 1.35, hz + fz * (d * 0.5), 1.10, 0.90, face_dir, boarded=False)
        add_window_patch(lb, hx + w * 0.5, 1.35, hz, 1.25, 0.90, "+X", boarded=True)
    else:
        # Solid closed cottage block + concrete plinth
        lb.add_box(wall_pal, hx, wall_h * 0.5, hz, w, wall_h, d, uvx=2.6, uvy=1.3, solid=1)
        lb.add_box("foundation", hx, 0.14, hz, w + 0.14, 0.28, d + 0.14, uvx=2.8, uvy=0.3, solid=0)
        # Closed wooden front door proud of front wall
        lb.add_box("wood_dark", hx + 0.65, 1.06, hz + fz * (d * 0.5 + 0.03),
                   1.05, 2.08, 0.08, uvx=0.6, uvy=1.2, solid=0)
        lb.add_box("wood_trim", hx + 0.65, 2.13, hz + fz * (d * 0.5 + 0.04),
                   1.22, 0.10, 0.10, uvx=0.6, uvy=0.3, solid=0)
        # Boarded windows (front + east side)
        add_window_patch(lb, hx - 1.45, 1.35, hz + fz * (d * 0.5), 1.10, 0.90, face_dir, boarded=True)
        add_window_patch(lb, hx + w * 0.5, 1.35, hz, 1.25, 0.90, "+X", boarded=True)

    # Front porch deck, 2 posts, and small awning above the door
    porch_x = hx + 0.65
    porch_z = hz + fz * (d * 0.5 + 0.58)
    lb.add_box("wood_dark", porch_x, 0.03, porch_z, 1.85, 0.06, 1.15, uvx=1.0, uvy=0.8, solid=0)
    lb.add_box("wood_trim", porch_x - 0.80, 1.08, porch_z + fz * 0.42, 0.13, 2.10, 0.13, uvx=0.3, uvy=1.2, solid=1)
    lb.add_box("wood_trim", porch_x + 0.80, 1.08, porch_z + fz * 0.42, 0.13, 2.10, 0.13, uvx=0.3, uvy=1.2, solid=1)
    lb.add_box(roof_pal, porch_x, 2.18, porch_z, 2.05, 0.12, 1.30, rx=fz * 10.0, uvx=1.0, uvy=0.8, solid=0)

    # Gable end fillers tucked cleanly under roof peak (X edges)
    for sx_sign in (-1.0, 1.0):
        gx = hx + sx_sign * (w * 0.5 - 0.15)
        lb.add_box(wall_pal, gx, 2.85, hz, 0.28, 0.60, 2.60, uvx=1.4, uvy=0.5, solid=0)
        lb.add_box(wall_pal, gx, 3.35, hz, 0.28, 0.40, 1.15, uvx=0.8, uvy=0.4, solid=0)

    # Pitched gable roof (2 sloped panels + ridge beam, solid=0 to prevent inflated AABBs)
    # In DirectXMath: rx > 0 tilts +Z edge DOWN; rx < 0 tilts -Z edge DOWN.
    lb.add_box(roof_pal, hx, 3.24, hz + 1.275, w + 0.70, 0.13, 2.88, rx=27.0,  uvx=2.8, uvy=1.6, solid=0)
    lb.add_box(roof_pal, hx, 3.24, hz - 1.275, w + 0.70, 0.13, 2.88, rx=-27.0, uvx=2.8, uvy=1.6, solid=0)
    lb.add_box(roof_pal, hx, 3.92, hz,         w + 0.76, 0.14, 0.24, rx=0.0,   uvx=2.8, uvy=0.3, solid=0)

    # Brick chimney + cap
    ch_x = hx + chimney_side * 1.35
    ch_z = hz - fz * 0.75
    lb.add_box("chimney", ch_x, 3.95, ch_z, 0.52, 1.25, 0.52, uvx=0.6, uvy=1.0, solid=0)
    lb.add_box("foundation", ch_x, 4.62, ch_z, 0.62, 0.10, 0.62, uvx=0.6, uvy=0.2, solid=0)


def add_ruined_house(lb, name, hx, hz, face_dir="-Z"):
    """
    Build a half-ruined village cottage (~19 boxes) with broken brick walls,
    exposed charred rafters, collapsed roof sheet, chimney stump, and rubble.
    """
    lb.comment(f"Ruined House {name} at ({hx:.1f}, {hz:.1f})")
    w = 5.2
    d = 4.2
    fz = 1.0 if face_dir == "+Z" else -1.0

    # Charred floor pad
    lb.add_box("wood_dark", hx, 0.02, hz, w - 0.30, 0.04, d - 0.30, uvx=2.2, uvy=1.8, solid=0)
    # Jagged brick walls
    lb.add_box("wall_ruin", hx - 1.20, 1.25, hz - fz * (d * 0.5 - 0.15), 2.75, 2.50, 0.30, uvx=1.4, uvy=1.2, solid=1)
    lb.add_box("wall_ruin", hx + 1.40, 0.70, hz - fz * (d * 0.5 - 0.15), 2.35, 1.40, 0.30, uvx=1.2, uvy=0.7, solid=1)
    lb.add_box("wall_ruin", hx - w * 0.5 + 0.15, 1.05, hz, 0.30, 2.10, d - 0.60, uvx=1.8, uvy=1.0, solid=1)
    lb.add_box("wall_ruin", hx + w * 0.5 - 0.15, 0.55, hz + fz * 0.40, 0.30, 1.10, 2.80, uvx=1.2, uvy=0.6, solid=1)
    # Front wall piers flanking doorway
    lb.add_box("wall_ruin", hx - 1.45, 1.10, hz + fz * (d * 0.5 - 0.15), 2.25, 2.20, 0.30, uvx=1.1, uvy=1.0, solid=1)
    lb.add_box("wall_ruin", hx + 1.65, 0.85, hz + fz * (d * 0.5 - 0.15), 1.85, 1.70, 0.30, uvx=0.9, uvy=0.8, solid=1)

    # Exposed charred rafters + partial sagging tin roof
    lb.add_box("wood_dark", hx - 0.90, 2.65, hz, 5.20, 0.14, 0.18, rz=-8.0,  uvx=2.4, uvy=0.2, solid=0)
    lb.add_box("wood_dark", hx - 1.40, 2.35, hz - 0.85, 0.14, 0.14, 3.60, rx=16.0,  uvx=0.2, uvy=1.6, solid=0)
    lb.add_box("wood_dark", hx - 0.20, 2.25, hz - 0.85, 0.14, 0.14, 3.60, rx=18.0,  uvx=0.2, uvy=1.6, solid=0)
    lb.add_box("roof_rust", hx - 1.35, 2.55, hz - 0.80, 2.75, 0.10, 2.45, rx=-22.0, rz=-5.0, uvx=1.5, uvy=1.3, solid=0)
    lb.add_box("roof_rust", hx + 1.10, 0.85, hz + 0.20, 2.10, 0.08, 1.80, rx=14.0,  ry=22.0, rz=-24.0, uvx=1.2, uvy=1.0, solid=0)

    # Broken brick chimney stump + rubble piles
    lb.add_box("chimney", hx - 1.65, 1.85, hz - fz * 1.15, 0.56, 3.70, 0.56, uvx=0.6, uvy=1.8, solid=1)
    lb.add_box("wall_ruin", hx + 1.15, 0.24, hz - fz * 0.85, 1.25, 0.48, 1.05, ry=18.0, uvx=0.8, uvy=0.4, solid=1)
    lb.add_box("wall_ruin", hx + 0.35, 0.18, hz + fz * 0.90, 0.95, 0.36, 0.85, ry=-25.0, uvx=0.6, uvy=0.3, solid=1)
    lb.add_box("wood_dark", hx - 1.45, 1.20, hz + fz * (d * 0.5 + 0.04), 1.05, 0.12, 0.06, rz=-16.0, uvx=0.8, uvy=0.2, solid=0)


def add_cellar(lb, cx, cz):
    """
    Build the Rookie Village root cellar / подвал landmark with brick/concrete
    walls, sloped concrete roof berm, heavy rusty metal door, and warm lamp.
    """
    lb.comment(f"Village Root Cellar / Podval at ({cx:.1f}, {cz:.1f})")
    # Concrete base pad (no hole in world ground)
    lb.add_box("foundation", cx, 0.03, cz, 4.4, 0.06, 4.4, uvx=2.0, uvy=2.0, solid=0)
    # Brick/concrete bunker-style vault
    lb.add_box("wall_brick", cx, 0.95, cz - 0.35, 3.4, 1.90, 3.2, uvx=1.8, uvy=1.0, solid=1)
    lb.add_box("foundation", cx, 1.98, cz - 0.35, 3.7, 0.36, 3.5, rx=-8.0, uvx=1.8, uvy=1.6, solid=0)
    # Wing walls flanking cellar entry facing +Z (toward street)
    lb.add_box("foundation", cx - 0.92, 0.78, cz + 1.45, 0.36, 1.55, 1.10, uvx=0.6, uvy=0.9, solid=1)
    lb.add_box("foundation", cx + 0.92, 0.78, cz + 1.45, 0.36, 1.55, 1.10, uvx=0.6, uvy=0.9, solid=1)
    lb.add_box("foundation", cx, 1.62, cz + 1.45, 2.20, 0.24, 1.25, rx=14.0, uvx=1.2, uvy=0.6, solid=0)
    # Heavy rusty cellar door + frame + warm emissive lamp
    lb.add_box("metal_door", cx, 0.76, cz + 1.26, 1.38, 1.48, 0.14, uvx=0.8, uvy=0.9, solid=1)
    lb.add_box("lamp_warm", cx, 1.78, cz + 1.92, 0.24, 0.16, 0.24, uvx=1.0, uvy=1.0, solid=0, is_lamp=True)


def add_fence_line(lb, x1, z1, x2, z2, panels=3, height=1.25):
    """Add a weathered wooden plank fence segment from (x1, z1) to (x2, z2)."""
    dx = x2 - x1
    dz = z2 - z1
    length = math.hypot(dx, dz)
    if length < 0.2:
        return
    # Horizontal angle: 0 means along +X; DirectXMath ry rotates around +Y
    # For a box stretched along X (sx = length), rotY(ry) maps +X to (cos(ry), 0, -sin(ry))
    ry = math.degrees(math.atan2(-dz, dx))

    # End + intermediate posts
    for i in range(panels + 1):
        t = i / float(panels)
        px = x1 + dx * t
        pz = z1 + dz * t
        lb.add_box("wood_dark", px, height * 0.52, pz, 0.16, height + 0.08, 0.16, uvx=0.3, uvy=0.9, solid=1)

    # Top and bottom plank rails per span (keeps panel count concise)
    panel_len = length / float(panels)
    for i in range(panels):
        t = (i + 0.5) / float(panels)
        mx = x1 + dx * t
        mz = z1 + dz * t
        lb.add_box("wood_trim", mx, height * 0.78, mz, panel_len - 0.06, 0.16, 0.07, ry=ry, uvx=1.6, uvy=0.3, solid=1)
        lb.add_box("wood_trim", mx, height * 0.36, mz, panel_len - 0.06, 0.16, 0.07, ry=ry, uvx=1.6, uvy=0.3, solid=1)


def add_utility_pole(lb, x, z, arm_dir_x=1.0):
    """Add a Soviet wooden roadside pole with steel cross-arm and emissive lamp."""
    lb.add_box("wood_dark", x, 2.35, z, 0.20, 4.70, 0.20, uvx=0.3, uvy=2.2, solid=1)
    lb.add_box("metal_door", x + arm_dir_x * 0.45, 4.45, z, 1.05, 0.10, 0.12, uvx=0.8, uvy=0.2, solid=0)
    lb.add_box("lamp_warm", x + arm_dir_x * 0.85, 4.32, z, 0.24, 0.14, 0.20, uvx=1.0, uvy=1.0, solid=0, is_lamp=True)


def build_level():
    lb = LevelBuilder()
    lb.comment("Stalker360_Native - Cordon Level Layout (Xbox 360 / Data/cordon_level.txt)")
    lb.comment("Generated by Scripts/gen_village.py - includes Rookie Village (Derevnya novichkov)")
    lb.blank()

    # Keep spawn clear & unobstructed; move live campfire to Rookie Village courtyard
    lb.set_spawn(0.0, 1.7, -10.5)
    lb.set_bunker_lamp(-8.4, 2.25, -4.0)
    lb.set_campfire(-12.5, 0.85, -10.4)
    lb.blank()

    # -------------------------------------------------------------------------
    # 1. Preserved Existing Landmarks (Road, Sidorovich's Bunker, ATP, KPP, Anomaly)
    # -------------------------------------------------------------------------
    lb.comment("1. Soviet Concrete Road")
    lb.add_box_raw(5.0, 0.04, 12.0,  6.2, 0.06, 84.0,  0, 0, 0,  0.72, 0.74, 0.70, 0.5, "concrete", 1.5, 18.0, "concrete", 0, 0)
    lb.blank()

    lb.comment("2. Sidorovich's Bunker")
    lb.add_box_raw(-13.5, 1.35, -4.0,  7.5, 2.7, 6.5,     0, 0, 0,    0.84, 0.86, 0.82, 0.6, "concrete", 2.5, 1.0, "concrete", 0, 1)
    lb.add_box_raw(-13.8, 2.85, -4.0,  8.4, 0.75, 7.6,    0, 0, 0,    0.66, 0.70, 0.56, 0.8, "ground",   2.5, 2.5, "ground",   0, 0)
    lb.add_box_raw(-8.1,  1.20, -2.55, 3.6, 2.4, 0.45,    0, 0, 0,    0.84, 0.86, 0.82, 0.5, "concrete", 1.5, 1.0, "concrete", 0, 1)
    lb.add_box_raw(-8.1,  1.20, -5.45, 3.6, 2.4, 0.45,    0, 0, 0,    0.84, 0.86, 0.82, 0.5, "concrete", 1.5, 1.0, "concrete", 0, 1)
    lb.add_box_raw(-8.3,  2.55, -4.0,  3.8, 0.35, 3.35,   0, 0, 0,    0.78, 0.80, 0.76, 0.5, "concrete", 1.5, 1.5, "concrete", 0, 0)
    lb.add_box_raw(-9.65, 1.15, -4.0,  0.26, 2.15, 1.65,  0, 0, 0,    0.88, 0.80, 0.76, 0.5, "metal",    1.0, 1.0, "metal",    0, 1)
    lb.add_box_raw(-8.4,  2.30, -4.0,  0.22, 0.18, 0.22,  0, 0, 0,    1.00, 0.78, 0.40, 0.0, "white",    1.0, 1.0, "metal",    1, 0, is_lamp=True)
    lb.add_box_raw(-6.0,  0.25, -6.2,  1.3, 0.50, 0.9,    0, 12.0, 0, 0.88, 0.84, 0.78, 0.4, "wood",     1.0, 1.0, "wood",     0, 1)
    lb.add_box_raw(-5.9,  0.60, -6.2,  0.48, 0.24, 0.34,  0, -8.0, 0, 0.62, 0.74, 0.52, 0.3, "metal",    1.0, 1.0, "metal",    0, 0)
    lb.blank()

    lb.comment("3. Half-ruined Brick Farmstead / ATP (preserved; campfire moved to Rookie Village)")
    lb.add_box_raw(-3.0,  0.08,  7.5,  10.0, 0.12, 8.6,   0, 0, 0,    0.76, 0.78, 0.74, 0.5, "concrete", 3.0, 3.0, "concrete", 0, 0)
    lb.add_box_raw(-5.85, 1.75,  3.4,   3.4, 3.5, 0.38,   0, 0, 0,    0.94, 0.88, 0.84, 0.5, "brick",    1.5, 1.5, "brick",    0, 1)
    lb.add_box_raw(-0.15, 1.75,  3.4,   3.4, 3.5, 0.38,   0, 0, 0,    0.94, 0.88, 0.84, 0.5, "brick",    1.5, 1.5, "brick",    0, 1)
    lb.add_box_raw(-3.0,  3.05,  3.4,   2.4, 0.9, 0.40,   0, 0, 0,    0.84, 0.85, 0.82, 0.5, "concrete", 1.0, 0.5, "concrete", 0, 0)
    lb.add_box_raw(-7.8,  1.75,  7.5,   0.38, 3.5, 8.0,   0, 0, 0,    0.94, 0.88, 0.84, 0.5, "brick",    3.2, 1.5, "brick",    0, 1)
    lb.add_box_raw( 1.8,  1.75,  5.3,   0.38, 3.5, 3.4,   0, 0, 0,    0.94, 0.88, 0.84, 0.5, "brick",    1.5, 1.5, "brick",    0, 1)
    lb.add_box_raw( 1.8,  0.95, 10.1,   0.38, 1.9, 2.6,   0, 0, 0,    0.92, 0.86, 0.82, 0.5, "brick",    1.2, 1.0, "brick",    0, 1)
    lb.add_box_raw(-5.4,  1.75, 11.6,   4.4, 3.5, 0.38,   0, 0, 0,    0.94, 0.88, 0.84, 0.5, "brick",    1.8, 1.5, "brick",    0, 1)
    lb.add_box_raw(-0.6,  0.85, 11.6,   4.4, 1.7, 0.38,   0, 0, 0,    0.92, 0.86, 0.82, 0.5, "brick",    1.8, 0.8, "brick",    0, 1)
    lb.add_box_raw(-5.3,  3.85,  7.5,   5.6, 0.16, 9.2,   0, 0, 8.0,  0.88, 0.82, 0.78, 0.6, "metal",    2.2, 3.5, "metal",    0, 0)
    lb.add_box_raw(-0.6,  3.60,  5.4,   5.2, 0.16, 4.6,   0, 0, -9.0, 0.86, 0.80, 0.76, 0.6, "metal",    2.0, 2.0, "metal",    0, 0)
    # Old extinguished firepit ash & charred logs inside ATP
    lb.add_box_raw(-3.4,  0.19,  7.2,   0.85, 0.14, 0.85, 0, 18.0, 0, 0.28, 0.26, 0.24, 0.6, "ground",   1.0, 1.0, "ground",   0, 0)
    lb.add_box_raw(-3.4,  0.24,  7.2,   1.15, 0.14, 0.18, 0, 35.0, 0, 0.42, 0.34, 0.26, 0.4, "wood",     1.0, 0.5, "wood",     0, 0)
    lb.add_box_raw(-3.4,  0.24,  7.2,   1.15, 0.14, 0.18, 0, -45.0, 0, 0.42, 0.34, 0.26, 0.4, "wood",    1.0, 0.5, "wood",     0, 0)
    lb.blank()

    lb.comment("4. Abandoned Checkpoint / KPP (FBS Blocks, Boom Barrier, Watchtower)")
    lb.add_box_raw( 3.0, 0.55, 24.5,  2.8, 1.1, 0.78,    0,  8.0, 0,  0.86, 0.88, 0.84, 0.5, "concrete", 1.2, 0.6, "concrete", 0, 1)
    lb.add_box_raw( 7.2, 0.55, 26.8,  2.8, 1.1, 0.78,    0, -12.0, 0, 0.86, 0.88, 0.84, 0.5, "concrete", 1.2, 0.6, "concrete", 0, 1)
    lb.add_box_raw( 3.2, 0.55, 30.8,  2.8, 1.1, 0.78,    0,  0.0, 0,  0.86, 0.88, 0.84, 0.5, "concrete", 1.2, 0.6, "concrete", 0, 1)
    lb.add_box_raw( 9.2, 0.55, 30.6,  2.6, 1.1, 0.78,    0, 18.0, 0,  0.86, 0.88, 0.84, 0.5, "concrete", 1.2, 0.6, "concrete", 0, 1)
    lb.add_box_raw( 1.4, 0.65, 28.5,  0.65, 1.3, 0.65,   0,  0.0, 0,  0.84, 0.86, 0.82, 0.5, "concrete", 0.6, 0.8, "concrete", 0, 1)
    lb.add_box_raw( 3.8, 1.85, 28.5,  5.4, 0.15, 0.15,   0,  0.0, 18.0, 0.82, 0.24, 0.18, 0.3, "metal",  2.0, 0.5, "metal",    0, 0)
    lb.add_box_raw(-2.4, 2.00, 28.6,  0.26, 4.0, 0.26,   0,  0.0, 0,  0.86, 0.80, 0.72, 0.5, "wood",     0.4, 2.0, "wood",     0, 1)
    lb.add_box_raw( 0.0, 2.00, 28.6,  0.26, 4.0, 0.26,   0,  0.0, 0,  0.86, 0.80, 0.72, 0.5, "wood",     0.4, 2.0, "wood",     0, 1)
    lb.add_box_raw(-2.4, 2.00, 31.0,  0.26, 4.0, 0.26,   0,  0.0, 0,  0.86, 0.80, 0.72, 0.5, "wood",     0.4, 2.0, "wood",     0, 1)
    lb.add_box_raw( 0.0, 2.00, 31.0,  0.26, 4.0, 0.26,   0,  0.0, 0,  0.86, 0.80, 0.72, 0.5, "wood",     0.4, 2.0, "wood",     0, 1)
    lb.add_box_raw(-1.2, 3.95, 29.8,  3.1, 0.24, 3.1,    0,  0.0, 0,  0.88, 0.82, 0.74, 0.5, "wood",     1.5, 1.5, "wood",     0, 0)
    lb.add_box_raw(-1.2, 4.65, 31.15, 2.8, 1.3, 0.22,    0,  0.0, 0,  0.88, 0.82, 0.74, 0.5, "wood",     1.5, 0.8, "wood",     0, 0)
    lb.add_box_raw(-1.2, 6.00, 29.8,  3.6, 0.18, 3.6,    8.0, 0.0, 0, 0.88, 0.82, 0.78, 0.5, "metal",    1.5, 1.5, "metal",    0, 0)
    lb.blank()

    lb.comment("5. Anomalous Hollow Barrels & Glowing Medusa Artifact")
    lb.add_box_raw(14.5, 0.65, 11.5,  0.78, 1.3, 0.78,   0,  0.0, 0,  0.94, 0.76, 0.68, 0.6, "metal",    1.0, 1.0, "metal",    0, 1)
    lb.add_box_raw(15.6, 0.65, 12.2,  0.78, 1.3, 0.78,   0, 22.0, 0,  0.90, 0.72, 0.64, 0.6, "metal",    1.0, 1.0, "metal",    0, 1)
    lb.add_box_raw(13.8, 0.42, 12.6,  1.3, 0.78, 0.78,   0, 40.0, 0,  0.92, 0.74, 0.66, 0.6, "metal",    1.0, 1.0, "metal",    0, 1)
    lb.add_box_raw(11.4, 0.28, 13.8,  0.36, 0.36, 0.36,  0, 45.0, 0,  0.24, 0.52, 0.30, 0.0, "white",    1.0, 1.0, "metal",    1, 0)
    lb.blank()

    # -------------------------------------------------------------------------
    # 6. Rookie Village (Деревня новичков)
    # -------------------------------------------------------------------------
    lb.comment("6. Rookie Village - Streets, Bunker Connector & Wolf's Campfire Courtyard")
    # Main E-W village dirt street: X in [-38.9, +1.90], Z in [-16.5, -11.9], top Y = 0.05 (distinct from road Y = 0.07)
    lb.add_box("dirt_street", -18.5, 0.025, -14.2, 40.8, 0.05, 4.6, uvx=12.0, uvy=1.6, solid=0)
    # Courtyard plaza (Wolf's campfire area, north of street, south of bunker berm): top Y = 0.06
    lb.add_box("dirt_path", -12.8, 0.030, -10.2, 7.8, 0.06, 3.3, uvx=3.0, uvy=1.5, solid=0)
    # Bunker exit connector path (-6.3, -4.0) down toward courtyard & street: top Y = 0.04
    lb.add_box("dirt_path", -4.6, 0.020, -8.1, 2.8, 0.04, 8.2, ry=14.0, uvx=1.2, uvy=3.2, solid=0)

    # Campfire pit + embers + crossed logs + 4 seating logs at (-12.5, -10.4)
    cf_x, cf_z = -12.5, -10.4
    lb.add_box("ember_glow", cf_x, 0.14, cf_z, 0.85, 0.22, 0.85, ry=18.0, uvx=1.0, uvy=1.0, solid=0)
    lb.add_box("wood_dark",  cf_x, 0.24, cf_z, 1.15, 0.14, 0.18, ry=35.0, uvx=1.0, uvy=0.4, solid=0)
    lb.add_box("wood_dark",  cf_x, 0.24, cf_z, 1.15, 0.14, 0.18, ry=-45.0, uvx=1.0, uvy=0.4, solid=0)
    for ang_deg, sx_log, sz_log in ((18.0, 1.65, 0.34), (105.0, 1.55, 0.34), (195.0, 1.65, 0.34), (285.0, 1.55, 0.34)):
        rad = math.radians(ang_deg)
        lx = cf_x + math.cos(rad) * 2.05
        lz = cf_z + math.sin(rad) * 1.45
        lb.add_box("wood_trim", lx, 0.19, lz, sx_log, 0.38, sz_log, ry=ang_deg + 90.0, uvx=1.4, uvy=0.4, solid=1)
    # Stone curb blocks around firepit
    for dx_s, dz_s in ((-0.55, 0.0), (0.55, 0.0), (0.0, -0.55), (0.0, 0.55)):
        lb.add_box("foundation", cf_x + dx_s, 0.11, cf_z + dz_s, 0.28, 0.22, 0.28, uvx=0.4, uvy=0.4, solid=0)
    lb.blank()

    # North Row (West of Bunker, facing -Z)
    add_intact_house(lb, "N1_Starter", -21.8, -8.8, face_dir="-Z", wall_pal="wall_plaster", roof_pal="roof_slate", enterable=True,  chimney_side=-1)
    add_intact_house(lb, "N2_Boarded", -29.3, -8.8, face_dir="-Z", wall_pal="wall_wood",    roof_pal="roof_rust",  enterable=False, chimney_side=1)
    add_ruined_house(lb, "N3_Ruined",  -36.8, -8.8, face_dir="-Z")
    lb.blank()

    # South Row (facing +Z)
    add_intact_house(lb, "S1_Starter", -11.0, -20.0, face_dir="+Z", wall_pal="wall_brick",   roof_pal="roof_rust",  enterable=True,  chimney_side=-1)
    add_ruined_house(lb, "S2_Ruined",  -19.5, -20.0, face_dir="+Z")
    add_intact_house(lb, "S3_Boarded", -28.0, -20.0, face_dir="+Z", wall_pal="wall_plaster", roof_pal="roof_slate", enterable=False, chimney_side=1)
    add_cellar(lb, -36.2, -19.4)
    lb.blank()

    # Perimeter Fences, Gate & FBS Concrete Blocks
    lb.comment("6b. Rookie Village Perimeter Fences, Entrance Gate & FBS Cover")
    # South fence with a small back-alley gap near X in [-24.5, -22.2]
    add_fence_line(lb, -41.0, -24.6, -24.5, -24.6, panels=4)
    add_fence_line(lb, -22.2, -24.6,  -3.2, -24.6, panels=5)
    # West fence behind ruined house & cellar
    add_fence_line(lb, -41.0, -24.6, -41.0,  -4.2, panels=5)
    # North-west fence behind North Row (stops west of bunker at X = -19.0)
    add_fence_line(lb, -41.0,  -4.2, -19.0,  -4.2, panels=5)
    # East village fence (south half up to street edge) leaving wide open gate Z in [-17.0, -10.0] & bunker passage
    add_fence_line(lb,  -3.2, -24.6,  -3.2, -17.2, panels=2)
    # Village East Gate posts + concrete FBS defensive blocks flanking the street entrance
    lb.add_box("wood_dark",  -3.2, 1.15, -17.0, 0.28, 2.30, 0.28, uvx=0.4, uvy=1.2, solid=1)
    lb.add_box("wood_dark",  -3.2, 1.15, -11.4, 0.28, 2.30, 0.28, uvx=0.4, uvy=1.2, solid=1)
    lb.add_box("foundation", -1.8, 0.50, -17.5, 2.20, 1.00, 0.72, ry=-12.0, uvx=1.2, uvy=0.5, solid=1)
    lb.add_box("foundation", -4.4, 0.50, -11.2, 2.00, 1.00, 0.72, ry=15.0,  uvx=1.2, uvy=0.5, solid=1)
    lb.blank()

    # Utility Poles & Lanterns (Roadside + Village Street)
    lb.comment("6c. Roadside Utility Poles (Cordon Main Road) & Village Street Lanterns")
    add_utility_pole(lb, 8.7, -18.0, arm_dir_x=-1.0)
    add_utility_pole(lb, 8.7,  -4.0, arm_dir_x=-1.0)
    add_utility_pole(lb, 8.7,  10.0, arm_dir_x=-1.0)
    add_utility_pole(lb, 8.7,  24.0, arm_dir_x=-1.0)
    # 2 lanterns inside Rookie Village street / bunker gate
    add_utility_pole(lb, -6.2, -11.2, arm_dir_x=-1.0)
    add_utility_pole(lb, -25.4, -17.0, arm_dir_x=1.0)
    lb.blank()

    # -------------------------------------------------------------------------
    # 7. Grounded Perimeter Pine Trees
    # -------------------------------------------------------------------------
    lb.comment("7. Grounded Perimeter Pine Trees (count, radius, zOffset, avoidRoadX)")
    lb.add_tree_ring(12, 49.0, 10.0, 5.0)
    lb.blank()

    # -------------------------------------------------------------------------
    # 8. Binary 3D Mesh Props (.m360 + DXT1 .t360)
    # -------------------------------------------------------------------------
    lb.comment("8. Binary 3D Mesh Props (.m360 + DXT1 .t360 assets)")
    # Preserved existing props
    lb.add_mesh("Assets/metal_barrel.m360",  -3.2, 0.0,  -5.8,  0,  15.0, 0, 1.00, "Assets/barrel_rust.t360", 1, "metal")
    lb.add_mesh("Assets/supply_crate.m360",  -1.9, 0.0,  -5.2,  0, -24.0, 0, 1.00, "Assets/crate_wood.t360",  1, "wood")
    lb.add_mesh("Assets/metal_barrel.m360",   2.2, 0.0,  -4.8,  0, 110.0, 0, 1.00, "Assets/barrel_rust.t360", 1, "metal")
    lb.add_mesh("Assets/supply_crate.m360",  -4.6, 0.14,  6.2,  0,  32.0, 0, 0.95, "Assets/crate_wood.t360",  1, "wood")
    lb.add_mesh("Assets/metal_barrel.m360",  12.6, 0.0,  11.8,  0, -40.0, 0, 1.00, "Assets/barrel_rust.t360", 1, "metal")
    # Rookie Village props (around campfire courtyard, porches, cellar & ruined yard)
    lb.add_mesh("Assets/supply_crate.m360",  -9.6, 0.06, -10.0, 0, -18.0, 0, 1.00, "Assets/crate_wood.t360",  1, "wood")
    lb.add_mesh("Assets/metal_barrel.m360",  -9.2, 0.06, -11.1, 0,  45.0, 0, 1.00, "Assets/barrel_rust.t360", 1, "metal")
    lb.add_mesh("Assets/supply_crate.m360", -19.8, 0.00, -11.5, 0,  12.0, 0, 0.95, "Assets/crate_wood.t360",  1, "wood")
    lb.add_mesh("Assets/metal_barrel.m360", -24.4, 0.00, -11.4, 0, -65.0, 0, 1.00, "Assets/barrel_rust.t360", 1, "metal")
    lb.add_mesh("Assets/supply_crate.m360", -12.8, 0.00, -17.3, 0,  28.0, 0, 0.95, "Assets/crate_wood.t360",  1, "wood")
    lb.add_mesh("Assets/metal_barrel.m360", -33.4, 0.00, -17.8, 0,  80.0, 0, 1.00, "Assets/barrel_rust.t360", 1, "metal")
    lb.add_mesh("Assets/supply_crate.m360", -33.3, 0.00, -19.2, 0, -10.0, 0, 1.00, "Assets/crate_wood.t360",  1, "wood")
    lb.add_mesh("Assets/metal_barrel.m360", -20.5, 0.00, -17.2, 0,  35.0, 0, 1.00, "Assets/barrel_rust.t360", 1, "metal")
    lb.blank()

    # -------------------------------------------------------------------------
    # 9. Invisible Colliders (col cx cy cz sx sy sz [mat])
    #    (Old test wall col -24 1.5 0 ... intentionally removed!)
    # -------------------------------------------------------------------------
    lb.comment("9. Invisible Colliders (clean ruined-house low/jagged wall guards)")
    lb.add_col(-34.4, 1.2, -8.4, 0.5, 2.4, 2.8, "brick")
    lb.add_col(-17.1, 1.2, -19.6, 0.5, 2.4, 2.8, "brick")
    lb.blank()

    # -------------------------------------------------------------------------
    # 10. Enemy Spawns (preserved)
    # -------------------------------------------------------------------------
    lb.comment("10. Enemy Spawns (bandit / dog)")
    lb.add_enemy("bandit", 1,  2.6, 0.0,  3.0, 3.14159, 100.0)
    lb.add_enemy("dog",    1,  7.5, 0.0,  4.5, 2.75,     60.0)
    lb.add_enemy("dog",    1, -6.8, 0.0,  2.5, 3.45,     60.0)
    lb.add_enemy("bandit", 0, -1.2, 0.0,  9.5, 3.14159, 100.0)
    lb.add_enemy("bandit", 1,  4.2, 0.0, 24.5, 3.14159, 100.0)

    return lb


def validate_and_write(lb):
    # Compute tree_ring expansion using exact DataLoader360.cpp formula
    tree_boxes = 0
    tree_positions = []
    for count, radius, z_offset, avoid_x in lb.tree_rings:
        tree_boxes += 3 * count
        for i in range(count):
            angle = (i / float(count)) * 6.2831853
            r = radius + ((i % 3) * 4.5)
            px = math.cos(angle) * r
            pz = math.sin(angle) * r + z_offset
            if abs(px - avoid_x) < 5.0:
                px += 6.0 if px >= avoid_x else -6.0
            tree_positions.append((px, pz))

    explicit_boxes = len(lb.boxes)
    total_boxes = explicit_boxes + tree_boxes
    total_meshes = len(lb.meshes)
    total_cols = len(lb.cols)
    total_enemies = len(lb.enemies)
    # In Game/CordonScene.cpp, EVERY box, EVERY valid mesh, and EVERY col registers 1 Physics360 AABB
    total_aabbs = total_boxes + total_meshes + total_cols

    # Renderer360 StaticBatchRun count = unique (tex, isEmissive, r, g, b, grain) keys across boxes (+2 for tree_ring)
    unique_keys = {b["key"] for b in lb.boxes}
    batch_run_est = len(unique_keys) + (2 if lb.tree_rings else 0)

    content = "\n".join(lb.lines) + "\n"
    raw_bytes = len(content.encode("ascii"))

    # Validations
    assert total_boxes <= MAX_LEVEL_BOXES, f"total_boxes {total_boxes} > {MAX_LEVEL_BOXES}"
    assert total_meshes <= MAX_LEVEL_MESHES, f"total_meshes {total_meshes} > {MAX_LEVEL_MESHES}"
    assert total_cols <= MAX_LEVEL_COLLIDERS, f"total_cols {total_cols} > {MAX_LEVEL_COLLIDERS}"
    assert total_enemies <= MAX_LEVEL_ENEMIES, f"total_enemies {total_enemies} > {MAX_LEVEL_ENEMIES}"
    assert total_aabbs <= MAX_WORLD_AABBS, f"total_aabbs {total_aabbs} > {MAX_WORLD_AABBS}"
    assert batch_run_est <= MAX_STATIC_BATCH_RUNS, f"batch_run_est {batch_run_est} > {MAX_STATIC_BATCH_RUNS}"
    assert raw_bytes < DATA_BUF_SIZE, f"file bytes {raw_bytes} >= {DATA_BUF_SIZE}"

    # Verify player_spawn is unobstructed by any solid box
    sx0, _, sz0 = lb.player_spawn
    for b in lb.boxes:
        if b["solid"] == 1:
            hx = b["sx"] * 0.5 + 0.85
            hz = b["sz"] * 0.5 + 0.85
            if abs(sx0 - b["cx"]) < hx and abs(sz0 - b["cz"]) < hz:
                raise AssertionError(f"Solid box at ({b['cx']}, {b['cz']}) overlaps player_spawn ({sx0}, {sz0})!")

    # Verify tree_ring trees stay inside ground [-59, 59] x [-49, 69] and outside village [-42, -1] x [-26, -3]
    for px, pz in tree_positions:
        assert -59.0 <= px <= 59.0 and -49.0 <= pz <= 69.0, f"Tree out of ground bounds at ({px:.2f}, {pz:.2f})"
        in_village = (-42.0 <= px <= 0.0) and (-26.0 <= pz <= -3.0)
        assert not in_village, f"Tree overlaps Rookie Village at ({px:.2f}, {pz:.2f})"

    with open(OUT_PATH, "w", encoding="ascii", newline="\n") as f:
        f.write(content)

    print("=== Rookie Village (cordon_level.txt) Generation Summary ===")
    print(f"Output path       : {OUT_PATH}")
    print(f"File size         : {raw_bytes} / {DATA_BUF_SIZE} bytes")
    print(f"Explicit boxes    : {explicit_boxes}")
    print(f"Tree-ring boxes   : {tree_boxes}")
    print(f"Total boxes       : {total_boxes} / {MAX_LEVEL_BOXES}")
    print(f"Total cols        : {total_cols} / {MAX_LEVEL_COLLIDERS}")
    print(f"Total meshes      : {total_meshes} / {MAX_LEVEL_MESHES}")
    print(f"Total enemies     : {total_enemies} / {MAX_LEVEL_ENEMIES}")
    print(f"Physics360 AABBs  : {total_aabbs} / {MAX_WORLD_AABBS}")
    print(f"StaticBatchRuns   : ~{batch_run_est} / {MAX_STATIC_BATCH_RUNS}")
    print(f"bunker_lamp (dyn) : {lb.bunker_lamp_count} | campfire (dyn) : {lb.campfire_count} | emissive lamps : {lb.emissive_lamp_count}")


if __name__ == "__main__":
    builder = build_level()
    validate_and_write(builder)
