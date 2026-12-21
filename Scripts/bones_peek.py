#!/usr/bin/env python3
"""bones_peek.py - read-only: exact sequential dump of the OGF bone records (chunk 0xD).
Each record = cstr name, cstr parent, then a numeric block whose size is found from the
offset of the next bone name. Prints the block as hex + floats + u16/u32 so the layout
(length / offset / pose / rot / flags / shape / mass / com) can be established."""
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


def cstr(b, p):
    e = b.index(0, p)
    return b[p:e].decode("cp1251"), e + 1


def is_name(b, p):
    e = b.find(0, p)
    if e < 0 or e - p < 2 or e - p > 40:
        return False
    s = b[p:e]
    return all(48 <= c <= 57 or 97 <= c <= 122 or c == 95 for c in s) and s.startswith(b"bip01")


npc = sys.argv[1]
raw = (PROBE / (npc + ".ogf")).read_bytes()
body = [b for c, b in chunks(raw) if c == 0xD][0]
count = struct.unpack_from("<I", body, 0)[0]
p = 4
recs = []
while p < len(body):
    if not is_name(body, p):
        p += 1
        continue
    name, q = cstr(body, p)
    parent, q = cstr(body, q)
    recs.append((p, name, parent, q))
    p = q
for i, (o, name, parent, q) in enumerate(recs):
    end = recs[i + 1][0] if i + 1 < len(recs) else len(body)
    blk = body[q:end]
    if i >= int(sys.argv[2]) and "--all" not in sys.argv:
        break
    nf = len(blk) // 4
    fl = struct.unpack_from("<%df" % nf, blk, 0)
    print("%2d %-22s <- %-20s block=%d @%d" % (i, name, parent, len(blk), q))
    print("      f: " + " ".join("%9.5f" % f for f in fl))
    print("      u: " + " ".join("%08x" % v for v in struct.unpack_from("<%dI" % nf, blk, 0)))
    if len(blk) % 4:
        print("      tail: %s" % blk[len(blk) // 4 * 4:].hex())
print("bones found:", len(recs), "count field:", count)
