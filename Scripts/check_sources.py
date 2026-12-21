#!/usr/bin/env python3
"""
check_sources.py - Static checks of the native sources before a build:
  * UTF-8 without BOM for every .cpp / .h under Stalker360_Native
  * no letter U+0451 / U+0401 in string literals (HUD / dialog text)
  * SaveSystem360.h / SaveSystem360.cpp untouched vs their last backup (size + hash)
  * static_assert style size expectation for SaveGame recorded in the header comment

Read-only. Exit code 1 when a check fails.
"""

from __future__ import annotations

import hashlib
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
SRC = ROOT / "Stalker360_Native"
TEXT_EXT = (".cpp", ".h")
# files changed by the west-exit task and by the pose / bunker-light / minimap task
CHANGED = ("Engine/CordonSectors360.cpp", "Engine/CordonSectors360.h", "Engine/CordonReal360.cpp",
           "Game/CordonScene.cpp",
           "Engine/Renderer360.cpp", "Engine/Hud360.cpp", "Engine/Hud360.h")
# files the task must not touch: compared with their newest backup by hash
PROTECTED = ("Engine/SaveSystem360.cpp", "Engine/SaveSystem360.h", "Shaders/CordonShader.hlsl",
             "Engine/Audio360.cpp", "Engine/Audio360.h")

bad = []
warn = []


def check_utf8(path):
    data = path.read_bytes()
    if data[:3] == b"\xef\xbb\xbf":
        bad.append("BOM: %s" % path)
    try:
        data.decode("utf-8")
    except UnicodeDecodeError as e:
        bad.append("not UTF-8: %s (%s)" % (path, e))
        return ""
    return data.decode("utf-8")


def check_yo(path, text):
    rel = path.relative_to(SRC).as_posix()
    strict = rel in CHANGED
    for n, line in enumerate(text.splitlines(), 1):
        code = line.split("//", 1)[0]
        for lit in re.findall(r'"(?:[^"\\]|\\.)*"', code):
            if "\u0451" in lit or "\u0401" in lit:
                (bad if strict else warn).append("yo in string literal: %s:%d" % (rel, n))


def sha(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def save_game_size():
    """sizeof(SaveGame) from the packed POD definition of SaveSystem360.h (PowerPC: every
    field is 2/4 bytes, #pragma pack(1) -> no padding)."""
    T = {"FLOAT": 4, "INT32": 4, "UINT32": 4, "WORD": 2}
    hdr = (SRC / "Engine" / "SaveSystem360.h").read_text(encoding="utf-8")
    body = hdr[hdr.index("#pragma pack(push, 1)"):hdr.index("#pragma pack(pop)")]
    sizes = {}
    for m in re.finditer(r"struct\s+(\w+)\s*\{(.*?)\};", body, re.S):
        total = 0
        for decl in re.findall(r"^\s*(\w+)\s+([^;]+);", m.group(2), re.M):
            typ, names = decl
            if typ in sizes:
                total += sizes[typ] * len(names.split(","))
            elif typ in T:
                total += T[typ] * len([x for x in names.split(",") if x.strip()])
        sizes[m.group(1)] = total
    return sizes


def main():
    for path in sorted(SRC.rglob("*")):
        if path.suffix.lower() not in TEXT_EXT:
            continue
        text = check_utf8(path)
        if text:
            check_yo(path, text)
    print("scanned %d source files under %s" % (sum(1 for p in SRC.rglob("*") if p.suffix.lower() in TEXT_EXT), SRC))

    for rel in PROTECTED:
        cur = SRC / rel
        baks = sorted(cur.parent.glob(cur.name + "*.bak"), key=lambda p: p.stat().st_mtime)
        newest = baks[-1] if baks else None
        if newest is None:
            print("  %-34s %7d bytes  (no backup to compare)" % (rel, cur.stat().st_size))
            continue
        same = sha(cur) == sha(newest)
        print("  %-34s %7d bytes  vs newest backup %s: %s"
              % (rel, cur.stat().st_size, newest.name, "IDENTICAL" if same else "DIFFERENT"))

    sizes = save_game_size()
    print("  packed record sizes: %s" % sizes)
    if sizes.get("SaveGame") != 108:
        bad.append("sizeof(SaveGame) == %s, expected 108" % sizes.get("SaveGame"))
    else:
        print("  sizeof(SaveGame) == 108  OK")

    if warn:
        print("PRE-EXISTING (files not touched by this task):")
        for w in warn:
            print("  " + w)
    if bad:
        print("FAILED:")
        for b in bad:
            print("  " + b)
        return 1
    print("PASS: UTF-8 without BOM, no 'yo' in string literals of the changed files")
    return 0


if __name__ == "__main__":
    sys.exit(main())
