#!/usr/bin/env python3
"""probe_sector_budget.py — exact budget count for candidate sector bounds.

Counts visuals / tris / unique textures inside candidate rectangles (excluding
tree trunks, which the pilot export skips anyway), so the expansion fits the
Xenos frame budget.
"""

from __future__ import annotations

import struct
import sys
from collections import defaultdict
from pathlib import Path

SCRIPTS = Path(__file__).resolve().parent
sys.path.insert(0, str(SCRIPTS))
import inspect_soc_cordon as isc  # noqa: E402

CUR_X0, CUR_X1 = -305.0, -85.0
CUR_Z0, CUR_Z1 = -245.0, -25.0

CANDIDATES = [
    ("road+ATP full X[-85..140] Z[-245..30]", -85.0, 140.0, -245.0, 30.0),
    ("road+ATP cut  X[-85..140] Z[-245..-25]", -85.0, 140.0, -245.0, -25.0),
    ("ATP only  X[40..140]  Z[-125..25]", 40.0, 140.0, -125.0, 25.0),
]


def main() -> int:
    back = isc.ess.make_ru_back_table()
    entries = isc.scan_escape_entries(back)

    lvl = isc.read_entry(entries["levels\\l01_escape\\level"])
    shaders: list[str] = []
    visual_chunks = []

    for cid, _comp, buf, s, e in isc.iter_chunks(lvl):
        if cid == 2 and (e - s) >= 4:
            cnt = struct.unpack_from("<I", buf, s)[0]
            p = s + 4
            for _ in range(cnt):
                nul = buf.find(b"\x00", p, e)
                if nul < 0:
                    break
                shaders.append(buf[p:nul].decode("cp1251", errors="replace"))
                p = nul + 1
        elif cid == 3:
            for _v, _c, vbuf, vs, ve in isc.iter_chunks(buf, s, e):
                visual_chunks.append((vbuf, vs, ve))

    rows = []
    for vbuf, vs, ve in visual_chunks:
        otype = sh_id = None
        bmin = bmax = None
        tris = 0
        for ocid, _oc, obuf, os_, oe in isc.iter_chunks(vbuf, vs, ve):
            if ocid == 1 and (oe - os_) >= 28:
                _fv, otype, sh_id = struct.unpack_from("<BBH", obuf, os_)
                bmin = struct.unpack_from("<3f", obuf, os_ + 4)
                bmax = struct.unpack_from("<3f", obuf, os_ + 16)
            elif ocid == 21 and (oe - os_) >= 24:
                tris = struct.unpack_from("<I", obuf, os_ + 20)[0] // 3
        if bmin is None or bmax is None or otype == 6 or sh_id is None:
            continue
        tex = isc.extract_tex_name(shaders[sh_id]) if 0 <= sh_id < len(shaders) else ""
        tl = tex.lower()
        if not tex or "level_lods" in tl or "forestwall" in tl:
            continue
        rows.append((bmin, bmax, tris, tex))

    print("total parsed visuals:", len(rows))
    for name, x0, x1, z0, z1 in CANDIDATES:
        vis = 0
        tris = 0
        texs = set()
        tree_tris = 0
        tree_vis = 0
        for bmin, bmax, tr, tex in rows:
            cx = (bmin[0] + bmax[0]) * 0.5
            cz = (bmin[2] + bmax[2]) * 0.5
            if not (x0 <= cx <= x1 and z0 <= cz <= z1):
                continue
            if tex.lower().startswith("trees\\"):
                tree_vis += 1
                tree_tris += tr
                continue
            vis += 1
            tris += tr
            texs.add(tex.lower())
        print("\n[%s]" % name)
        print("  new-sector visuals (no trees): %d  tris: %d  unique textures: %d"
              % (vis, tris, len(texs)))
        print("  skipped tree trunks: %d vis / %d tris" % (tree_vis, tree_tris))
    return 0


if __name__ == "__main__":
    sys.exit(main())
