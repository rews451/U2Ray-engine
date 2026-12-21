#!/usr/bin/env python3
"""hexd.py - hex dump of a file region:  python hexd.py <file> <offset> <len>"""
import sys

data = open(sys.argv[1], "rb").read()
off = int(sys.argv[2], 0)
n = int(sys.argv[3], 0)
for p in range(off, min(off + n, len(data)), 16):
    row = data[p:p + 16]
    hx = " ".join("%02x" % b for b in row)
    tx = "".join(chr(b) if 32 <= b < 127 else "." for b in row)
    print("%08x  %-48s %s" % (p, hx, tx))
