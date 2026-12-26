#!/usr/bin/env python3
"""
inspect_soc_cordon.py — Read-only reconnaissance of S.T.A.L.K.E.R.: Shadow of Chernobyl
Cordon geometry (levels\\l01_escape\\) from gamedata.db* archives.

Uses ONLY chunk 1 index tables + seek() reads (never loads full GB archives into RAM).
Does NOT modify any project C++ code, assets, default.xex, build, or deploy.
"""

from __future__ import annotations

import struct
import sys
from collections import Counter
from pathlib import Path

SCRIPTS = Path(__file__).resolve().parent
SOC_DIR = Path(r"C:\Games\S.T.A.L.K.E.R. Shadow of Chernobyl")

sys.path.insert(0, str(SCRIPTS))
import extract_soc_sounds as ess  # verified RU trivial_encryptor + LZHUF (MAX_FREQ=0x4000)

# D3DDECLTYPE byte sizes
D3D_DECL_TYPE_SIZE = {
    0: 4,   # FLOAT1
    1: 8,   # FLOAT2
    2: 12,  # FLOAT3
    3: 16,  # FLOAT4
    4: 4,   # D3DCOLOR
    5: 4,   # UBYTE4
    6: 4,   # SHORT2
    7: 8,   # SHORT4
    8: 4,   # UBYTE4N
    9: 4,   # SHORT2N
    10: 8,  # SHORT4N
    11: 4,  # USHORT2N
    12: 8,  # USHORT4N
    13: 4,  # UDEC3
    14: 4,  # DEC3N
    15: 4,  # FLOAT16_2
    16: 8,  # FLOAT16_4
}

D3D_DECL_TYPE_NAME = {
    0: "FLOAT1", 1: "FLOAT2", 2: "FLOAT3", 3: "FLOAT4",
    4: "D3DCOLOR", 5: "UBYTE4", 6: "SHORT2", 7: "SHORT4",
    8: "UBYTE4N", 9: "SHORT2N", 10: "SHORT4N", 11: "USHORT2N",
    12: "USHORT4N", 13: "UDEC3", 14: "DEC3N", 15: "FLOAT16_2", 16: "FLOAT16_4",
}

D3D_USAGE_NAME = {
    0: "POS", 1: "BW", 2: "BI", 3: "NORM", 4: "PSIZE", 5: "UV",
    6: "TANG", 7: "BINORM", 8: "TESS", 9: "POST", 10: "COL",
}


def scan_escape_entries(back: list[int]) -> dict[str, tuple[Path, str, int, int, int]]:
    """Scan ONLY chunk 1 index tables for files under levels\\l01_escape\\."""
    found: dict[str, tuple[Path, str, int, int, int]] = {}
    prefix = "levels\\l01_escape\\"
    for db_path in sorted(SOC_DIR.glob("gamedata.db*")):
        with open(db_path, "rb") as f:
            h0 = f.read(8)
            if len(h0) < 8:
                continue
            _, csz0 = struct.unpack("<II", h0)
            f.seek(8 + csz0)
            h1 = f.read(8)
            if len(h1) < 8:
                continue
            _, csz1 = struct.unpack("<II", h1)
            raw_tbl = f.read(csz1)
        if len(raw_tbl) < 4:
            continue
        dec = ess.decrypt_ru(raw_tbl, back)
        ulen = struct.unpack("<I", dec[:4])[0]
        if ulen == 0 or ulen > 20_000_000:
            continue
        tbl = ess.lzhuf_decompress(dec[4:], ulen)

        pos = 0
        while pos + 2 <= len(tbl):
            elen = struct.unpack("<H", tbl[pos : pos + 2])[0]
            if elen == 0 or pos + 2 + elen > len(tbl):
                break
            ent = tbl[pos + 2 : pos + 2 + elen]
            pos += 2 + elen
            if len(ent) < 16:
                continue
            real_sz, comp_sz, _crc = struct.unpack("<III", ent[:12])
            ptr = struct.unpack("<I", ent[-4:])[0]
            nm = ent[12:-4].decode("cp1251", errors="replace")
            if nm.lower().startswith(prefix) and not nm.endswith("\\"):
                # Later patch archives (.dba..dbd) override earlier ones (.db0..db9)
                found[nm.lower()] = (db_path, nm, ptr, comp_sz, real_sz)
    return found


def read_entry(entry: tuple[Path, str, int, int, int]) -> bytes:
    """Seek straight to entry offset and read only comp_sz bytes."""
    db_path, nm, ptr, comp_sz, real_sz = entry
    with open(db_path, "rb") as f:
        f.seek(ptr)
        data = f.read(comp_sz)
    if comp_sz != real_sz:
        print(f"  [NOTE] {nm} is compressed ({comp_sz} -> {real_sz}), trying LZHUF...")
        data = ess.lzhuf_decompress(data, real_sz)
    return data


def iter_chunks(buf: bytes, start: int = 0, end: int | None = None):
    if end is None:
        end = len(buf)
    pos = start
    while pos + 8 <= end:
        cid_raw, csz = struct.unpack_from("<II", buf, pos)
        pos += 8
        if pos + csz > end:
            break
        yield cid_raw & 0x7FFFFFFF, (cid_raw & 0x80000000) != 0, buf, pos, pos + csz
        pos += csz


def parse_level_file(data: bytes) -> tuple[list[str], Counter, Counter, dict]:
    info: dict = {"chunks": [], "sectors": 0, "portals": 0, "visuals": 0}
    shaders: list[str] = []
    shader_visual_count: Counter = Counter()
    shader_tri_count: Counter = Counter()
    ogf_types: Counter = Counter()

    for cid, _comp, buf, s, e in iter_chunks(data):
        info["chunks"].append((cid, e - s))
        if cid == 1 and (e - s) >= 4:  # FSL_HEADER
            xrlc_ver, xrlc_qual = struct.unpack_from("<HH", buf, s)
            info["xrlc_version"] = xrlc_ver
            info["xrlc_quality"] = xrlc_qual
        elif cid == 2 and (e - s) >= 4:  # FSL_SHADERS
            count = struct.unpack_from("<I", buf, s)[0]
            p = s + 4
            for _ in range(count):
                nul = buf.find(b"\x00", p, e)
                if nul < 0:
                    break
                shaders.append(buf[p:nul].decode("cp1251", errors="replace"))
                p = nul + 1
        elif cid == 3:  # FSL_VISUALS
            for _vcid, _vcomp, vbuf, vs, ve in iter_chunks(buf, s, e):
                info["visuals"] += 1
                shader_id = None
                idx_count = 0
                for ocid, _ocomp, obuf, os_, oe in iter_chunks(vbuf, vs, ve):
                    if ocid == 1 and (oe - os_) >= 4:  # OGF_HEADER
                        _fver, otype, sh_id = struct.unpack_from("<BBH", obuf, os_)
                        ogf_types[otype] += 1
                        shader_id = sh_id
                    elif ocid == 21 and (oe - os_) >= 24:  # OGF_GCONTAINER
                        _vbi, _vbo, _vbc, _ibi, _ibo, ibc = struct.unpack_from("<IIIIII", obuf, os_)
                        idx_count = ibc
                if shader_id is not None:
                    shader_visual_count[shader_id] += 1
                    shader_tri_count[shader_id] += idx_count // 3
        elif cid == 4:  # FSL_PORTALS
            info["portals"] = (e - s) // 80  # sizeof(b_portal / dcx portal record in SoC)
            info["portals_bytes"] = e - s
        elif cid == 8:  # FSL_SECTORS
            scount = 0
            for _scid, _scomp, _sbuf, _ss, _se in iter_chunks(buf, s, e):
                scount += 1
            info["sectors"] = scount

    info["ogf_types"] = dict(ogf_types)
    return shaders, shader_visual_count, shader_tri_count, info


def parse_geom_file(data: bytes) -> dict:
    res = {
        "chunks": [],
        "vb_count": 0,
        "ib_count": 0,
        "total_verts": 0,
        "total_vb_bytes": 0,
        "total_indices": 0,
        "total_ib_bytes": 0,
        "vb_formats": Counter(),
    }
    for cid, _comp, buf, s, e in iter_chunks(data):
        res["chunks"].append((cid, e - s))
        if cid == 9 and (e - s) >= 4:  # FSL_VB
            vb_count = struct.unpack_from("<I", buf, s)[0]
            res["vb_count"] = vb_count
            p = s + 4
            for _ in range(vb_count):
                if p + 8 > e:
                    break
                elems = []
                max_end = 0
                while p + 8 <= e:
                    stream, offset, typ, method, usage, usage_idx = struct.unpack_from("<HHBBBB", buf, p)
                    p += 8
                    if stream == 0xFF or typ == 17:  # D3DDECL_END
                        break
                    sz = D3D_DECL_TYPE_SIZE.get(typ, 0)
                    if offset + sz > max_end:
                        max_end = offset + sz
                    uname = D3D_USAGE_NAME.get(usage, f"U{usage}")
                    if usage in (5, 10) or usage_idx > 0:
                        uname = f"{uname}{usage_idx}"
                    tname = D3D_DECL_TYPE_NAME.get(typ, f"T{typ}")
                    elems.append(f"{uname}:{tname}")
                if p + 4 > e:
                    break
                vcount = struct.unpack_from("<I", buf, p)[0]
                p += 4
                stride = max_end
                vbytes = vcount * stride
                fmt_key = f"stride={stride}B (" + ", ".join(elems) + ")"
                res["vb_formats"][fmt_key] += vcount
                res["total_verts"] += vcount
                res["total_vb_bytes"] += vbytes
                p += vbytes
        elif cid == 10 and (e - s) >= 4:  # FSL_IB
            ib_count = struct.unpack_from("<I", buf, s)[0]
            res["ib_count"] = ib_count
            p = s + 4
            for _ in range(ib_count):
                if p + 4 > e:
                    break
                icount = struct.unpack_from("<I", buf, p)[0]
                p += 4
                ibytes = icount * 2
                res["total_indices"] += icount
                res["total_ib_bytes"] += ibytes
                p += ibytes
    return res


def parse_cform(data: bytes) -> dict:
    # hdrCFORM: u32 version, u32 vertcount, u32 facecount, Fbox aabb (6 floats)
    if len(data) < 36:
        return {"error": f"too small ({len(data)} bytes)"}
    ver, vcnt, fcnt, minx, miny, minz, maxx, maxy, maxz = struct.unpack_from("<III6f", data, 0)
    return {
        "version": ver,
        "verts": vcnt,
        "faces": fcnt,
        "min": (minx, miny, minz),
        "max": (maxx, maxy, maxz),
        "size": (maxx - minx, maxy - miny, maxz - minz),
    }


def extract_tex_name(shader_str: str) -> str:
    # Typical format: "levels\l01_escape\...","shader/tex1,tex2,..."
    if "/" in shader_str:
        after_slash = shader_str.split("/", 1)[1]
    else:
        after_slash = shader_str
    first = after_slash.split(",", 1)[0].strip()
    return first


def main() -> int:
    if not SOC_DIR.is_dir():
        print(f"ERROR: SoC dir not found: {SOC_DIR}", file=sys.stderr)
        return 1

    back = ess.make_ru_back_table()
    entries = scan_escape_entries(back)
    if not entries:
        print("ERROR: No levels\\l01_escape\\ entries found!", file=sys.stderr)
        return 2

    print("=== 1. FILES IN levels\\l01_escape\\ ===")
    total_escape_bytes = 0
    for key in sorted(entries.keys()):
        db_path, nm, _ptr, comp_sz, real_sz = entries[key]
        total_escape_bytes += real_sz
        rel = nm.split("\\", 2)[2]
        cflag = f" (comp {comp_sz/1024:.1f}KB)" if comp_sz != real_sz else ""
        print(f"  {rel:<30} {db_path.name:<14} {real_sz/1024/1024:6.2f} MB ({real_sz:>10} B){cflag}")
    print(f"  TOTAL: {len(entries)} files, {total_escape_bytes/1024/1024:.2f} MB")

    # 2. Parse `level`
    print("\n=== 2. `level` STRUCTURE (FSL_HEADER / SHADERS / VISUALS / SECTORS / PORTALS) ===")
    lvl_key = "levels\\l01_escape\\level"
    shaders: list[str] = []
    sh_vis: Counter = Counter()
    sh_tri: Counter = Counter()
    if lvl_key in entries:
        lvl_data = read_entry(entries[lvl_key])
        shaders, sh_vis, sh_tri, info = parse_level_file(lvl_data)
        print(f"  xrlc_version: {info.get('xrlc_version')}  quality: {info.get('xrlc_quality')}")
        print(f"  chunks: {[(cid, sz) for cid, sz in info['chunks']]}")
        print(f"  shaders/textures entries: {len(shaders)}")
        print(f"  visuals: {info['visuals']}  OGF types: {info['ogf_types']}")
        print(f"  sectors: {info['sectors']}  portals: {info['portals']} ({info.get('portals_bytes', 0)} B)")
    else:
        print("  NOT FOUND!")

    # 3. Parse `level.geom`
    print("\n=== 3. `level.geom` (VERTEX & INDEX BUFFERS) ===")
    geom_key = "levels\\l01_escape\\level.geom"
    if geom_key in entries:
        geom_data = read_entry(entries[geom_key])
        g = parse_geom_file(geom_data)
        print(f"  chunks: {[(cid, sz) for cid, sz in g['chunks']]}")
        print(f"  Vertex Buffers: {g['vb_count']}  Total vertices: {g['total_verts']:,}  Total VB: {g['total_vb_bytes']/1024/1024:.2f} MB")
        print(f"  Index Buffers:  {g['ib_count']}  Total indices:  {g['total_indices']:,}  Triangles: {g['total_indices']//3:,}  Total IB: {g['total_ib_bytes']/1024/1024:.2f} MB")
        print("  VB formats (by vertex count):")
        for fmt, cnt in g["vb_formats"].most_common():
            pct = (cnt / max(1, g["total_verts"])) * 100.0
            print(f"    {cnt:>10,} verts ({pct:5.1f}%)  {fmt}")
    else:
        print("  NOT FOUND!")

    # 4. Parse `level.cform`
    print("\n=== 4. `level.cform` (COLLISION MESH & BOUNDS) ===")
    cform_key = "levels\\l01_escape\\level.cform"
    if cform_key in entries:
        cform_data = read_entry(entries[cform_key])
        cf = parse_cform(cform_data)
        if "error" in cf:
            print("  ERROR:", cf["error"])
        else:
            print(f"  version: {cf['version']}")
            print(f"  collision verts: {cf['verts']:,}   collision tris: {cf['faces']:,}")
            print(f"  min (X,Y,Z): ({cf['min'][0]:.2f}, {cf['min'][1]:.2f}, {cf['min'][2]:.2f})")
            print(f"  max (X,Y,Z): ({cf['max'][0]:.2f}, {cf['max'][1]:.2f}, {cf['max'][2]:.2f})")
            print(f"  SIZE (W x H x D): {cf['size'][0]:.2f} m x {cf['size'][1]:.2f} m x {cf['size'][2]:.2f} m")
    else:
        print("  NOT FOUND!")

    # 5. Top-20 most frequent textures used by l01_escape geometry
    print("\n=== 5. TOP-20 TEXTURES IN `l01_escape` (by visual count & render triangles) ===")
    tex_vis: Counter = Counter()
    tex_tri: Counter = Counter()
    for sh_id, vcnt in sh_vis.items():
        tex = extract_tex_name(shaders[sh_id]) if 0 <= sh_id < len(shaders) else f"<shader#{sh_id}>"
        tex_vis[tex] += vcnt
        tex_tri[tex] += sh_tri[sh_id]
    print(f"  {'#':>2}  {'VISUALS':>7}  {'TRIANGLES':>10}  TEXTURE")
    print("  " + "-" * 72)
    for rank, (tex, vcnt) in enumerate(tex_vis.most_common(20), 1):
        print(f"  {rank:>2}  {vcnt:>7,}  {tex_tri[tex]:>10,}  {tex}")
    print(f"\n  Unique diffuse textures referenced: {len(tex_vis)}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
