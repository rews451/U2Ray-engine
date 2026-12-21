#!/usr/bin/env python3
"""omf_names.py - read-only: find motion-name-like strings in an OMF and print the bytes that
follow them (chunk ids / sizes / counts) so the motion header layout can be established.
  python omf_names.py <omf stem> [minlen]"""
import re
import struct
import sys
from pathlib import Path

PROBE = Path(__file__).resolve().parent.parent / "AssetsRaw" / "CordonReal" / "NPCs" / "_probe"
raw = (PROBE / (sys.argv[1] + ".omf")).read_bytes()
minlen = int(sys.argv[2]) if len(sys.argv) > 2 else 5
# a name is followed by a 0 byte and followed by what looks like a small chunk id / counts
seen = 0
for m in re.finditer(rb"[a-z][a-z0-9_]{%d,}\x00" % (minlen - 1), raw):
    o = m.end()
    nxt = raw[o:o + 24]
    # heuristic: next 4 bytes = small u32 (<= 64) then u32 1 or small
    a, b = struct.unpack_from("<II", nxt, 0) if len(nxt) >= 8 else (999, 999)
    if a <= 64 and b <= 70000:
        before = raw[max(0, m.start() - 12):m.start()]
        print("%08x  %-28s  before=%s  after=%s" % (m.start(), m.group(0)[:-1].decode(), before.hex(" "), nxt[:16].hex(" ")))
        seen += 1
        if seen >= 80:
            break
print("total", seen)
