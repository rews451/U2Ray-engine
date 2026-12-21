#!/usr/bin/env python3
"""profile_west.py - Read-only: real walking surface along the staircase centre lines.

For every sample point the highest up-facing triangle below eye level is evaluated at the
point (2D containment + plane height) over every mesh of the manifest, and compared with the
ramp model of CordonSectors360.cpp (via sim_west_exit). The hidden west door leaf and the
ceiling / roof faces above the player are excluded by the height cut.
"""

from __future__ import annotations

import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import audit_west_stairs as a  # noqa: E402
import sim_west_exit as s  # noqa: E402

MANIFEST = a.MESH_DIR.parent / "village_manifest.txt"


def manifest_meshes():
    names = []
    for line in MANIFEST.read_text(encoding="utf-8", errors="replace").splitlines():
        if line.startswith("mesh "):
            parts = line.split()
            names.append(parts[1].split("/")[-1])
    return names


def tri_height(t, px, pz):
    """Height of the triangle plane at (px, pz) or None when the point is outside (2D)."""
    (x0, y0, z0), (x1, y1, z1), (x2, y2, z2) = [(v[0], v[1], v[2]) for v in t]
    d = (z1 - z2) * (x0 - x2) + (x2 - x1) * (z0 - z2)
    if abs(d) < 1e-9:
        return None
    u = ((z1 - z2) * (px - x2) + (x2 - x1) * (pz - z2)) / d
    v = ((z2 - z0) * (px - x2) + (x0 - x2) * (pz - z2)) / d
    w = 1.0 - u - v
    if u < -1e-6 or v < -1e-6 or w < -1e-6:
        return None
    return u * y0 + v * y1 + w * y2


def main():
    names = manifest_meshes()
    region = (-258.0, -25.2, -137.0, -247.0, -19.0, -125.0)
    tris = []
    for n in names:
        try:
            hdr, tt = a.load(n)
        except (FileNotFoundError, AssertionError):
            continue
        for t in tt:
            if n.startswith("mtl_mtl_walls2_1") and max(v[0] for v in t) < s.WEST_LEAF_X:
                continue
            if t[0][4] < 0.5:                       # up-facing only (vertex normal .y)
                continue
            b = a.box(t)
            if a.in_region(b, region) and b[1] <= -19.0:
                tris.append(t)
    print("up-facing triangles below -19.0 in the stairwell region: %d" % len(tris))

    def surface(x, z, below):
        best = None
        for t in tris:
            h = tri_height(t, x, z)
            if h is not None and h <= below and (best is None or h > best):
                best = h
        return best

    lines = (
        ("flight 1 (west), z=-134.40", [(-251.2 + 0.1 * i, -134.40) for i in range(37)]),
        ("flight 2 (+Z), x=-255.70", [(-255.70, -133.4 + 0.2 * i) for i in range(27)]),
        ("flight 3 (east), z=-127.24", [(-254.6 + 0.1 * i, -127.24) for i in range(38)]),
        ("door -> landing 0, z=-134.43", [(-247.6 - 0.1 * i, -134.43) for i in range(42)]),
    )
    for label, pts in lines:
        print("-- %s" % label)
        worst = 0.0
        for (x, z) in pts:
            model = s.stair_floor(x, z, s.terrain(x, z))
            real = surface(x, z, model + 0.60)       # floor candidate: just above the model
            over = surface(x, z, -19.0)              # anything above it: lamps, lintels, rails
            if real is None:
                print("   x=%7.2f z=%8.2f  real   none    model %7.3f" % (x, z, model))
                continue
            diff = model - real
            worst = max(worst, abs(diff))
            note = "" if (over is None or over - real < 0.30) else "   overhead face at %.3f" % over
            print("   x=%7.2f z=%8.2f  real %7.3f  model %7.3f  diff %+6.3f%s" % (x, z, real, model, diff, note))
        print("   max |model - real| = %.3f m" % worst)

    # real nosing points: the walking surface in fine steps, printed when it changes by > 4 cm
    print("== REAL TREADS (centre lines, 2 cm steps)")
    fine = (
        ("F1 by x, z=-134.40", [(-254.9 + 0.02 * i, -134.40) for i in range(175)], 0),
        ("F2 by z, x=-255.70", [(-255.70, -133.5 + 0.02 * i) for i in range(270)], 1),
        ("F3 by x, z=-127.24", [(-254.9 + 0.02 * i, -127.24) for i in range(175)], 0),
    )
    for label, pts, axis in fine:
        print("-- %s" % label)
        ref = None
        for (x, z) in pts:
            model = s.stair_floor(x, z, s.terrain(x, z))
            real = surface(x, z, model + 0.60)
            if real is None:
                continue
            if ref is None or abs(real - ref[1]) > 0.04:
                if ref is not None:
                    print("      .. %-8.2f  y %7.3f" % (ref[2], ref[1]))
                print("   %-8.2f  y %7.3f" % (x if axis == 0 else z, real), end="")
                ref = [x if axis == 0 else z, real, x if axis == 0 else z]
            else:
                ref[2] = x if axis == 0 else z
        if ref is not None:
            print("      .. %-8.2f  y %7.3f" % (ref[2], ref[1]))


if __name__ == "__main__":
    main()
