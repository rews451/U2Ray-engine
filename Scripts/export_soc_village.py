#!/usr/bin/env python3
"""
export_soc_village.py — Export pilot sector "Rookie Village + Sidorovich Bunker"
(220 x 220 m) from original S.T.A.L.K.E.R.: Shadow of Chernobyl (levels\\l01_escape\\)
into isolated test folder: Stalker360_Native/Data/CordonReal/

Outputs:
  - Data/CordonReal/Meshes/*.m360        (32 B/vert Pos+Norm+UV, 16-bit indices, BE)
  - Data/CordonReal/Textures/*.t360      (512x512 DXT1, 10 mips, BE, 174796 B)
  - Data/CordonReal/village_heightmap.bin (256x256 float32 BE heightmap from level.cform)
  - Data/CordonReal/village_manifest.txt  (bounds, spawn, landmarks, mesh->tex list)

Reads ONLY chunk-1 index tables + seek() from gamedata.db* (no full-GB reads).
Does NOT modify C++ code, cordon_level.txt, Data/Assets/, default.xex, or deploy.
"""

from __future__ import annotations

import array
import io
import math
import shutil
import struct
import subprocess
import sys
from collections import defaultdict
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
from PIL import Image

SCRIPTS = Path(__file__).resolve().parent
ROOT = SCRIPTS.parent
SOC_DIR = Path(r"C:\Games\S.T.A.L.K.E.R. Shadow of Chernobyl")
OUT_DIR = ROOT / "Stalker360_Native" / "Data" / "CordonReal"
OUT_MESHES = OUT_DIR / "Meshes"
OUT_TEXTURES = OUT_DIR / "Textures"
RAW_DIR = ROOT / "AssetsRaw" / "CordonReal"
CONVERT_TEX = SCRIPTS / "convert_tex.py"

sys.path.insert(0, str(SCRIPTS))
import extract_soc_sounds as ess
import inspect_soc_cordon as isc

# Pilot sector 220 x 220 m (Sidorovich bunker + Rookie Village)
SECTOR_MIN_X = -305.0
SECTOR_MAX_X = -85.0
SECTOR_MIN_Z = -245.0
SECTOR_MAX_Z = -25.0

MESH360_MAGIC = 0x4D333630
MESH360_VERSION = 1
HMAP_MAGIC = 0x484D4150  # 'HMAP'
HMAP_VERSION = 1
MAX_VERTS_PER_MESH = 60000

# X-Ray D3DVERTEXELEMENT9 types
T_FLOAT3 = 2
T_D3DCOLOR = 4
T_SHORT2 = 6
T_SHORT4 = 7


def sanitize_name(tex: str) -> str:
    s = tex.lower().replace("\\", "_").replace("/", "_")
    out = []
    for ch in s:
        if ch.isalnum() or ch == "_":
            out.append(ch)
        else:
            out.append("_")
    res = "".join(out).strip("_")
    return res[:60] if res else "unknown"


def material_tag_for_tex(tex: str) -> int:
    tl = tex.lower()
    if tl.startswith("terrain\\") or tl.startswith("grnd\\") or "ground" in tl or "grass" in tl:
        return 0  # MAT_GROUND
    if tl.startswith("mtl\\") or tl.startswith("veh\\") or "metal" in tl or "iron" in tl or "barbwire" in tl:
        return 2  # MAT_METAL
    if tl.startswith("wood\\") or tl.startswith("trees\\") or "plank" in tl or "doski" in tl or "bark" in tl:
        return 3  # MAT_WOOD
    if "brick" in tl or "cegla" in tl:
        return 4  # MAT_BRICK
    return 1      # MAT_CONCRETE


def parse_spawn_landmarks(sp: bytes) -> tuple[tuple[float, float, float] | None, dict[str, tuple[float, float, float]]]:
    """Extract actor spawn & Rookie Village landmarks from level.spawn."""
    actor_pos = None
    landmarks: dict[str, tuple[float, float, float]] = {}

    for _cid, _comp, buf, s, e in isc.iter_chunks(sp):
        for scid, _scomp, sbuf, ss, se in isc.iter_chunks(buf, s, e):
            if scid != 0 or (se - ss) < 20:
                continue
            p = ss
            pkt_sz, pkt_id = struct.unpack_from("<HH", sbuf, p)
            p += 4
            if pkt_id != 1:  # M_SPAWN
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
            if p + 14 > se:
                continue
            p += 2  # gameid, rp
            px, py, pz = struct.unpack_from("<3f", sbuf, p)
            if not all(math.isfinite(c) and abs(c) < 5000.0 for c in (px, py, pz)):
                continue

            sec_l = sec.lower()
            nm_l = nm.lower()
            if sec_l == "actor":
                actor_pos = (px, py, pz)
            elif sec_l == "m_trader" or "escape_trader" in nm_l:
                landmarks[nm or sec] = (px, py, pz)
            elif "esc_wolf" in nm_l or nm_l == "wolf":
                landmarks[nm] = (px, py, pz)
            elif nm_l == "esc_lager":
                landmarks[nm] = (px, py, pz)
            elif "camp" in nm_l or "koster" in nm_l or "esc_village" in nm_l:
                if SECTOR_MIN_X <= px <= SECTOR_MAX_X and SECTOR_MIN_Z <= pz <= SECTOR_MAX_Z:
                    landmarks[nm] = (px, py, pz)

    # Fallback scan for literal "actor\0" if nested chunk layout differs
    if actor_pos is None:
        idx = sp.find(b"actor\x00")
        if idx >= 0:
            n2 = sp.find(b"\x00", idx + 6)
            if n2 > idx and n2 + 15 <= len(sp):
                px, py, pz = struct.unpack_from("<3f", sp, n2 + 3)
                if all(math.isfinite(c) and abs(c) < 5000.0 for c in (px, py, pz)):
                    actor_pos = (px, py, pz)

    return actor_pos, landmarks


def parse_geom_buffers(data: bytes):
    """Parse all VBs (with decl layout), IBs (uint16 arrays), and SWI LOD0 tables."""
    vbs = []
    ibs = []
    swis = []

    for cid, _comp, buf, s, e in isc.iter_chunks(data):
        if cid == 9 and (e - s) >= 4:  # FSL_VB
            vb_count = struct.unpack_from("<I", buf, s)[0]
            p = s + 4
            for _ in range(vb_count):
                pos_off = norm_off = uv_off = None
                uv_type = None
                max_end = 0
                while p + 8 <= e:
                    stream, off, typ, _meth, usage, uidx = struct.unpack_from("<HHBBBB", buf, p)
                    p += 8
                    if stream == 0xFF or typ == 17:
                        break
                    sz = isc.D3D_DECL_TYPE_SIZE.get(typ, 0)
                    if off + sz > max_end:
                        max_end = off + sz
                    if usage == 0 and uidx == 0:
                        pos_off = off
                    elif usage == 3 and uidx == 0:
                        norm_off = off
                    elif usage == 5 and uidx == 0:
                        uv_off = off
                        uv_type = typ
                vcount = struct.unpack_from("<I", buf, p)[0]
                p += 4
                stride = max_end
                vbytes = vcount * stride
                vbs.append({
                    "vcount": vcount,
                    "stride": stride,
                    "data": buf[p : p + vbytes],
                    "pos_off": pos_off,
                    "norm_off": norm_off,
                    "uv_off": uv_off,
                    "uv_type": uv_type,
                })
                p += vbytes
        elif cid == 10 and (e - s) >= 4:  # FSL_IB
            ib_count = struct.unpack_from("<I", buf, s)[0]
            p = s + 4
            for _ in range(ib_count):
                icount = struct.unpack_from("<I", buf, p)[0]
                p += 4
                ibytes = icount * 2
                arr = array.array("H")
                arr.frombytes(buf[p : p + ibytes])
                if sys.byteorder != "little":
                    arr.byteswap()
                ibs.append(arr)
                p += ibytes
        elif cid == 11 and (e - s) >= 4:  # FSL_SWIS
            swi_count = struct.unpack_from("<I", buf, s)[0]
            p = s + 4
            for _ in range(swi_count):
                if p + 20 > e:
                    break
                p += 16  # reserved[4]
                n_lod = struct.unpack_from("<I", buf, p)[0]
                p += 4
                if n_lod > 0 and p + 8 <= e:
                    lod0_off, lod0_tris, lod0_verts = struct.unpack_from("<IHH", buf, p)
                    swis.append((lod0_off, lod0_tris, lod0_verts))
                else:
                    swis.append(None)
                p += n_lod * 8
    return vbs, ibs, swis


def decode_norm_d3dcolor(raw_bytes: bytes, off: int) -> tuple[float, float, float]:
    # D3DCOLOR in Little-Endian is B, G, R, A -> X-Ray stores (z, y, x, hemi)
    bz = raw_bytes[off]
    by = raw_bytes[off + 1]
    bx = raw_bytes[off + 2]
    nx = (bx / 127.5) - 1.0
    ny = (by / 127.5) - 1.0
    nz = (bz / 127.5) - 1.0
    ln = math.sqrt(nx * nx + ny * ny + nz * nz)
    if ln < 1e-6:
        return (0.0, 1.0, 0.0)
    inv = 1.0 / ln
    return (nx * inv, ny * inv, nz * inv)


def bbox_overlaps_sector(bmin: tuple[float, float, float], bmax: tuple[float, float, float]) -> bool:
    return (
        bmax[0] >= SECTOR_MIN_X and bmin[0] <= SECTOR_MAX_X
        and bmax[2] >= SECTOR_MIN_Z and bmin[2] <= SECTOR_MAX_Z
    )


def extract_sector_geometry(lvl_data: bytes, vbs, ibs, swis):
    shaders: list[str] = []
    visual_chunks = []

    for cid, _comp, buf, s, e in isc.iter_chunks(lvl_data):
        if cid == 2 and (e - s) >= 4:  # FSL_SHADERS
            count = struct.unpack_from("<I", buf, s)[0]
            p = s + 4
            for _ in range(count):
                nul = buf.find(b"\x00", p, e)
                if nul < 0:
                    break
                shaders.append(buf[p:nul].decode("cp1251", errors="replace"))
                p = nul + 1
        elif cid == 3:  # FSL_VISUALS
            for _vcid, _vcomp, vbuf, vs, ve in isc.iter_chunks(buf, s, e):
                visual_chunks.append((vbuf, vs, ve))

    # tex_name -> list of (px,py,pz,nx,ny,nz,u,v) triples? Better: compact per-texture vertex list + index list
    tex_verts: dict[str, list[tuple[float, float, float, float, float, float, float, float]]] = defaultdict(list)
    tex_indices: dict[str, list[int]] = defaultdict(list)
    tex_vert_map: dict[str, dict[tuple[int, int], int]] = defaultdict(dict)

    stats = {
        "total_visuals": len(visual_chunks),
        "kept_visuals": 0,
        "skipped_lod": 0,
        "skipped_bounds": 0,
        "skipped_empty": 0,
        "skipped_instances": 0,
        "swi_trimmed": 0,
        "s2_u_min": 1e9, "s2_u_max": -1e9, "s2_v_min": 1e9, "s2_v_max": -1e9, "s2_cnt": 0,
        "s4_u_min": 1e9, "s4_u_max": -1e9, "s4_v_min": 1e9, "s4_v_max": -1e9, "s4_cnt": 0,
    }

    for vbuf, vs, ve in visual_chunks:
        otype = None
        sh_id = None
        bmin = bmax = None
        gc = None
        swi_lod0 = None

        for ocid, _ocomp, obuf, os_, oe in isc.iter_chunks(vbuf, vs, ve):
            if ocid == 1 and (oe - os_) >= 28:  # OGF_HEADER
                _fver, otype, sh_id = struct.unpack_from("<BBH", obuf, os_)
                bmin = struct.unpack_from("<3f", obuf, os_ + 4)
                bmax = struct.unpack_from("<3f", obuf, os_ + 16)
            elif ocid == 21 and (oe - os_) >= 24:  # OGF_GCONTAINER
                gc = struct.unpack_from("<IIIIII", obuf, os_)
            elif ocid == 23 and (oe - os_) >= 4:  # OGF_SWICONTAINER
                swi_id = struct.unpack_from("<I", obuf, os_)[0]
                if 0 <= swi_id < len(swis):
                    swi_lod0 = swis[swi_id]
            elif ocid == 6 and (oe - os_) >= 28:  # OGF_SWIDATA (inline SlideWindow[])
                n_lod = struct.unpack_from("<I", obuf, os_ + 16)[0]
                if n_lod > 0 and 20 + n_lod * 8 == (oe - os_):
                    swi_lod0 = struct.unpack_from("<IHH", obuf, os_ + 20)

        if gc is None or sh_id is None or bmin is None or bmax is None:
            stats["skipped_empty"] += 1
            continue
        if otype == 6:  # OGF_LOD billboard
            stats["skipped_lod"] += 1
            continue
        if not bbox_overlaps_sector(bmin, bmax):
            stats["skipped_bounds"] += 1
            continue

        tex = isc.extract_tex_name(shaders[sh_id]) if 0 <= sh_id < len(shaders) else ""
        tl = tex.lower()
        # Tree trunks ("trees\\...") are 300k+ tri monsters per sector and were never
        # part of the pilot export (billboard LODs are skipped separately) — keep it so.
        if not tex or "level_lods" in tl or "forestwall" in tl or tl.startswith("trees\\"):
            stats["skipped_lod"] += 1
            continue

        # OGFI instance objects (vehicles, rock clusters, some props) carry LOCAL
        # geometry at the world origin — the level transform is stored in a chunk
        # this exporter does not parse. Their vertices would pile up at (0,0)
        # near the bunker. Detected as: compact bbox centred at the origin.
        # (In the pilot bounds they never overlapped the sector, so nothing changed;
        # with the road+ATP expansion they overlap and must be skipped.)
        bsz = max(bmax[0] - bmin[0], bmax[1] - bmin[1], bmax[2] - bmin[2])
        bcx = (bmin[0] + bmax[0]) * 0.5
        bcz = (bmin[2] + bmax[2]) * 0.5
        if bsz < 40.0 and abs(bcx) < 25.0 and abs(bcz) < 25.0:
            stats["skipped_lod"] += 1
            continue

        vb_id, vb_start, vb_count, ib_id, ib_start, ib_count = gc
        if vb_id >= len(vbs) or ib_id >= len(ibs):
            stats["skipped_empty"] += 1
            continue
        vb = vbs[vb_id]
        ib = ibs[ib_id]
        if vb["pos_off"] is None or vb["uv_off"] is None:
            stats["skipped_empty"] += 1
            continue

        # Base LOD 0 only for progressive / SWI visuals (verify offset fits inside gc ib_count)
        if swi_lod0 is not None:
            lod_off, lod_tris, _lod_verts = swi_lod0
            if lod_tris > 0 and (lod_off + lod_tris * 3) <= ib_count:
                ib_start = ib_start + lod_off
                ib_count = lod_tris * 3
                stats["swi_trimmed"] += 1

        ib_count = (ib_count // 3) * 3
        if ib_count <= 0 or ib_start + ib_count > len(ib):
            stats["skipped_empty"] += 1
            continue

        stride = vb["stride"]
        vdata = vb["data"]
        pos_off = vb["pos_off"]
        norm_off = vb["norm_off"]
        uv_off = vb["uv_off"]
        uv_type = vb["uv_type"]
        uv_div = 1024.0 if uv_type == T_SHORT2 else 2048.0

        # OGFI instance detection: instances (vehicles, rock clusters, some props)
        # keep LOCAL vertex data at the world origin, while their OGF header bbox is
        # already in world space — the level transform lives in a chunk this exporter
        # does not parse, so such vertices would pile up at (0,0). Uniformly sample
        # triangles across the visual: if every sampled triangle sits within 25 m of
        # the origin, it is an instance and is skipped entirely. Real static geometry
        # always spans outside that radius (its sample includes triangles in the world).
        ibc = ib_count
        sample_max = 40
        if ibc >= 3:
            all_near_origin = True
            for si in range(sample_max):
                t = (si * (ibc // 3 - 1) // (sample_max - 1)) * 3 if ibc // 3 > sample_max else si * 3
                if t + 3 > ibc:
                    break
                ok = True
                for gi in (ib[ib_start + t], ib[ib_start + t + 1], ib[ib_start + t + 2]):
                    g = vb_start + gi
                    if g >= vb["vcount"]:
                        ok = False
                        break
                    vx = struct.unpack_from("<f", vdata, g * stride + pos_off)[0]
                    vz = struct.unpack_from("<f", vdata, g * stride + pos_off + 8)[0]
                    if abs(vx) > 25.0 or abs(vz) > 25.0:
                        ok = False
                        break
                if not ok:
                    all_near_origin = False
                    break
            if all_near_origin:
                stats["skipped_instances"] += 1
                continue

        verts_out = tex_verts[tex]
        inds_out = tex_indices[tex]
        vmap = tex_vert_map[tex]

        any_tri = False
        for t in range(0, ib_count, 3):
            i0 = ib[ib_start + t]
            i1 = ib[ib_start + t + 1]
            i2 = ib[ib_start + t + 2]
            g0 = vb_start + i0
            g1 = vb_start + i1
            g2 = vb_start + i2
            if g0 >= vb["vcount"] or g1 >= vb["vcount"] or g2 >= vb["vcount"]:
                continue

            # Optional fast per-triangle bounds check so giant terrain sheets don't pull the entire map
            p0 = struct.unpack_from("<3f", vdata, g0 * stride + pos_off)
            p1 = struct.unpack_from("<3f", vdata, g1 * stride + pos_off)
            p2 = struct.unpack_from("<3f", vdata, g2 * stride + pos_off)
            tminx = min(p0[0], p1[0], p2[0])
            tmaxx = max(p0[0], p1[0], p2[0])
            tminz = min(p0[2], p1[2], p2[2])
            tmaxz = max(p0[2], p1[2], p2[2])
            if tmaxx < SECTOR_MIN_X or tminx > SECTOR_MAX_X or tmaxz < SECTOR_MIN_Z or tminz > SECTOR_MAX_Z:
                continue

            any_tri = True
            for gidx, pos3 in ((g0, p0), (g1, p1), (g2, p2)):
                key = (vb_id, gidx)
                out_idx = vmap.get(key)
                if out_idx is None:
                    boff = gidx * stride
                    nrm = decode_norm_d3dcolor(vdata, boff + norm_off) if norm_off is not None else (0.0, 1.0, 0.0)
                    ru, rv = struct.unpack_from("<hh", vdata, boff + uv_off)
                    u = ru / uv_div
                    v = rv / uv_div
                    if uv_type == T_SHORT2:
                        stats["s2_cnt"] += 1
                        if u < stats["s2_u_min"]: stats["s2_u_min"] = u
                        if u > stats["s2_u_max"]: stats["s2_u_max"] = u
                        if v < stats["s2_v_min"]: stats["s2_v_min"] = v
                        if v > stats["s2_v_max"]: stats["s2_v_max"] = v
                    else:
                        stats["s4_cnt"] += 1
                        if u < stats["s4_u_min"]: stats["s4_u_min"] = u
                        if u > stats["s4_u_max"]: stats["s4_u_max"] = u
                        if v < stats["s4_v_min"]: stats["s4_v_min"] = v
                        if v > stats["s4_v_max"]: stats["s4_v_max"] = v
                    out_idx = len(verts_out)
                    vmap[key] = out_idx
                    verts_out.append((pos3[0], pos3[1], pos3[2], nrm[0], nrm[1], nrm[2], u, v))
                inds_out.append(out_idx)

        if any_tri:
            stats["kept_visuals"] += 1

    return tex_verts, tex_indices, stats


def write_m360_chunk(
    path: Path,
    verts: list[tuple[float, float, float, float, float, float, float, float]],
    inds: list[int],
    mat_tag: int,
) -> tuple[tuple[float, float, float], tuple[float, float, float]]:
    bmin = [1e9, 1e9, 1e9]
    bmax = [-1e9, -1e9, -1e9]
    for vx, vy, vz, _nx, _ny, _nz, _u, _v in verts:
        if vx < bmin[0]: bmin[0] = vx
        if vy < bmin[1]: bmin[1] = vy
        if vz < bmin[2]: bmin[2] = vz
        if vx > bmax[0]: bmax[0] = vx
        if vy > bmax[1]: bmax[1] = vy
        if vz > bmax[2]: bmax[2] = vz

    header = struct.pack(
        ">IIII6fII",
        MESH360_MAGIC,
        MESH360_VERSION,
        len(verts),
        len(inds),
        bmin[0], bmin[1], bmin[2],
        bmax[0], bmax[1], bmax[2],
        mat_tag,
        0,
    )
    buf = bytearray(header)
    pack_v = struct.Struct(">8f").pack
    for v in verts:
        buf.extend(pack_v(*v))
    buf.extend(struct.pack(f">{len(inds)}H", *inds))
    path.write_bytes(buf)
    return (bmin[0], bmin[1], bmin[2]), (bmax[0], bmax[1], bmax[2])


def split_and_write_meshes(tex_verts, tex_indices):
    """Write .m360 files, splitting any texture group > 60,000 verts into multiple parts."""
    manifest_meshes = []
    total_verts = 0
    total_tris = 0

    for tex in sorted(tex_indices.keys()):
        raw_verts = tex_verts[tex]
        raw_inds = tex_indices[tex]
        if not raw_inds:
            continue
        safe = sanitize_name(tex)
        mat_tag = material_tag_for_tex(tex)

        part = 0
        p_verts: list = []
        p_inds: list[int] = []
        p_map: dict[int, int] = {}

        def flush():
            nonlocal part, p_verts, p_inds, p_map, total_verts, total_tris
            if not p_inds:
                return
            suffix = "" if (part == 0 and len(raw_verts) <= MAX_VERTS_PER_MESH) else f"_p{part}"
            fname = f"{safe}{suffix}.m360"
            mpath = OUT_MESHES / fname
            bmin, bmax = write_m360_chunk(mpath, p_verts, p_inds, mat_tag)
            manifest_meshes.append((fname, tex, len(p_verts), len(p_inds) // 3, mat_tag, bmin, bmax))
            total_verts += len(p_verts)
            total_tris += len(p_inds) // 3
            part += 1
            p_verts = []
            p_inds = []
            p_map = {}

        for t in range(0, len(raw_inds), 3):
            if len(p_verts) + 3 > MAX_VERTS_PER_MESH:
                flush()
            for k in range(3):
                oi = raw_inds[t + k]
                ni = p_map.get(oi)
                if ni is None:
                    ni = len(p_verts)
                    p_map[oi] = ni
                    p_verts.append(raw_verts[oi])
                p_inds.append(ni)
        flush()

    return manifest_meshes, total_verts, total_tris


def scan_sector_dds(back: list[int], wanted_tex: set[str]) -> dict[str, tuple[Path, str, int, int, int]]:
    """Find diffuse .dds files for wanted texture names via chunk-1 index only."""
    lookup: dict[str, str] = {}
    for tex in wanted_tex:
        tl = tex.lower().strip()
        if tl == "terrain\\terrain_escape":
            lookup["levels\\l01_escape\\terrain\\terrain_escape.dds"] = tex
        else:
            lookup[f"textures\\{tl}.dds"] = tex

    found: dict[str, tuple[Path, str, int, int, int]] = {}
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
            nl = nm.lower()
            if nl in lookup:
                found[lookup[nl]] = (db_path, nm, ptr, comp_sz, real_sz)
    return found


def extract_and_convert_textures(back: list[int], wanted_tex: set[str]) -> tuple[dict[str, str], list[str]]:
    found = scan_sector_dds(back, wanted_tex)
    tex_to_t360: dict[str, str] = {}
    missing: list[str] = []
    jobs: list[tuple[Path, Path]] = []

    for tex in sorted(wanted_tex):
        if tex not in found:
            missing.append(tex)
            continue
        db_path, nm, ptr, comp_sz, real_sz = found[tex]
        with open(db_path, "rb") as f:
            f.seek(ptr)
            data = f.read(comp_sz)
            if data[:4] != b"DDS ":
                f.seek(ptr + 8)
                alt = f.read(comp_sz)
                if alt[:4] == b"DDS ":
                    data = alt
        if data[:4] != b"DDS ":
            missing.append(tex)
            continue
        if comp_sz != real_sz:
            data = ess.lzhuf_decompress(data, real_sz)

        im = Image.open(io.BytesIO(data))
        im.load()
        if im.mode in ("RGBA", "LA") or ("transparency" in im.info):
            rgba = im.convert("RGBA")
            bg = Image.new("RGBA", rgba.size, (46, 52, 34, 255))
            rgb = Image.alpha_composite(bg, rgba).convert("RGB")
        else:
            rgb = im.convert("RGB")

        safe = sanitize_name(tex)
        png = RAW_DIR / f"{safe}.png"
        t360_name = f"{safe}.t360"
        t360_path = OUT_TEXTURES / t360_name
        rgb.save(png)
        tex_to_t360[tex] = t360_name
        jobs.append((png, t360_path))

    def run_conv(pair: tuple[Path, Path]) -> None:
        png, t360 = pair
        cmd = [sys.executable, "-I", str(CONVERT_TEX), str(png), str(t360), "--format", "dxt1", "--max-size", "512"]
        res = subprocess.run(cmd, check=False, capture_output=True, text=True)
        if res.returncode != 0:
            raise RuntimeError(f"convert_tex failed on {png.name}:\n{res.stdout}\n{res.stderr}")

    if jobs:
        with ThreadPoolExecutor(max_workers=6) as pool:
            list(pool.map(run_conv, jobs))

    return tex_to_t360, missing


def build_heightmap(cform_data: bytes, grid_n: int = 256) -> tuple[float, float, int]:
    ver, vcnt, fcnt, _minx, _miny, _minz, _maxx, _maxy, _maxz = struct.unpack_from("<III6f", cform_data, 0)
    assert ver == 4, f"Unexpected cform version: {ver}"
    v_off = 36
    f_off = v_off + vcnt * 12

    verts = array.array("f")
    verts.frombytes(cform_data[v_off : f_off])
    if sys.byteorder != "little":
        verts.byteswap()

    span_x = SECTOR_MAX_X - SECTOR_MIN_X
    span_z = SECTOR_MAX_Z - SECTOR_MIN_Z
    inv_sx = (grid_n - 1) / span_x
    inv_sz = (grid_n - 1) / span_z

    # Collect ALL upward-surface candidate heights per cell first (no max!):
    # taking max() pulls roofs/pipes/posts into the ground mesh -> 30 m spikes.
    # Instead each cell keeps every walkable sample; the ground is then picked as
    # the median of the LOWER half (terrain, not roofs, wins; small outhouses and
    # manhole covers cannot lift a whole 4 m cell).
    cell_samples: dict[int, list[float]] = defaultdict(list)
    filled = 0
    unpack_face = struct.Struct("<IIII").unpack_from

    for fi in range(fcnt):
        i0, i1, i2, _mat = unpack_face(cform_data, f_off + fi * 16)
        x0, y0, z0 = verts[i0 * 3], verts[i0 * 3 + 1], verts[i0 * 3 + 2]
        x1, y1, z1 = verts[i1 * 3], verts[i1 * 3 + 1], verts[i1 * 3 + 2]
        x2, y2, z2 = verts[i2 * 3], verts[i2 * 3 + 1], verts[i2 * 3 + 2]

        tmaxx = max(x0, x1, x2)
        tminx = min(x0, x1, x2)
        tmaxz = max(z0, z1, z2)
        tminz = min(z0, z1, z2)
        if tmaxx < SECTOR_MIN_X or tminx > SECTOR_MAX_X or tmaxz < SECTOR_MIN_Z or tminz > SECTOR_MAX_Z:
            continue

        # Ground only: a steep 0.45 cutoff admitted roofs and ramparts (cos 63 deg).
        # 0.72 (~44 deg) is the steepest walkable X-Ray slope that is still terrain.
        e1x, e1y, e1z = x1 - x0, y1 - y0, z1 - z0
        e2x, e2y, e2z = x2 - x0, y2 - y0, z2 - z0
        nx = e1y * e2z - e1z * e2y
        ny = e1z * e2x - e1x * e2z
        nz = e1x * e2y - e1y * e2x
        nlen = math.sqrt(nx * nx + ny * ny + nz * nz)
        if nlen < 1e-6 or (ny / nlen) < 0.72:
            continue

        # 2D barycentric rasterization onto grid
        det = (z1 - z2) * (x0 - x2) + (x2 - x1) * (z0 - z2)
        if abs(det) < 1e-6:
            continue
        inv_det = 1.0 / det

        gx0 = max(0, int(math.floor((tminx - SECTOR_MIN_X) * inv_sx)))
        gx1 = min(grid_n - 1, int(math.ceil((tmaxx - SECTOR_MIN_X) * inv_sx)))
        gz0 = max(0, int(math.floor((tminz - SECTOR_MIN_Z) * inv_sz)))
        gz1 = min(grid_n - 1, int(math.ceil((tmaxz - SECTOR_MIN_Z) * inv_sz)))

        for gz in range(gz0, gz1 + 1):
            pz = SECTOR_MIN_Z + (gz / inv_sz)
            for gx in range(gx0, gx1 + 1):
                px = SECTOR_MIN_X + (gx / inv_sx)
                l0 = ((z1 - z2) * (px - x2) + (x2 - x1) * (pz - z2)) * inv_det
                l1 = ((z2 - z0) * (px - x2) + (x0 - x2) * (pz - z2)) * inv_det
                l2 = 1.0 - l0 - l1
                if l0 >= -0.02 and l1 >= -0.02 and l2 >= -0.02:
                    hy = l0 * y0 + l1 * y1 + l2 * y2
                    if -60.0 <= hy <= 80.0:
                        cell_samples[gz * grid_n + gx].append(hy)

    # Per-cell ground = robust LOW surface: the median of the lowest quarter of
    # samples (outlier-proof floor). All sample counts stay accepted — cform
    # cells often hold only 1-2 large triangles of genuine terrain.
    heights = [-1e9] * (grid_n * grid_n)
    for idx, samples in cell_samples.items():
        if not samples:
            continue
        s = sorted(samples)
        low_n = max(1, len(s) // 4)      # lowest quarter
        lows = s[:low_n]
        heights[idx] = lows[len(lows) // 2]
        filled += 1

    # Spike REJECTION (pre-fill), two rules:
    #  R1: a filled cell hovering > 12 m above the ring median of its filled
    #      neighbours is a floating cap (tower / pipe) — drop it.
    #  R2 (level-edge rule): south of the ATP the cform has NO terrain at all,
    #      only stray 20-30 m pipe/tower tops (verified: whole Z[-250..-230]
    #      strip holds zero faces below 10 m). A cell whose EVERY sample is
    #      above +15 m, with no cell below 0 m within a radius of 4, is outside
    #      the real level floor — drop it; the fill pass levels it with the map.
    def ring_nb(gz, gx, dist):
        out = []
        for dz in range(-dist, dist + 1):
            for dx in range(-dist, dist + 1):
                if dz == 0 and dx == 0:
                    continue
                nz_, nx_ = gz + dz, gx + dx
                if 0 <= nz_ < grid_n and 0 <= nx_ < grid_n:
                    hv = heights[nz_ * grid_n + nx_]
                    if hv > -1e8:
                        out.append(hv)
        return out

    for _pass in range(4):
        dropped = 0
        for gz in range(grid_n):
            for gx in range(grid_n):
                idx = gz * grid_n + gx
                h = heights[idx]
                if h < -1e8:
                    continue
                nb = ring_nb(gz, gx, 2)
                if nb:
                    nb.sort()
                    med = nb[len(nb) // 2]
                    if h - med > 12.0:            # R1: floating top
                        heights[idx] = -1e9
                        dropped += 1
                        continue
                if h > 10.0:                       # R2: level-edge tower tops
                    wide = ring_nb(gz, gx, 4)
                    if not any(v < 5.0 for v in wide):
                        heights[idx] = -1e9
                        dropped += 1
        if dropped == 0:
            break

    # Anti-spike clamp: only FLOATING cells (above neighbours) are pushed down —
    # legitimate steep walls/dugouts (below neighbours) keep their real depth.
    for _pass in range(3):
        clamped = 0
        for gz in range(grid_n):
            for gx in range(grid_n):
                idx = gz * grid_n + gx
                h = heights[idx]
                if h < -1e8:
                    continue
                nb = []
                for dz, dx in ((-1, 0), (1, 0), (0, -1), (0, 1), (-1, -1), (-1, 1), (1, -1), (1, 1)):
                    nz_, nx_ = gz + dz, gx + dx
                    if 0 <= nz_ < grid_n and 0 <= nx_ < grid_n:
                        hv = heights[nz_ * grid_n + nx_]
                        if hv > -1e8:
                            nb.append(hv)
                if len(nb) < 3:
                    continue
                nb.sort()
                med = nb[len(nb) // 2]
                if h - med > 6.0:
                    heights[idx] = med + 6.0
                    clamped += 1
        if clamped == 0:
            break

    # Fill any empty cells via iterative neighbor averaging
    valid_vals = [h for h in heights if h > -1e8]
    fallback_y = (sum(valid_vals) / len(valid_vals)) if valid_vals else -25.0
    for _pass in range(8):
        changed = False
        nxt = heights[:]
        for gz in range(grid_n):
            for gx in range(grid_n):
                idx = gz * grid_n + gx
                if heights[idx] > -1e8:
                    continue
                acc = 0.0
                cnt = 0
                for dz, dx in ((-1, 0), (1, 0), (0, -1), (0, 1)):
                    nz_, nx_ = gz + dz, gx + dx
                    if 0 <= nz_ < grid_n and 0 <= nx_ < grid_n:
                        hv = heights[nz_ * grid_n + nx_]
                        if hv > -1e8:
                            acc += hv
                            cnt += 1
                if cnt > 0:
                    nxt[idx] = acc / cnt
                    changed = True
        heights = nxt
        if not changed:
            break

    heights = [fallback_y if h < -1e8 else h for h in heights]
    min_y = min(heights)
    max_y = max(heights)

    hpath = OUT_DIR / "village_heightmap.bin"
    hdr = struct.pack(
        ">IIII6f",
        HMAP_MAGIC, HMAP_VERSION, grid_n, grid_n,
        SECTOR_MIN_X, SECTOR_MIN_Z, SECTOR_MAX_X, SECTOR_MAX_Z, min_y, max_y,
    )
    hpath.write_bytes(hdr + struct.pack(f">{len(heights)}f", *heights))
    return min_y, max_y, filled


def main() -> int:
    if not SOC_DIR.is_dir():
        print(f"ERROR: SoC directory not found: {SOC_DIR}", file=sys.stderr)
        return 1

    # Reset output folders cleanly (strictly inside Data/CordonReal/)
    if OUT_DIR.exists():
        shutil.rmtree(OUT_DIR)
    OUT_MESHES.mkdir(parents=True, exist_ok=True)
    OUT_TEXTURES.mkdir(parents=True, exist_ok=True)
    RAW_DIR.mkdir(parents=True, exist_ok=True)

    back = ess.make_ru_back_table()
    entries = isc.scan_escape_entries(back)

    print("[1/5] Reading level.spawn for Rookie Village coordinates...")
    sp_data = isc.read_entry(entries["levels\\l01_escape\\level.spawn"])
    actor_pos, landmarks = parse_spawn_landmarks(sp_data)
    print(f"  actor spawn: {actor_pos}")
    for k, v in sorted(landmarks.items())[:12]:
        print(f"  landmark {k}: ({v[0]:.2f}, {v[1]:.2f}, {v[2]:.2f})")

    print("[2/5] Reading level + level.geom (seeking only l01_escape entries)...")
    lvl_data = isc.read_entry(entries["levels\\l01_escape\\level"])
    geom_data = isc.read_entry(entries["levels\\l01_escape\\level.geom"])
    vbs, ibs, swis = parse_geom_buffers(geom_data)
    print(f"  Loaded {len(vbs)} VBs, {len(ibs)} IBs, {len(swis)} SWIs")

    tex_verts, tex_indices, stats = extract_sector_geometry(lvl_data, vbs, ibs, swis)
    print(
        f"  Visuals kept: {stats['kept_visuals']}/{stats['total_visuals']} "
        f"(swi_trimmed={stats['swi_trimmed']}, skip_bounds={stats['skipped_bounds']}, "
        f"skip_lod={stats['skipped_lod']}, skip_empty={stats['skipped_empty']}, "
        f"skip_instances={stats['skipped_instances']})"
    )
    if stats["s2_cnt"]:
        print(f"  UV SHORT2 (/1024): u=[{stats['s2_u_min']:.2f}..{stats['s2_u_max']:.2f}] v=[{stats['s2_v_min']:.2f}..{stats['s2_v_max']:.2f}] ({stats['s2_cnt']:,} verts)")
    if stats["s4_cnt"]:
        print(f"  UV SHORT4 (/2048): u=[{stats['s4_u_min']:.2f}..{stats['s4_u_max']:.2f}] v=[{stats['s4_v_min']:.2f}..{stats['s4_v_max']:.2f}] ({stats['s4_cnt']:,} verts)")

    print("[3/5] Writing Big-Endian .m360 mesh chunks...")
    manifest_meshes, total_verts, total_tris = split_and_write_meshes(tex_verts, tex_indices)
    print(f"  Exported {len(manifest_meshes)} .m360 files ({total_verts:,} verts, {total_tris:,} tris)")

    print("[4/5] Extracting & converting diffuse .dds -> 512x512 DXT1 .t360...")
    wanted_tex = {m[1] for m in manifest_meshes}
    tex_to_t360, missing_tex = extract_and_convert_textures(back, wanted_tex)
    print(f"  Converted {len(tex_to_t360)}/{len(wanted_tex)} unique .t360 textures (missing={len(missing_tex)})")
    if missing_tex:
        print(f"  Missing: {missing_tex[:10]}")

    print("[5/5] Building 256x256 binary heightmap from level.cform...")
    cform_data = isc.read_entry(entries["levels\\l01_escape\\level.cform"])
    min_y, max_y, filled = build_heightmap(cform_data, 256)
    print(f"  Heightmap: 256x256, filled={filled:,}/65,536 cells, Y=[{min_y:.2f}..{max_y:.2f}] m")

    # Verify all .m360 and .t360 files
    mesh_bytes = 0
    for mf, _tex, _vc, _tc, _mt, _bmin, _bmax in manifest_meshes:
        p = OUT_MESHES / mf
        blob = p.read_bytes()
        magic, ver, vc, ic = struct.unpack_from(">IIII", blob, 0)
        assert magic == MESH360_MAGIC and ver == MESH360_VERSION
        assert len(blob) == 48 + vc * 32 + ic * 2
        if ic:
            inds = struct.unpack_from(f">{ic}H", blob, 48 + vc * 32)
            assert max(inds) < vc
        mesh_bytes += len(blob)

    tex_bytes = 0
    for tf in sorted(set(tex_to_t360.values())):
        p = OUT_TEXTURES / tf
        blob = p.read_bytes()
        magic, ver, w, h, mips, fmt_id, _fl, dsize = struct.unpack_from(">IIHHBBHI", blob, 0)
        if not (magic == 0x54333630 and ver == 1 and fmt_id == 1 and 1 <= w <= 512 and 1 <= h <= 512):
            raise AssertionError(f"Bad t360 {tf}: magic={hex(magic)} ver={ver} {w}x{h} mips={mips} fmt={fmt_id}")
        assert (w & (w - 1)) == 0 and (h & (h - 1)) == 0, f"Non-pow2 t360 {tf}: {w}x{h}"
        assert len(blob) == 20 + dsize, f"Size mismatch in {tf}: {len(blob)} != {20 + dsize}"
        tex_bytes += len(blob)

    hmap_bytes = (OUT_DIR / "village_heightmap.bin").stat().st_size

    # Write manifest
    lines = [
        "# Stalker360_Native — Original SoC Cordon Sectors (Rookie Village + Bunker + Road + ATP)",
        f"sector_bounds {SECTOR_MIN_X:.2f} {SECTOR_MAX_X:.2f} {SECTOR_MIN_Z:.2f} {SECTOR_MAX_Z:.2f}",
    ]
    if actor_pos:
        lines.append(f"player_spawn {actor_pos[0]:.3f} {actor_pos[1]:.3f} {actor_pos[2]:.3f}")
    for k, v in sorted(landmarks.items()):
        lines.append(f"landmark {k} {v[0]:.3f} {v[1]:.3f} {v[2]:.3f}")
    lines.append(
        f"heightmap village_heightmap.bin 256 256 "
        f"{SECTOR_MIN_X:.2f} {SECTOR_MIN_Z:.2f} {SECTOR_MAX_X:.2f} {SECTOR_MAX_Z:.2f} {min_y:.3f} {max_y:.3f}"
    )
    lines.append("# mesh <m360_rel> <t360_rel_or_none> <verts> <tris> <mat> <bminX bminY bminZ> <bmaxX bmaxY bmaxZ>")
    for mf, tex, vc, tc, mt, bmin, bmax in manifest_meshes:
        trel = f"Textures/{tex_to_t360[tex]}" if tex in tex_to_t360 else "NONE"
        lines.append(
            f"mesh Meshes/{mf} {trel} {vc} {tc} {mt} "
            f"{bmin[0]:.2f} {bmin[1]:.2f} {bmin[2]:.2f} {bmax[0]:.2f} {bmax[1]:.2f} {bmax[2]:.2f}"
        )
    (OUT_DIR / "village_manifest.txt").write_text("\n".join(lines) + "\n", encoding="utf-8", newline="\n")

    total_mb = (mesh_bytes + tex_bytes + hmap_bytes) / (1024.0 * 1024.0)
    print()
    print("=== EXPORT SUMMARY ===")
    print(f"  .m360 meshes:   {len(manifest_meshes):>4} files, {mesh_bytes/1024/1024:5.2f} MB ({total_verts:,} verts, {total_tris:,} tris)")
    print(f"  .t360 textures: {len(set(tex_to_t360.values())):>4} files, {tex_bytes/1024/1024:5.2f} MB")
    print(f"  heightmap:         1 file,  {hmap_bytes/1024:5.1f} KB")
    print(f"  TOTAL:          {total_mb:.2f} MB -> {OUT_DIR}")
    print("  ALL .m360 / .t360 / heightmap validations PASSED!")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
