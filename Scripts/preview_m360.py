#!/usr/bin/env python3
"""preview_m360.py - read-only helper: render front / side silhouettes of .m360 meshes into a PNG.
  python preview_m360.py <out.png> <label>=<m360>[,<m360>...] ..."""
import struct
import sys

from PIL import Image, ImageDraw


def load(path):
    blob = open(path, "rb").read()
    magic, ver, vc, ic = struct.unpack_from(">IIII", blob, 0)
    verts = [struct.unpack_from(">8f", blob, 48 + i * 32)[:3] for i in range(vc)]
    inds = struct.unpack_from(">%dH" % ic, blob, 48 + vc * 32)
    tris = [inds[i:i + 3] for i in range(0, ic, 3)]
    return verts, tris


def render(items, path, scale=260, height=2.1):
    views = ("front", "side")
    cell_w, cell_h = int(1.4 * scale), int(height * scale) + 30
    img = Image.new("RGB", (cell_w * len(views) * len(items), cell_h), (28, 28, 30))
    d = ImageDraw.Draw(img)
    for k, (label, meshes) in enumerate(items):
        for vi, view in enumerate(views):
            ox = (k * len(views) + vi) * cell_w
            allv, allt = [], []
            for m in meshes:
                v, t = load(m)
                base = len(allv)
                allv += v
                allt += [(a + base, b + base, c + base) for a, b, c in t]
            # painter: far to near
            def depth(tri):
                return sum(allv[i][0 if view == "front" else 2] for i in tri) / 3.0
            for tri in sorted(allt, key=depth, reverse=(view == "front")):
                pts = []
                for i in tri:
                    x, y, z = allv[i]
                    u = (x if view == "front" else -z) if view == "front" else -z
                    pts.append((ox + cell_w * 0.5 + u * scale, cell_h - 10 - (y - (min(v[1] for v in allv))) * scale))
                nz = abs(sum((allv[tri[1]][a] - allv[tri[0]][a]) * (allv[tri[2]][a + 0] - allv[tri[0]][a]) for a in range(1))) + 0.2
                shade = int(90 + 120 * min(1.0, nz))
                d.polygon(pts, fill=(shade, shade, int(shade * 0.8)))
            # 1 m reference lines
            y0 = cell_h - 10 - (0 - min(v[1] for v in allv)) * scale
            for h in (0.5, 1.0, 1.5, 2.0):
                yy = y0 - h * scale
                d.line([(ox + 4, yy), (ox + 24, yy)], fill=(200, 60, 60))
                d.text((ox + 26, yy - 6), "%.1f" % h, fill=(200, 90, 90))
            d.text((ox + 8, 6), "%s %s" % (label, view), fill=(230, 230, 120))
    img.save(path)


items = []
for arg in sys.argv[2:]:
    label, files = arg.split("=")
    items.append((label, files.split(",")))
render(items, sys.argv[1])
print("wrote", sys.argv[1])
