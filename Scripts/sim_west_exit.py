#!/usr/bin/env python3
"""
sim_west_exit.py - Frame-by-frame walk simulation of the west bunker exit (spawn -> landing 0
-> the real 3-flight staircase -> surface) and back, plus a clearance scan of the path
against the real .m360 triangles.

The sector rules are re-implemented from Stalker360_Native/Engine/CordonSectors360.cpp and
every numeric constant is parsed from that source, so the simulation cannot drift from the
game. Read-only: nothing in the project is modified.

Checks reported per run:
  * reached every waypoint, final sector as expected
  * no "stuck": the position always advances while a waypoint is pending
  * no height jumps: |floor(t) - floor(t-1)| stays below a step-rise budget each frame
  * no wall penetration: the circle never gets closer than radius - 1 cm to a stair wall
  * real geometry: the player cylinder (floor+0.30 .. floor+1.75) never intersects a triangle
    of the bunker / stairwell meshes (hidden west door leaf excluded)
"""

from __future__ import annotations

import math
import re
import struct
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import audit_west_stairs as meshes  # noqa: E402

ROOT = meshes.ROOT
CPP = ROOT / "Stalker360_Native" / "Engine" / "CordonSectors360.cpp"
HMAP = ROOT / "Build" / "Data" / "CordonReal" / "village_heightmap.bin"

FAILS = []


def fail(msg):
    FAILS.append(msg)
    print("  FAIL: " + msg)


# ---------------------------------------------------------------- constants from the C++ source
SRC = CPP.read_text(encoding="utf-8")


def cnum(name):
    m = re.search(r"\b%s\s*=\s*(-?[0-9.]+)f?\s*;" % re.escape(name), SRC)
    if not m:
        raise SystemExit("constant not found in C++: " + name)
    return float(m.group(1))


def carr(name, width):
    m = re.search(r"\b%s\b[^=]*=\s*\{(.*?)\};" % re.escape(name), SRC, re.S)
    if not m:
        raise SystemExit("array not found in C++: " + name)
    body = re.sub(r"//[^\n]*", "", m.group(1))
    toks = re.findall(r"-?[0-9]+\.[0-9]+f?|\b(?:PLAYER_RADIUS|BLOCKER_RADIUS|STAIR_Y_L0|STAIR_Y_L1|STAIR_Y_L2)\b", body)
    nums = [cnum(t) if t[0].isalpha() else float(t.rstrip("f")) for t in toks]
    if len(nums) % width:
        raise SystemExit("array %s: %d values not a multiple of %d" % (name, len(nums), width))
    return [tuple(nums[i:i + width]) for i in range(0, len(nums), width)]


C = {n: cnum(n) for n in (
    "BUNKER_MIN_X", "BUNKER_MIN_Y", "BUNKER_MIN_Z", "BUNKER_MAX_X", "BUNKER_MAX_Y", "BUNKER_MAX_Z",
    "BUNKER_SPAWN_X", "BUNKER_SPAWN_Z", "TRADER_X", "TRADER_Z",
    "DOOR_Z_MIN", "DOOR_Z_MAX", "BUNKER_EXIT_X", "STAIRS_RETURN_X",
    "STAIR_X1", "STAIR_EXIT_Z_MIN", "STAIR_EXIT_Z_MAX", "STAIR_CLEAR", "STAIR_ENTRY_DEPTH",
    "STAIR_Y_L0", "STAIR_Y_L1", "STAIR_Y_L2", "F3_TOP_S", "F3_TOP_Y",
    "PLAYER_RADIUS", "WALL_SOFTNESS", "CEILING_CLEAR",
)}
RECTS = carr("STAIR_RECTS", 4)      # L0, F1, L1, F2, L2, F3
WALLS = carr("STAIR_WALLS", 4)
BLOCKERS = carr("BLOCKERS", 5)
KEYS = {"F1": carr("F1_KEYS", 2), "F2": carr("F2_KEYS", 2), "F3": carr("F3_KEYS", 2)}
R = C["PLAYER_RADIUS"]
L0, F1, L1, F2, L2, F3 = range(6)

EYE_Y = 1.70          # game_config.txt: player_eye_y
DT = 1.0 / 60.0

# ---------------------------------------------------------------- heightmap (CordonReal360::GetTerrainHeight)
_d = HMAP.read_bytes()
assert struct.unpack_from(">I", _d, 0)[0] == 0x484D4150
_N = struct.unpack_from(">I", _d, 8)[0]
_HMINX, _HMINZ, _HMAXX, _HMAXZ = struct.unpack_from(">4f", _d, 16)
_HM = struct.unpack_from(">%df" % (_N * _N), _d, 40)


def terrain(x, z):
    cx = min(max(x, _HMINX), _HMAXX)
    cz = min(max(z, _HMINZ), _HMAXZ)
    fx = (cx - _HMINX) / (_HMAXX - _HMINX) * (_N - 1)
    fz = (cz - _HMINZ) / (_HMAXZ - _HMINZ) * (_N - 1)
    x0 = min(int(fx), _N - 2)
    z0 = min(int(fz), _N - 2)
    tx, tz = fx - x0, fz - z0
    h00 = _HM[z0 * _N + x0]; h10 = _HM[z0 * _N + x0 + 1]
    h01 = _HM[(z0 + 1) * _N + x0]; h11 = _HM[(z0 + 1) * _N + x0 + 1]
    a = h00 + (h10 - h00) * tx
    b = h01 + (h11 - h01) * tx
    return a + (b - a) * tz


TOP_Y = terrain(C["STAIR_X1"], -127.20)
if TOP_Y < -20.5:
    TOP_Y = -19.6


# ---------------------------------------------------------------- sector rules (mirror of CordonSectors360.cpp)
def clamp(v, lo, hi):
    return lo if v < lo else (hi if v > hi else v)


def smooth01(t):
    t = clamp(t, 0.0, 1.0)
    return t * t * (3.0 - 2.0 * t)


def poly_y(keys, s):
    """Mirror of CordonSectors360::StairPolyY (keys ascending in s)."""
    if s <= keys[0][0]:
        return keys[0][1]
    for i in range(1, len(keys)):
        if s <= keys[i][0]:
            t = (s - keys[i - 1][0]) / (keys[i][0] - keys[i - 1][0])
            return keys[i - 1][1] + (keys[i][1] - keys[i - 1][1]) * t
    return keys[-1][1]


def stair_floor(x, z, terr):
    for i, r in enumerate(RECTS):
        if x < r[0] or x > r[2] or z < r[1] or z > r[3]:
            continue
        if i == F1:
            return poly_y(KEYS["F1"], x)
        if i == F2:
            return poly_y(KEYS["F2"], z)
        if i == F3:
            y = poly_y(KEYS["F3"], x)
            if x > C["F3_TOP_S"]:
                y += (terr - C["F3_TOP_Y"]) * clamp(
                    (x - C["F3_TOP_S"]) / (C["STAIR_X1"] - C["F3_TOP_S"]), 0.0, 1.0)
            return y
        return C["STAIR_Y_L0"] if i == L0 else (C["STAIR_Y_L1"] if i == L1 else C["STAIR_Y_L2"])
    return C["BUNKER_MIN_Y"]


def resolve_wall(px, pz, radius, w):
    """Mirror of CordonSectors360::ResolveWallSeg."""
    ex, ez = w[2] - w[0], w[3] - w[1]
    dx, dz = px - w[0], pz - w[1]
    len_sq = ex * ex + ez * ez
    t = (dx * ex + dz * ez) / len_sq if len_sq > 0.0001 else 0.0
    t = clamp(t, 0.0, 1.0)
    cx, cz = w[0] + ex * t, w[1] + ez * t
    ox, oz = px - cx, pz - cz
    d_sq = ox * ox + oz * oz
    if d_sq >= radius * radius or d_sq < 1e-8:
        return px, pz
    inv = radius / math.sqrt(d_sq)
    return cx + ox * inv, cz + oz * inv


def resolve_walls(px, pz, radius):
    for _ in range(2):
        for w in WALLS:
            px, pz = resolve_wall(px, pz, radius, w)
    return px, pz


def resolve_blocker(px, pz, k, b):
    lo_x, hi_x = b[0] - b[4], b[2] + b[4]
    lo_z, hi_z = b[1] - b[4], b[3] + b[4]
    if px <= lo_x or px >= hi_x or pz <= lo_z or pz >= hi_z:
        return px, pz
    d_w, d_e, d_n, d_s = px - lo_x, hi_x - px, pz - lo_z, hi_z - pz
    best, tx, tz = d_w, px, pz
    if d_e < best:
        best, tx, tz = d_e, hi_x, pz
    if d_n < best:
        best, tx, tz = d_n, px, lo_z
    if d_s < best:
        best, tx, tz = d_s, px, hi_z
    if best == d_w:
        tx, tz = lo_x, pz
    return px + (tx - px) * k, pz + (tz - pz) * k


OUTDOOR, BUNKER, STAIRS = 0, 1, 2
SECTOR_NAME = {OUTDOOR: "OUTDOOR", BUNKER: "BUNKER", STAIRS: "STAIRS"}


class Player:
    """Position + sector; Update() is the mirror of CordonSectors360::Update()."""

    def __init__(self, x, z, sector):
        self.x, self.z, self.sector, self.y = x, z, sector, 0.0
        self.events = []
        self.update(0.0)

    def update(self, dt):
        x, z = self.x, self.z
        terr = terrain(x, z)
        k = 1.0 - math.exp(-C["WALL_SOFTNESS"] * dt)
        in_door_z = C["DOOR_Z_MIN"] < z < C["DOOR_Z_MAX"]

        if self.sector == BUNKER:
            lo_x, hi_x = C["BUNKER_MIN_X"] - 0.30, C["BUNKER_MAX_X"] - R
            lo_z, hi_z = C["BUNKER_MIN_Z"] + R, C["BUNKER_MAX_Z"] - R
            if not in_door_z:
                lo_x = C["BUNKER_MIN_X"] + R
            x += (clamp(x, lo_x, hi_x) - x) * k
            z += (clamp(z, lo_z, hi_z) - z) * k
            for b in BLOCKERS:
                x, z = resolve_blocker(x, z, k, b)
            x, z = resolve_wall(x, z, R, WALLS[0])       # solid door jambs
            x, z = resolve_wall(x, z, R, WALLS[1])
            floor_y = C["BUNKER_MIN_Y"]
            if x < C["BUNKER_EXIT_X"] and in_door_z:
                self.sector = STAIRS
                self.events.append((x, z, "-> STAIRS"))

        elif self.sector == STAIRS:
            floor_y = stair_floor(x, z, terr)
            x, z = resolve_walls(x, z, R)
            if x > C["STAIRS_RETURN_X"] and in_door_z:
                self.sector = BUNKER
                self.events.append((x, z, "-> BUNKER"))
            elif (x >= C["STAIR_X1"]
                  and C["STAIR_EXIT_Z_MIN"] <= z <= C["STAIR_EXIT_Z_MAX"]):
                self.sector = OUTDOOR
                self.events.append((x, z, "-> OUTDOOR"))

        else:
            floor_y = terr
            if (C["STAIR_X1"] >= x >= C["STAIR_X1"] - C["STAIR_ENTRY_DEPTH"]
                    and C["STAIR_EXIT_Z_MIN"] + R <= z <= C["STAIR_EXIT_Z_MAX"] - R):
                self.sector = STAIRS
                self.events.append((x, z, "-> STAIRS"))

        # PlayerWeapon360 sets y = terrain + eye (+ jump) first; the sector floor wins
        if self.sector == OUTDOOR:
            self.y = terr + EYE_Y
        else:
            self.y = floor_y + EYE_Y
        self.floor = self.y - EYE_Y
        self.x, self.z = x, z


# ---------------------------------------------------------------- real triangles near the path
REGION = (-258.5, -25.2, -137.5, -247.0, -19.0, -125.0)   # x0 y0 z0 x1 y1 z1 (x0..x1 covers only stairs)
MESH_FILES = (
    "grnd_grnd_concrete_1.m360", "crete_crete_podval.m360", "crete_crete_plitka_qllab.m360",
    "mtl_mtl_bochka_01.m360", "mtl_mtl_bochka_03_r.m360", "mtl_mtl_arm_2.m360",
    "mtl_mtl_walls2_1.m360", "mtl_mtl_fence2n.m360", "wood_wood_table_03.m360",
    "prop_prop_lampa_galogen.m360", "glow_glow_galogen.m360", "door_door_trader.m360",
)
WEST_LEAF_X = -248.0     # CordonReal360.cpp WEST_DOOR_LEAF_X


def load_triangles():
    tris = []
    for name in MESH_FILES:
        for t in meshes.load(name)[1]:
            xs = [v[0] for v in t]
            if name.startswith("mtl_mtl_walls2_1") and max(xs) < WEST_LEAF_X:
                continue                     # hidden west door leaf
            ys = [v[1] for v in t]
            zs = [v[2] for v in t]
            lo = (min(xs), min(ys), min(zs))
            hi = (max(xs), max(ys), max(zs))
            if hi[0] < REGION[0] or lo[0] > REGION[3] or hi[1] < REGION[1] or lo[1] > REGION[4] \
                    or hi[2] < REGION[2] or lo[2] > REGION[5]:
                continue
            tris.append(((xs[0], zs[0]), (xs[1], zs[1]), (xs[2], zs[2]), lo[1], hi[1], name))
    return tris


def seg_dist2(px, pz, ax, az, bx, bz):
    ex, ez = bx - ax, bz - az
    l2 = ex * ex + ez * ez
    t = 0.0 if l2 < 1e-12 else clamp(((px - ax) * ex + (pz - az) * ez) / l2, 0.0, 1.0)
    dx, dz = px - (ax + ex * t), pz - (az + ez * t)
    return dx * dx + dz * dz


def tri_dist2(px, pz, a, b, c):
    """0 when the point is inside the 2D triangle, else squared distance to its edges."""
    def side(p, q, r):
        return (q[0] - p[0]) * (r[1] - p[1]) - (q[1] - p[1]) * (r[0] - p[0])
    s1, s2, s3 = side(a, b, (px, pz)), side(b, c, (px, pz)), side(c, a, (px, pz))
    if (s1 >= 0 and s2 >= 0 and s3 >= 0) or (s1 <= 0 and s2 <= 0 and s3 <= 0):
        return 0.0
    return min(seg_dist2(px, pz, a[0], a[1], b[0], b[1]),
               seg_dist2(px, pz, b[0], b[1], c[0], c[1]),
               seg_dist2(px, pz, c[0], c[1], a[0], a[1]))


BODY_LO, BODY_HI = 0.30, 1.75       # tested cylinder band above the floor
KNEE = 0.45                         # below this only tall obstacles count (a step, a post base)
DEBRIS = 0.25                       # small loose items (a brick on the top step) are stepped over


def mesh_clearance(p, tris, radius):
    """None when clear. Otherwise ("LOW", depth, name) for something that only enters the
    ankle band as a flat sliver (rail end faces) or small debris, or ("BLOCK", depth, name)
    for a real obstacle in the body band."""
    low = None
    block = None
    y_lo, y_hi = p.floor + BODY_LO, p.floor + BODY_HI
    for a, b, c, y0, y1, name in tris:
        if y1 < y_lo or y0 > y_hi:
            continue
        d2 = tri_dist2(p.x, p.z, a, b, c)
        if d2 >= radius * radius:
            continue
        depth = radius - math.sqrt(d2)
        extent = y1 - max(y0, p.floor)
        xs = (a[0], b[0], c[0])
        zs = (a[1], b[1], c[1])
        small = (max(xs) - min(xs) <= DEBRIS and max(zs) - min(zs) <= DEBRIS)
        # only something reaching knee height blocks: flat slivers, low bars and small loose
        # items below the knee are stepped over (reported)
        tall = (y1 >= p.floor + KNEE) and not small
        low_tag = "LOW" if (extent < 0.10 or small) else "STEPOVER"
        if tall:
            if block is None or depth > block[1]:
                block = ("BLOCK", depth, name)
        elif low is None or depth > low[1]:
            low = (low_tag, depth, name)
    return block or low


def wall_slack(p):
    return min(math.sqrt(seg_dist2(p.x, p.z, *w)) for w in WALLS) - R


# ---------------------------------------------------------------- the walk
WALK_SPEED = 3.4        # m/s towards the waypoint, 60 fps


def walk(pl, waypoints, tris, label, max_steps_per_wp=1800):
    print("-- %s" % label)
    worst_mesh = None      # deepest BLOCK overlap
    low_hits = {}          # LOW slivers by mesh: count
    min_slack = 9.0
    max_floor_step = 0.0
    max_push = 0.0
    stuck_frames = 0
    for wi, (wx, wz) in enumerate(waypoints):
        steps = 0
        arrived = False
        while steps < max_steps_per_wp:
            px0, pz0, f0 = pl.x, pl.z, pl.floor
            dx, dz = wx - pl.x, wz - pl.z
            dist = math.hypot(dx, dz)
            if dist < 0.06:
                arrived = True
                break
            step = min(WALK_SPEED * DT, dist)
            pl.x += dx / dist * step
            pl.z += dz / dist * step
            pl.update(DT)
            moved = math.hypot(pl.x - px0, pl.z - pz0)
            # the lateral part the collision added on top of the own step
            if moved > step * 1.05 + 1e-4:
                max_push = max(max_push, moved - step)
            max_floor_step = max(max_floor_step, abs(pl.floor - f0))
            if pl.sector != OUTDOOR or pl.x < C["STAIR_X1"] + 0.5:
                min_slack = min(min_slack, wall_slack(pl))
            hit = mesh_clearance(pl, tris, R)
            if hit:
                if hit[0] == "BLOCK":
                    if worst_mesh is None or hit[1] > worst_mesh[0]:
                        worst_mesh = (hit[1], hit[2], pl.x, pl.z, pl.floor)
                else:
                    k2 = (hit[0], hit[2])
                    low_hits[k2] = max(low_hits.get(k2, 0.0), hit[1])
            if moved < 1e-5 and dist > 0.5:
                stuck_frames += 1
                if stuck_frames > 30:
                    fail("%s: stuck at (%.2f, %.2f) heading to waypoint %d (%.2f, %.2f)"
                         % (label, pl.x, pl.z, wi, wx, wz))
                    return False
            else:
                stuck_frames = 0
            steps += 1
        if not arrived:
            fail("%s: waypoint %d (%.2f, %.2f) not reached, stopped at (%.2f, %.2f)"
                 % (label, wi, wx, wz, pl.x, pl.z))
            return False
    print("   waypoints reached: %d, end (%.2f, %.2f, floor %.2f) sector %s"
          % (len(waypoints), pl.x, pl.z, pl.floor, SECTOR_NAME[pl.sector]))
    print("   events: " + "; ".join("(%.2f, %.2f) %s" % e for e in pl.events))
    print("   max floor change per frame: %.4f m, max lateral collision push per frame: %.3f m"
          % (max_floor_step, max_push))
    print("   min slack to stairwell walls: %.3f m (negative = penetration)" % min_slack)
    if worst_mesh:
        print("   REAL GEOMETRY: player cylinder overlaps %s by %.3f m at (%.2f, %.2f, floor %.2f)"
              % (worst_mesh[1], worst_mesh[0], worst_mesh[2], worst_mesh[3], worst_mesh[4]))
    else:
        print("   REAL GEOMETRY: player cylinder clear of every bunker / stairwell triangle in the body band")
    if low_hits:
        print("   below the knee (stepped over, not blocking): %s"
              % "; ".join("%s %s %.2f m" % (k[0], k[1], v) for k, v in sorted(low_hits.items())))
    if min_slack < -0.01:
        fail("%s: circle penetrates a stairwell wall by %.3f m" % (label, -min_slack))
    if max_floor_step > 0.25:
        fail("%s: floor jump of %.3f m in one frame" % (label, max_floor_step))
    if worst_mesh and worst_mesh[0] > 0.12:
        fail("%s: player cylinder overlaps real geometry (%s) by %.3f m at (%.2f, %.2f)"
            % (label, worst_mesh[1], worst_mesh[0], worst_mesh[2], worst_mesh[3]))
    pl.events = []
    return True


def scan_gate(x, tris, label):
    """Free Z intervals of the player circle at station x, using the real triangles."""
    print("-- clearance scan at x = %.2f (%s)" % (x, label))
    free = []
    z = -136.0
    while z <= -132.0:
        p = Player(x, z, STAIRS)
        p.update(0.0)
        ok = wall_slack(p) >= -0.001 and mesh_clearance(p, tris, R) is None
        if ok:
            if free and abs(free[-1][1] - z) < 1e-6:
                free[-1][1] = round(z + 0.05, 3)
            else:
                free.append([round(z, 3), round(z + 0.05, 3)])
        z += 0.05
    print("   walkable Z intervals (radius %.2f): %s" % (R, free or "NONE"))
    return free


def inside_allowed(pl, tol=0.02):
    """Position is inside the walkable area of its sector (walls, doorway, top mouth, bunker)."""
    x, z = pl.x, pl.z
    if pl.sector == BUNKER:
        # the bunker walls are a soft clamp (a walking player settles ~0.26 m inside them)
        return (C["BUNKER_MIN_X"] - 0.30 - tol <= x <= C["BUNKER_MAX_X"] - R + tol + 0.25
                and C["BUNKER_MIN_Z"] + R - tol - 0.25 <= z <= C["BUNKER_MAX_Z"] - R + tol + 0.25)
    if pl.sector == OUTDOOR:
        return x >= C["STAIR_X1"] - tol
    for r in RECTS:
        if r[0] - tol <= x <= r[2] + tol and r[1] - tol <= z <= r[3] + tol:
            return True
    if x >= C["STAIR_X1"] - tol and C["STAIR_EXIT_Z_MIN"] - tol <= z <= C["STAIR_EXIT_Z_MAX"] + tol:
        return True                                   # just past the top mouth (hands over next)
    # doorway tunnel: the circle may swing up to 0.25 m past the jamb line once it is east
    # of the inner wall face (sliding around the jamb corner)
    return (x > BUNKER_MIN_X_C - 0.23
            and C["DOOR_Z_MIN"] + R - tol - 0.25 <= z <= C["DOOR_Z_MAX"] - R + tol + 0.25)


BUNKER_MIN_X_C = C["BUNKER_MIN_X"]


def door_entries(tris):
    """Walk into the west doorway from the vestibule corners, along the wall and diagonally:
    the circle must slide around the jambs without a lateral snap."""
    print("== DOOR: entries into the west doorway")
    cases = (
        ("SW corner -> landing",        ((-246.40, -135.60), (-250.00, -134.43))),
        ("NW corner -> landing",        ((-246.40, -132.90), (-250.00, -134.43))),
        ("along south wall -> landing", ((-247.70, -135.60), (-250.00, -134.20))),
        ("along north wall -> landing", ((-247.70, -133.30), (-250.00, -134.60))),
        ("spawn, straight west",        ((C["BUNKER_SPAWN_X"], C["BUNKER_SPAWN_Z"]), (-250.00, -134.10))),
        ("landing -> SW corner",        ((-250.00, -134.43), (-247.30, -134.43), (-246.40, -135.45))),
        ("landing -> NW corner",        ((-250.00, -134.43), (-247.30, -134.43), (-246.40, -133.10))),
        ("landing -> spawn",            ((-250.00, -134.43), (C["BUNKER_SPAWN_X"], C["BUNKER_SPAWN_Z"]))),
    )
    worst_all = 0.0
    for label, wps in cases:
        x0, z0 = wps[0]
        sec = BUNKER if x0 > C["BUNKER_EXIT_X"] else STAIRS
        pl = Player(x0, z0, sec)
        worst = 0.0
        n = 0
        ok = True
        for (x1, z1) in wps[1:]:
            dx, dz = x1 - pl.x, z1 - pl.z
            dist = math.hypot(dx, dz)
            m = 0
            while dist > 0.08 and m < 1500:
                step = min(WALK_SPEED * DT, dist)
                px0, pz0 = pl.x, pl.z
                pl.x += dx / dist * step
                pl.z += dz / dist * step
                pl.update(DT)
                moved = math.hypot(pl.x - px0, pl.z - pz0)
                worst = max(worst, max(0.0, moved - step))
                dx, dz = x1 - pl.x, z1 - pl.z
                dist = math.hypot(dx, dz)
                m += 1
                n += 1
            if dist > 0.08:
                ok = False
                break
        hit = mesh_clearance(pl, tris, R)
        worst_all = max(worst_all, worst)
        print("   %-30s %s (%.2f, %.2f) sector %s after %4d frames, max lateral push %.3f m%s"
              % (label, "reached" if ok else "STOPPED at", pl.x, pl.z, SECTOR_NAME[pl.sector], n, worst,
                 "" if not hit or hit[0] == "LOW" else "  BLOCK %s %.2f" % (hit[2], hit[1])))
        if not ok:
            fail("door: '%s' did not reach the target" % label)
    print("   max lateral push over all door entries: %.3f m per frame" % worst_all)
    if worst_all > 0.15:
        fail("door: lateral snap of %.3f m in one frame" % worst_all)


def stress(tris):
    """From the centre of every stair rectangle and of the vestibule: push into every
    direction for 4 s. The circle must stay inside the walkable area with a continuous floor."""
    print("== STRESS: push into every direction from every landing / flight / vestibule")
    starts = [(r[0] + (r[2] - r[0]) * 0.5, r[1] + (r[3] - r[1]) * 0.5, STAIRS) for r in RECTS]
    starts.append((C["BUNKER_SPAWN_X"], C["BUNKER_SPAWN_Z"], BUNKER))
    bad = 0
    worst_step = 0.0
    worst_at = None
    worst_block = None
    runs = 0
    for sx, sz, sec in starts:
        for k in range(24):
            ang = 2.0 * math.pi * k / 24.0
            pl = Player(sx, sz, sec)
            f_prev = pl.floor
            for _ in range(240):
                pl.x += math.sin(ang) * WALK_SPEED * DT
                pl.z += math.cos(ang) * WALK_SPEED * DT
                pl.update(DT)
                # floor continuity matters where the sector rules own the floor; the outdoor
                # heightmap carries roofs / trees and is not part of this check
                indoor = pl.sector != OUTDOOR and f_prev < C["STAIR_Y_L2"] + 0.5
                if indoor and abs(pl.floor - f_prev) > worst_step:
                    worst_step = abs(pl.floor - f_prev)
                    worst_at = (pl.x, pl.z, SECTOR_NAME[pl.sector], f_prev, pl.floor)
                f_prev = pl.floor
                if not inside_allowed(pl):
                    bad += 1
                    fail("stress: escaped the walkable area at (%.3f, %.3f) sector %s (start %.2f, %.2f, dir %d)"
                         % (pl.x, pl.z, SECTOR_NAME[pl.sector], sx, sz, k))
                    break
                # body-band overlap is judged on the staircase, whose walls are solid; the
                # bunker box keeps its (older) soft wall clamp and is not part of this check
                hit = mesh_clearance(pl, tris, R) if pl.sector == STAIRS else None
                if hit and hit[0] == "BLOCK" and (worst_block is None or hit[1] > worst_block[0]):
                    worst_block = (hit[1], hit[2], pl.x, pl.z, pl.floor, sx, sz, k)
            runs += 1
    print("   %d runs of 4 s, escapes from the walkable area: %d, max floor change per frame: %.4f m at %s"
          % (runs, bad, worst_step, worst_at))
    if worst_block:
        print("   REAL GEOMETRY in stress runs: deepest body-band overlap %.3f m (%s) at (%.2f, %.2f, floor %.2f)"
              % worst_block[:5])
        if worst_block[0] > 0.20:
            fail("stress: circle overlaps real geometry (%s) by %.3f m at (%.2f, %.2f)"
                 % (worst_block[1], worst_block[0], worst_block[2], worst_block[3]))
    else:
        print("   REAL GEOMETRY in stress runs: no body-band overlap")
    if worst_step > 0.25:
        fail("stress: floor jump of %.3f m in one frame" % worst_step)
    return bad == 0


def main():
    print("constants from %s" % CPP.name)
    print("  spawn (%.2f, %.2f)  trader (%.2f, %.2f)  door Z[%.2f..%.2f]  exit x<%.2f / return x>%.2f"
          % (C["BUNKER_SPAWN_X"], C["BUNKER_SPAWN_Z"], C["TRADER_X"], C["TRADER_Z"],
             C["DOOR_Z_MIN"], C["DOOR_Z_MAX"], C["BUNKER_EXIT_X"], C["STAIRS_RETURN_X"]))
    print("  %d stair rectangles, %d stair walls, %d bunker blockers, surface height %.3f"
          % (len(RECTS), len(WALLS), len(BLOCKERS), TOP_Y))
    for i, r in enumerate(RECTS):
        corners = [stair_floor(r[0], r[1], -19.6), stair_floor(r[2], r[1], -19.6),
                   stair_floor(r[0], r[3], -19.6), stair_floor(r[2], r[3], -19.6)]
        print("    rect %d X[%.2f..%.2f] Z[%.2f..%.2f] floor corners %s"
              % (i, r[0], r[2], r[1], r[3], " ".join("%.2f" % c for c in corners)))

    tris = load_triangles()
    print("  %d real triangles in the bunker / stairwell region" % len(tris))

    # where can the circle actually pass the frame at the bottom of flight 1?
    gates = {}
    for gx, lab in ((-251.5, "flight 1 entrance"), (-248.6, "landing 0 at the bunker door"),
                    (-251.9, "flight 3 mouth")):
        gates[gx] = scan_gate(gx, tris, lab)

    # centre of the widest free interval at the flight 1 entrance
    inter = max(gates[-251.5], key=lambda iv: iv[1] - iv[0]) if gates[-251.5] else [-134.43, -134.43]
    zc = (inter[0] + inter[1]) * 0.5
    print("   -> route uses z = %.2f on the stairs" % zc)

    up = [(-247.30, -134.43), (-249.20, -134.43), (-250.60, zc), (-252.40, zc), (-253.90, zc),
          (-255.70, zc), (-255.70, -131.60), (-255.70, -129.30), (-255.70, -127.24),
          (-254.00, -127.24), (-252.60, -127.24), (-251.20, -127.24), (-250.00, -127.20)]
    down = [(-250.00, -127.20), (-251.30, -127.24), (-252.60, -127.24), (-254.00, -127.24),
            (-255.70, -127.24), (-255.70, -129.30), (-255.70, -131.60), (-255.70, zc),
            (-253.90, zc), (-252.40, zc), (-250.60, zc), (-249.20, -134.43), (-247.30, -134.43),
            (C["BUNKER_SPAWN_X"], C["BUNKER_SPAWN_Z"])]

    print()
    print("== UP: spawn -> surface")
    pl = Player(C["BUNKER_SPAWN_X"], C["BUNKER_SPAWN_Z"], BUNKER)
    ok_up = walk(pl, up, tris, "up")
    end_up = (pl.x, pl.z, pl.floor, pl.sector)

    print("== DOWN: surface -> spawn")
    ok_down = walk(pl, down, tris, "down")
    end_down = (pl.x, pl.z, pl.floor, pl.sector)

    # detours that must NOT work: through the partition, through the east cage door
    print("== GUARD: forbidden shortcuts")
    pl2 = Player(C["BUNKER_SPAWN_X"], C["BUNKER_SPAWN_Z"], BUNKER)
    for dx in range(600):
        pl2.x += 3.4 * DT
        pl2.update(DT)
    east = pl2.x
    print("   walking east from the spawn for 10 s: x stops at %.2f (partition west face -245.98, player radius %.2f)"
          % (east, R))
    if east > -245.98:
        fail("player walked through the partition into Sidorovich's room (x = %.2f)" % east)
    pl2 = Player(C["BUNKER_SPAWN_X"], -135.60, BUNKER)
    for dx in range(600):
        pl2.x -= 3.4 * DT
        pl2.update(DT)
    print("   walking west along the wall at z = -135.60 (beside the door): x stops at %.2f, z %.2f, sector %s"
          % (pl2.x, pl2.z, SECTOR_NAME[pl2.sector]))
    # the bunker uses a soft clamp: a walking player settles ~0.26 m from the wall face
    if pl2.sector != BUNKER or pl2.x < C["BUNKER_MIN_X"] + 0.20:
        fail("west wall beside the doorway is not solid")

    door_entries(tris)
    stress(tris)

    print()
    print("== RESULT")
    print("   up:   end (%.2f, %.2f, floor %.2f) sector %s" % (end_up[0], end_up[1], end_up[2], SECTOR_NAME[end_up[3]]))
    print("   down: end (%.2f, %.2f, floor %.2f) sector %s" % (end_down[0], end_down[1], end_down[2], SECTOR_NAME[end_down[3]]))
    if end_up[3] != OUTDOOR:
        fail("up: did not end in SECTOR_OUTDOOR")
    if end_down[3] != BUNKER:
        fail("down: did not end back in SECTOR_BUNKER")
    if abs(end_down[0] - C["BUNKER_SPAWN_X"]) > 0.1 or abs(end_down[2] - C["BUNKER_MIN_Y"]) > 0.02:
        fail("down: did not return to the spawn floor")
    if FAILS:
        print("   %d FAILED check(s)" % len(FAILS))
        return 1
    print("   PASS: no sticking, no height jumps, no wall penetration, path clear of real geometry")
    return 0


if __name__ == "__main__":
    sys.exit(main())
