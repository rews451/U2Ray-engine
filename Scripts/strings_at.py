#!/usr/bin/env python3
"""strings_at.py - print printable strings (>=4 chars) with offsets:  python strings_at.py <file> [minlen] [maxcount]"""
import re
import sys

data = open(sys.argv[1], "rb").read()
minlen = int(sys.argv[2]) if len(sys.argv) > 2 else 4
maxc = int(sys.argv[3]) if len(sys.argv) > 3 else 400
n = 0
for m in re.finditer(rb"[\x20-\x7e]{%d,}" % minlen, data):
    print("%08x  %s" % (m.start(), m.group(0).decode("ascii")))
    n += 1
    if n >= maxc:
        break
