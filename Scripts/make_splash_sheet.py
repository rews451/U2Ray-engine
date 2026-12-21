#!/usr/bin/env python3
"""make_splash_sheet.py - stack candidate frames vertically into one PNG for visual comparison."""
import os
import sys

from PIL import Image

src_dir = os.path.join(os.environ["TEMP"], "xenray")
names = ["pick_001.png", "pick_002.png", "pick_003.png", "pick_004.png"]
ims = [Image.open(os.path.join(src_dir, n)).resize((640, 360)) for n in names]
sheet = Image.new("RGB", (640, 360 * len(ims)), (0, 0, 0))
for i, im in enumerate(ims):
    sheet.paste(im, (0, i * 360))
out = os.path.join(src_dir, "pick_sheet.png")
sheet.save(out)
print(out)
