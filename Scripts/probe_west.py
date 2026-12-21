#!/usr/bin/env python3
"""probe_west.py - Read-only detail probe. Prints triangles of one mesh inside an AABB,
binned by height (and separately by depth), to identify thin obstacles on the west stair path."""

import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import audit_west_stairs as a  # noqa: E402

BIG = 1e9


def bands(sel, axis, step):
    out = {}
    for t in sel:
        b = a.box(t)
        k = round(int((b[axis] + 100.0) / step) * step - 100.0, 3)
        e = out.setdefault(k, [BIG, BIG, BIG, -BIG, -BIG, -BIG, 0])
        for i in range(3):
            e[i] = min(e[i], b[i]); e[3 + i] = max(e[3 + i], b[3 + i])
        e[6] += 1
    return [out[k] for k in sorted(out)]


def show(rows):
    for e in rows:
        print("    X[%.2f..%.2f] Y[%.2f..%.2f] Z[%.2f..%.2f] n=%d"
              % (e[0], e[3], e[1], e[4], e[2], e[5], e[6]))


def probe(name, region, step=0.25):
    hdr, tris = a.load(name)
    sel = [t for t in tris if a.in_region(a.box(t), region)]
    print("== %s in %s: %d tris" % (name, region, len(sel)))
    print("  -- by height")
    show(bands(sel, 1, step))
    print("  -- by depth (Z)")
    show(bands(sel, 2, 0.25))
    print("  -- by X")
    show(bands(sel, 0, 0.25))


if __name__ == "__main__":
    name = sys.argv[1]
    region = tuple(float(v) for v in sys.argv[2:8])
    step = float(sys.argv[8]) if len(sys.argv) > 8 else 0.25
    probe(name, region, step)
