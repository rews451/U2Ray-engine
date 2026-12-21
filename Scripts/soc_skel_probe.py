#!/usr/bin/env python3
"""
soc_skel_probe.py - READ-ONLY probe of the skeletal blocks of the SoC actor .ogf files and of
the .omf animation files inside gamedata.db* (chunk-1 index tables + seek() reads only).
Prints the chunk tree with sizes so the bone / bind / motion layouts can be decoded.
Nothing is written into the project.
"""

from __future__ import annotations

import struct
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import export_soc_npcs as ex  # noqa: E402
import extract_soc_sounds as ess  # noqa: E402

OGF_NAMES = {
    0x1: "HEADER", 0x2: "TEXTURE", 0x3: "VERTICES", 0x4: "INDICES", 0x5: "SMAPGROUPS", 0x6: "SWIDATA",
    0x7: "VCONTAINER", 0x8: "ICONTAINER", 0x9: "CHILDREN", 0xA: "TREE_DEF", 0xB: "TREE_DEF2",
    0xC: "BONE", 0xD: "IKDATA", 0xE: "BBIND", 0xF: "S_SHEMA", 0x10: "S_MOTIONS", 0x11: "S_BONEPART",
    0x12: "S_IKDATA",
}
OMF_NAMES = {
    0x1: "Skelet", 0x2: "Skelet2", 0x3: "S_MOTIONS", 0x4: "HighMarks", 0x5: "Kuids",
    0x11: "Motion_Def", 0x12: "Motion_Keys", 0x13: "Motion_Marks", 0x14: "Bone_E",
}


def index_table():
    """name -> (db_path, ptr, comp_sz, real_sz) for every entry, later archives override."""
    back = ess.make_ru_back_table()
    found = {}
    for db_path in sorted(ex.SOC_DIR.glob("gamedata.db*")):
        with open(db_path, "rb") as f:
            _, csz0 = struct.unpack("<II", f.read(8))
            f.seek(8 + csz0)
            _, csz1 = struct.unpack("<II", f.read(8))
            raw = f.read(csz1)
        if len(raw) < 4:
            continue
        dec = ess.decrypt_ru(raw, back)
        ulen = struct.unpack("<I", dec[:4])[0]
        if ulen == 0 or ulen > 20_000_000:
            continue
        tbl = ess.lzhuf_decompress(dec[4:], ulen)
        pos = 0
        while pos + 2 <= len(tbl):
            elen = struct.unpack_from("<H", tbl, pos)[0]
            if elen == 0 or pos + 2 + elen > len(tbl):
                break
            ent = tbl[pos + 2: pos + 2 + elen]
            pos += 2 + elen
            if len(ent) < 16:
                continue
            real_sz, comp_sz, _crc = struct.unpack_from("<III", ent, 0)
            ptr = struct.unpack_from("<I", ent, len(ent) - 4)[0]
            found[ent[12:-4].decode("cp1251", errors="replace").lower()] = (db_path, ptr, comp_sz, real_sz)
    return found


def tree(data, names, depth=0, max_depth=3, prefix=""):
    pos = 0
    out = []
    idx = 0
    while pos + 8 <= len(data):
        cid, csz = struct.unpack_from("<II", data, pos)
        pos += 8
        body = data[pos: pos + csz]
        out.append("%s[%d] 0x%X %-12s size=%d" % ("  " * depth, idx, cid, names.get(cid & 0x7FFFFFFF, "?"), csz))
        if depth < max_depth and (cid & 0x7FFFFFFF) in (0x9, 0x3):
            out += tree(body, names, depth + 1, max_depth)
        pos += csz
        idx += 1
        if csz == 0:
            break
    return out


def main():
    idx = index_table()
    print("index: %d entries" % len(idx))
    omfs = sorted(n for n in idx if n.endswith(".omf"))
    print(".omf files: %d" % len(omfs))
    for n in omfs:
        if any(k in n for k in ("trader", "bandit", "neytral", "novice", "stalker_idle", "idle", "sit", "trade")):
            print("   %-48s %9d bytes" % (n, idx[n][3]))

    cache = Path(ex.RAW_DIR) / "_probe"
    cache.mkdir(parents=True, exist_ok=True)
    for npc_id, ogf in ex.TARGETS:
        e = idx[ogf.lower()]
        raw = ex.read_entry((e[0], ogf, e[1], e[2], e[3]))
        (cache / (npc_id + ".ogf")).write_bytes(raw)
        print("== %s  %s  %d bytes" % (npc_id, ogf, len(raw)))
        print("\n".join(tree(raw, OGF_NAMES, 0, 0)))

    for want in sys.argv[1:]:
        key = want.lower()
        if key not in idx:
            print("not in index:", want)
            continue
        e = idx[key]
        raw = ex.read_entry((e[0], key, e[1], e[2], e[3]))
        (cache / Path(key).name).write_bytes(raw)
        print("== %s  %d bytes" % (key, len(raw)))
        print("\n".join(tree(raw, OMF_NAMES, 0, 2)))


if __name__ == "__main__":
    main()
