#!/usr/bin/env python3
"""make_menu_bg.py - SoC-style main menu backdrop for Stalker360_Native.

Renders a dark-gray radial gradient with a soft vignette (the S.T.A.L.K.E.R. SoC
2007 main-menu look), 1280x720 content padded into a 2048x1024 black pow2 canvas
and encoded as DXT1 with a full mip chain (menu_bg.t360) via convert_tex.py.

Output (both copies, the deploy script syncs native Data -> Build anyway):
  Stalker360_Native/Data/Menu/menu_bg.t360
  Build/Data/Menu/menu_bg.t360

The engine falls back to a built-in gradient quad when the file is absent.
"""

import sys
from pathlib import Path

from PIL import Image

SCRIPTS = Path(__file__).resolve().parent
ROOT = SCRIPTS.parent
sys.path.insert(0, str(SCRIPTS))
import convert_tex  # noqa: E402

CANVAS_W, CANVAS_H = 2048, 1024
CONTENT_W, CONTENT_H = 1280, 720
OUT_NATIVE = ROOT / "Stalker360_Native" / "Data" / "Menu" / "menu_bg.t360"
OUT_BUILD = ROOT / "Build" / "Data" / "Menu" / "menu_bg.t360"

# small model, upscaled with bicubic (smooth, banding-free after DXT1)
MW, MH = 160, 90
CX, CY = 0.5, 0.46          # vignette centre (slightly above screen centre)
CENTER_RGB = (52, 50, 46)   # dark warm gray at the centre
EDGE_RGB = (22, 21, 20)     # darker towards the edges
CORNER_RGB = (9, 9, 8)      # near-black corners (vignette)


def lerp(a, b, t):
    return a + (b - a) * t


def make_gradient():
    img = Image.new("RGB", (MW, MH))
    px = img.load()
    for y in range(MH):
        # normalized elliptical distance, 1.0 at the farthest corner
        ny = (y / (MH - 1) - CY) * 1.18
        for x in range(MW):
            nx = x / (MW - 1) - CX
            r = (nx * nx + ny * ny) ** 0.5
            if r >= 1.0:
                cr, cg, cb = CORNER_RGB
            else:
                # two stops: centre -> edge -> corner
                if r < 0.55:
                    t = r / 0.55
                    cr = lerp(CENTER_RGB[0], EDGE_RGB[0], t)
                    cg = lerp(CENTER_RGB[1], EDGE_RGB[1], t)
                    cb = lerp(CENTER_RGB[2], EDGE_RGB[2], t)
                else:
                    t = (r - 0.55) / 0.45
                    cr = lerp(EDGE_RGB[0], CORNER_RGB[0], t)
                    cg = lerp(EDGE_RGB[1], CORNER_RGB[1], t)
                    cb = lerp(EDGE_RGB[2], CORNER_RGB[2], t)
            px[x, y] = (int(cr), int(cg), int(cb))
    return img.resize((CONTENT_W, CONTENT_H), Image.BICUBIC)


def main() -> int:
    content = make_gradient()
    canvas = Image.new("RGB", (CANVAS_W, CANVAS_H), (0, 0, 0))
    canvas.paste(content, (0, 0))

    tmp = OUT_NATIVE.parent / "_menu_bg_padded.png"
    OUT_NATIVE.parent.mkdir(parents=True, exist_ok=True)
    canvas.save(tmp)
    for out in (OUT_NATIVE, OUT_BUILD):
        out.parent.mkdir(parents=True, exist_ok=True)
        w, h, mips, nbytes = convert_tex.convert_image_to_t360(tmp, out, fmt_name="dxt1", max_size=2048)
        assert (w, h) == (CANVAS_W, CANVAS_H)
        print("texture: %s  %dx%d mips=%d bytes=%d" % (out, w, h, mips, nbytes))
    tmp.unlink()
    return 0


if __name__ == "__main__":
    sys.exit(main())
