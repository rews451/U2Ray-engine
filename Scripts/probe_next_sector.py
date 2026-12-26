#!/usr/bin/env python3
"""probe_next_sector.py — read-only reconnaissance for the NEXT Cordon sector.

Builds a 100 m density map of l01_escape visuals (count + triangles per cell)
over an extended area, plus per-texture stats outside the current sector and
named spawn landmarks, so the next sector bounds are chosen from data.

Note: in the X-Ray `level` file the SHADERS chunk (2) follows VISUALS (3), so
the parse is two-pass: pass 1 collects shaders + visual chunk refs, pass 2
parses the visuals when the shader table is already complete.

Reads ONLY chunk-1 index tables + seek() from gamedata.db*. No writes.
"""

from __future__ import annotations

import struct
import sys
from collections import defaultdict
from pathlib import Path

SCRIPTS = Path(__file__).resolve().parent
sys.path.insert(0, str(SCRIPTS))
import inspect_soc_cordon as isc  # noqa: E402

# Extended probe area (m): current sector + everything around it
PX0, PX1 = -360.0, 260.0
PZ0, PZ1 = -380.0, 120.0
CELL = 100.0

CUR_X0, CUR_X1 = -305.0, -85.0
CUR_Z0, CUR_Z1 = -245.0, -25.0


def main() -> int:
    back = isc.ess.make_ru_back_table()
    entries = isc.scan_escape_entries(back)

    lvl = isc.read_entry(entries["levels\\l01_escape\\level"])
    shaders: list[str] = []
    visual_chunks = []
    chunk_order = []

    # Pass 1: shaders + visual chunk refs (shaders chunk comes AFTER visuals)
    for cid, _comp, buf, s, e in isc.iter_chunks(lvl):
        chunk_order.append((cid, e - s))
        if cid == 2 and (e - s) >= 4:
            cnt = struct.unpack_from("<I", buf, s)[0]
            p = s + 4
            for _ in range(cnt):
                nul = buf.find(b"\x00", p, e)
                if nul < 0:
                    break
                shaders.append(buf[p:nul].decode("cp1251", errors="replace"))
                p = nul + 1
        elif cid == 3:  # FSL_VISUALS
            for _v, _c, vbuf, vs, ve in isc.iter_chunks(buf, s, e):
                visual_chunks.append((vbuf, vs, ve))

    print("chunk order:", chunk_order)
    print("visual chunks:", len(visual_chunks), "shaders:", len(shaders))

    # Pass 2: parse visuals
    rows = []
    skip_none = skip_tex = skip_bounds = 0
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
            skip_none += 1
            continue
        tex = isc.extract_tex_name(shaders[sh_id]) if 0 <= sh_id < len(shaders) else ""
        tl = tex.lower()
        if not tex or "level_lods" in tl or "forestwall" in tl:
            skip_tex += 1
            continue
        cx = (bmin[0] + bmax[0]) * 0.5
        cz = (bmin[2] + bmax[2]) * 0.5
        if not (PX0 <= cx <= PX1 and PZ0 <= cz <= PZ1):
            skip_bounds += 1
            continue
        rows.append((bmin, bmax, tris, tex))

    print("skip none=%d tex=%d bounds=%d" % (skip_none, skip_tex, skip_bounds))
    print("visuals in probe area:", len(rows))

    # Density map per 100 m cell
    grid = defaultdict(lambda: [0, 0])
    for bmin, bmax, tris, _t in rows:
        cx = (bmin[0] + bmax[0]) * 0.5
        cz = (bmin[2] + bmax[2]) * 0.5
        ix = int((cx - PX0) // CELL)
        iz = int((cz - PZ0) // CELL)
        g = grid[(ix, iz)]
        g[0] += 1
        g[1] += tris

    ix_max = int((PX1 - PX0) // CELL)
    iz_max = int((PZ1 - PZ0) // CELL)
    print("\nDENSITY MAP (visuals|kTris per 100 m cell; V = inside current sector; Z grows north)")
    print("      " + " ".join("%9d" % int(PX0 + i * CELL) for i in range(ix_max + 1)))
    for iz in range(iz_max, -1, -1):
        row = "%5d " % int(PZ0 + iz * CELL)
        for ix in range(ix_max + 1):
            x0 = PX0 + ix * CELL
            z0 = PZ0 + iz * CELL
            inside = (x0 < CUR_X1 and x0 + CELL > CUR_X0 and z0 < CUR_Z1 and z0 + CELL > CUR_Z0)
            vis, tri = grid.get((ix, iz), (0, 0))
            mark = "V" if inside else " "
            row += ("%4d/%3d%s" % (vis, tri // 1000, mark)).rjust(10)
        print(row)

    # Textures outside the current sector
    print("\nTEXTURES OUTSIDE CURRENT SECTOR (top 15 by tris):")
    outside = defaultdict(lambda: [0, 0, None, None])
    for bmin, bmax, tris, tex in rows:
        cx = (bmin[0] + bmax[0]) * 0.5
        cz = (bmin[2] + bmax[2]) * 0.5
        if CUR_X0 <= cx <= CUR_X1 and CUR_Z0 <= cz <= CUR_Z1:
            continue
        o = outside[tex]
        o[0] += 1
        o[1] += tris
        if o[2] is None or bmin[2] < o[2][2]:
            o[2] = bmin
        if o[3] is None or bmax[2] > o[3][2]:
            o[3] = bmax
    for tex, (vcnt, tri, bmn, bmx) in sorted(outside.items(), key=lambda kv: -kv[1][1])[:15]:
        print("  %6d vis %8d tris  X[%8.1f..%8.1f] Z[%8.1f..%8.1f]  %s"
              % (vcnt, tri, bmn[0], bmx[0], bmn[2], bmx[2], tex))

    # Named spawn landmarks outside the current sector (zone names)
    print("\nNAMED SPAWN LANDMARKS OUTSIDE CURRENT SECTOR (road/bridge/atp/post/rail...):")
    sp = isc.read_entry(entries["levels\\l01_escape\\level.spawn"])
    shown = 0
    stop = False
    for _cid, _comp, buf, s, e in isc.iter_chunks(sp):
        if stop:
            break
        for _scid, _sc, sbuf, ss, se in isc.iter_chunks(buf, s, e):
            if stop:
                break
            if _scid != 0 or (se - ss) < 20:
                continue
            p = ss
            _psz, pid = struct.unpack_from("<HH", sbuf, p)
            p += 4
            if pid != 1:
                continue
            n1 = sbuf.find(b"\x00", p, se)
            if n1 < 0:
                continue
            sec = sbuf[p:n1].decode("cp1251", errors="replace")
            p = n1 + 1
            n2 = sbuf.find(b"\x00", p, se)
            if n2 < 0:
                continue
            nm = sbuf[p:n2].decode("cp1251", errors="replace")
            p = n2 + 1
            if p + 18 > se:
                continue
            p += 6
            px, py, pz = struct.unpack_from("<3f", sbuf, p)
            if not all(abs(c) < 5000.0 for c in (px, py, pz)):
                continue
            if CUR_X0 <= px <= CUR_X1 and CUR_Z0 <= pz <= CUR_Z1:
                continue
            sl = (sec + " " + nm).lower()
            keys = ("atp", "asta", "bridge", "most", "road", "blockpost", "checkpoint",
                    "rail", "vokzal", "factory", "garage", "post", "tower", "tunnel")
            if any(k in sl for k in keys):
                print("  %-30s %-40s (%8.1f, %7.1f, %8.1f)" % (sec, nm, px, py, pz))
                shown += 1
                if shown > 40:
                    stop = True
    print("landmarks shown:", shown)
    return 0


if __name__ == "__main__":
    sys.exit(main())
