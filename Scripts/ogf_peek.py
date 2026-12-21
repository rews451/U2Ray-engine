#!/usr/bin/env python3
"""hexdump + chunk helper for the SoC actor files (read-only).
  python ogf_peek.py ogf <npc>            chunk sizes + hex of bone/motion chunks
  python ogf_peek.py omf <omf stem>       hex of the motion headers
"""
import re
import struct
import sys
from pathlib import Path

PROBE = Path(__file__).resolve().parent.parent / "AssetsRaw" / "CordonReal" / "NPCs" / "_probe"


def chunks(data):
    pos = 0
    while pos + 8 <= len(data):
        cid, csz = struct.unpack_from("<II", data, pos)
        yield cid, data[pos + 8: pos + 8 + csz]
        pos += 8 + csz


def hexd(data, off, n):
    for p in range(off, min(off + n, len(data)), 16):
        row = data[p:p + 16]
        print("%08x  %-48s %s" % (p, " ".join("%02x" % b for b in row),
                                  "".join(chr(b) if 32 <= b < 127 else "." for b in row)))


def strings(data, minlen=4):
    return [(m.start(), m.group(0).decode("ascii")) for m in re.finditer(rb"[\x20-\x7e]{%d,}" % minlen, data)]


cmd = sys.argv[1]
raw = (PROBE / (sys.argv[2] + (".ogf" if cmd == "ogf" else ".omf"))).read_bytes()
for cid, body in chunks(raw):
    print("chunk 0x%X size %d @%d" % (cid, len(body), 0))
    if cmd == "ogf" and cid in (0xD, 0x10, 0x11, 0x12, 0x13):
        hexd(body, 0, 0x180)
        if cid == 0x10:
            ss = strings(body, 4)
            print("  strings: %d; first 12: %s" % (len(ss), [s for _, s in ss[:12]]))
            print("  last 6: %s" % [s for _, s in ss[-6:]])
    if cmd == "omf":
        pass
