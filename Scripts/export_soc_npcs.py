#!/usr/bin/env python3
"""
export_soc_npcs.py — Export 4 authentic S.T.A.L.K.E.R.: Shadow of Chernobyl
Cordon NPC models (.ogf -> .m360 + .t360) from gamedata.db* into:
  Stalker360_Native/Data/CordonReal/NPCs/

Outputs:
  - Data/CordonReal/NPCs/<npc_id>_<submesh_idx>.m360 (32 B/vert Pos+Norm+UV, 16-bit BE)
  - Data/CordonReal/NPCs/Textures/<safe_name>.t360   (DXT1, pow2 <= 512x512, BE)
  - Data/CordonReal/NPCs/npcs_manifest.txt

Uses ONLY chunk-1 index tables + seek() reads (never loads full GB archives into RAM).
Does NOT touch C++ code, default.xex, MSBuild, or deploy scripts.
"""

from __future__ import annotations

import io
import math
import shutil
import struct
import subprocess
import sys
from pathlib import Path
from PIL import Image

SCRIPTS = Path(__file__).resolve().parent
ROOT = SCRIPTS.parent
SOC_DIR = Path(r"C:\Games\S.T.A.L.K.E.R. Shadow of Chernobyl")
OUT_DIR = ROOT / "Stalker360_Native" / "Data" / "CordonReal" / "NPCs"
OUT_TEXTURES = OUT_DIR / "Textures"
RAW_DIR = ROOT / "AssetsRaw" / "CordonReal" / "NPCs"
CONVERT_TEX = SCRIPTS / "convert_tex.py"

sys.path.insert(0, str(SCRIPTS))
import extract_soc_sounds as ess  # verified RU trivial_encryptor + LZHUF (MAX_FREQ=0x4000)

MESH360_MAGIC = 0x4D333630
MESH360_VERSION = 1
TEX360_MAGIC = 0x54333630
TEX360_VERSION = 1
MAX_U16_VERTS = 65535

TARGETS: list[tuple[str, str]] = [
    ("novice", r"meshes\actors\novice\green_stalker_1.ogf"),
    ("wolf", r"meshes\actors\neytral\stalker_neytral_balon_1.ogf"),
    ("bandit", r"meshes\actors\bandit\stalker_bandit_1.ogf"),
    ("trader", r"meshes\actors\trader\trader.ogf"),
]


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


def iter_chunks(data: bytes):
    pos = 0
    n = len(data)
    while pos + 8 <= n:
        cid, csz = struct.unpack_from("<II", data, pos)
        pos += 8
        yield cid & 0x7FFFFFFF, data[pos : pos + csz]
        pos += csz


def scan_db_entries(
    back: list[int], wanted_ogfs: set[str]
) -> tuple[
    dict[str, tuple[Path, str, int, int, int]],
    dict[str, tuple[Path, str, int, int, int]],
]:
    """Scan ONLY chunk-1 index tables for target actor .ogf files and textures\\act\\*.dds."""
    ogf_found: dict[str, tuple[Path, str, int, int, int]] = {}
    dds_found: dict[str, tuple[Path, str, int, int, int]] = {}
    wanted_lower = {p.lower() for p in wanted_ogfs}

    # Sorted so later patch archives (.dba..dbd) override earlier ones (.db0..db9)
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
            if nl in wanted_lower:
                ogf_found[nl] = (db_path, nm, ptr, comp_sz, real_sz)
            elif nl.startswith("textures\\act\\") and nl.endswith(".dds") and "_bump" not in nl:
                dds_found[nl] = (db_path, nm, ptr, comp_sz, real_sz)

    return ogf_found, dds_found


def read_entry(entry: tuple[Path, str, int, int, int]) -> bytes:
    db_path, _nm, ptr, comp_sz, real_sz = entry
    with open(db_path, "rb") as f:
        f.seek(ptr)
        raw = f.read(comp_sz)
    if len(raw) != comp_sz:
        raise RuntimeError(f"Short read from {db_path.name} at {ptr}: {len(raw)} != {comp_sz}")
    if comp_sz != real_sz:
        raw = ess.lzhuf_decompress(raw, real_sz)
    return raw


def parse_child_submesh(ch_data: bytes, ogf_path: str, child_idx: int) -> dict:
    tex = ""
    vfmt = 0
    vcnt = 0
    vdata = b""
    icnt = 0
    idata = b""
    swi0 = None
    swi_count = 0

    for scid, sdata in iter_chunks(ch_data):
        if scid == 2:  # OGF_TEXTURE
            tex = sdata.split(b"\x00", 1)[0].decode("cp1251", errors="ignore").strip()
        elif scid == 3:  # OGF_VERTICES
            if len(sdata) < 8:
                raise RuntimeError(f"{ogf_path} child {child_idx}: truncated OGF_VERTICES")
            vfmt, vcnt = struct.unpack_from("<II", sdata, 0)
            vdata = sdata[8:]
        elif scid == 4:  # OGF_INDICES
            if len(sdata) < 4:
                raise RuntimeError(f"{ogf_path} child {child_idx}: truncated OGF_INDICES")
            icnt = struct.unpack_from("<I", sdata, 0)[0]
            idata = sdata[4:]
        elif scid == 6:  # OGF_SWIDATA
            if len(sdata) < 20:
                raise RuntimeError(f"{ogf_path} child {child_idx}: truncated OGF_SWIDATA")
            swi_count = struct.unpack_from("<I", sdata, 16)[0]
            if swi_count > 0 and len(sdata) >= 28:
                swi0 = struct.unpack_from("<IHH", sdata, 20)  # (offset, num_tris, num_verts)

    if vcnt == 0 or icnt == 0:
        raise RuntimeError(f"{ogf_path} child {child_idx}: empty mesh (vcnt={vcnt}, icnt={icnt})")
    if vcnt > MAX_U16_VERTS:
        raise RuntimeError(f"{ogf_path} child {child_idx}: vcnt={vcnt} exceeds uint16 limit")

    if len(vdata) % vcnt != 0:
        raise RuntimeError(
            f"{ogf_path} child {child_idx}: vertex buffer size {len(vdata)} not divisible by vcnt={vcnt}"
        )
    stride = len(vdata) // vcnt
    if stride == 64:
        # 2-link vertRenderFVF2L (e.g. 0x240e3300): m0(u16) m1(u16) P(3f) N(3f) T(3f) B(3f) w(f) UV(2f)
        p_off, n_off, uv_off = 4, 16, 56
    elif stride == 60:
        # 1-link (e.g. 0x12071980): P(3f) N(3f) T(3f) B(3f) UV(2f) matrix(u32)
        p_off, n_off, uv_off = 0, 12, 48
    else:
        raise RuntimeError(
            f"{ogf_path} child {child_idx}: unsupported vertex stride={stride} (vfmt=0x{vfmt:08x})"
        )

    if len(idata) < icnt * 2:
        raise RuntimeError(f"{ogf_path} child {child_idx}: truncated index buffer")
    all_inds = struct.unpack_from(f"<{icnt}H", idata, 0)

    # Strictly slice LOD 0 from OGF_SWIDATA when present
    if swi0 is not None:
        lod_off, lod_tris, _lod_verts = swi0
        lod_icnt = lod_tris * 3
        if lod_off + lod_icnt > icnt:
            raise RuntimeError(
                f"{ogf_path} child {child_idx}: SWI LOD0 out of range "
                f"(off={lod_off}, tris={lod_tris}, icnt={icnt})"
            )
        inds_raw = all_inds[lod_off : lod_off + lod_icnt]
    else:
        if icnt % 3 != 0:
            raise RuntimeError(f"{ogf_path} child {child_idx}: icnt={icnt} not divisible by 3")
        inds_raw = all_inds

    # Compact / remap only vertices referenced by LOD 0 indices
    remap: dict[int, int] = {}
    verts: list[tuple[float, float, float, float, float, float, float, float]] = []
    inds: list[int] = []
    for oi in inds_raw:
        if oi >= vcnt:
            raise RuntimeError(f"{ogf_path} child {child_idx}: index {oi} >= vcnt {vcnt}")
        ni = remap.get(oi)
        if ni is None:
            base = oi * stride
            px, py, pz = struct.unpack_from("<3f", vdata, base + p_off)
            nx, ny, nz = struct.unpack_from("<3f", vdata, base + n_off)
            u, v = struct.unpack_from("<2f", vdata, base + uv_off)
            ni = len(verts)
            remap[oi] = ni
            verts.append((px, py, pz, nx, ny, nz, u, v))
        inds.append(ni)

    if len(verts) > MAX_U16_VERTS:
        raise RuntimeError(f"{ogf_path} child {child_idx}: compacted vcnt={len(verts)} exceeds uint16")

    return {
        "tex": tex,
        "vfmt": vfmt,
        "stride": stride,
        "swi_count": swi_count,
        "raw_vcnt": vcnt,
        "raw_icnt": icnt,
        "verts": verts,
        "inds": inds,
    }


def parse_actor_ogf(raw: bytes, ogf_path: str) -> list[dict]:
    hdr_ver = None
    children: list[dict] = []

    for cid, cdata in iter_chunks(raw):
        if cid == 1:  # OGF_HEADER
            hdr_ver, _mtype, _sid = struct.unpack_from("<BBH", cdata, 0)
            if hdr_ver != 4:
                raise RuntimeError(f"{ogf_path}: unexpected OGF version {hdr_ver} (expected 4)")
        elif cid == 9:  # OGF_CHILDREN
            for ci, ch_data in iter_chunks(cdata):
                children.append(parse_child_submesh(ch_data, ogf_path, ci))

    if hdr_ver is None or not children:
        raise RuntimeError(f"{ogf_path}: missing header or child submeshes")
    return children


def normalize_npc_submeshes(submeshes: list[dict]) -> None:
    """Shift feet to Y=0.000, rotate 180 deg around Y (face +Z), normalize normals."""
    global_min_y = min(v[1] for sm in submeshes for v in sm["verts"])
    for sm in submeshes:
        out = []
        for px, py, pz, nx, ny, nz, u, v in sm["verts"]:
            # 180 deg around Y preserves winding (det = +1)
            x2 = -px
            y2 = py - global_min_y
            z2 = -pz
            nx2 = -nx
            ny2 = ny
            nz2 = -nz
            nlen = math.sqrt(nx2 * nx2 + ny2 * ny2 + nz2 * nz2)
            if nlen > 1e-6:
                inv = 1.0 / nlen
                nx2 *= inv
                ny2 *= inv
                nz2 *= inv
            else:
                nx2, ny2, nz2 = 0.0, 1.0, 0.0
            out.append((x2, y2, z2, nx2, ny2, nz2, u, v))
        sm["verts"] = out


def write_m360(
    path: Path,
    verts: list[tuple[float, float, float, float, float, float, float, float]],
    inds: list[int],
    mat_tag: int = 1,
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


def convert_textures(
    dds_found: dict[str, tuple[Path, str, int, int, int]],
    wanted_tex: set[str],
) -> dict[str, str]:
    tex_to_t360: dict[str, str] = {}
    for tex in sorted(wanted_tex):
        key = f"textures\\{tex.lower()}.dds"
        if key not in dds_found:
            raise RuntimeError(f"Missing diffuse DDS texture in gamedata.db*: {key}")
        data = read_entry(dds_found[key])
        if data[:4] != b"DDS ":
            raise RuntimeError(f"Invalid DDS header for {key}: {data[:4]!r}")

        im = Image.open(io.BytesIO(data))
        im.load()
        rgba = im.convert("RGBA")
        # Composite alpha onto dark neutral background if DDS has transparency
        if rgba.getextrema()[3][0] < 255:
            bg = Image.new("RGBA", rgba.size, (46, 48, 42, 255))
            rgb = Image.alpha_composite(bg, rgba).convert("RGB")
        else:
            rgb = rgba.convert("RGB")

        safe = sanitize_name(tex)
        png = RAW_DIR / f"{safe}.png"
        t360_name = f"{safe}.t360"
        t360_path = OUT_TEXTURES / t360_name
        rgb.save(png)

        cmd = [
            sys.executable, "-I", str(CONVERT_TEX),
            str(png), str(t360_path),
            "--format", "dxt1", "--max-size", "512",
        ]
        res = subprocess.run(cmd, check=False, capture_output=True, text=True)
        if res.returncode != 0:
            raise RuntimeError(f"convert_tex failed on {png.name}:\n{res.stdout}\n{res.stderr}")
        tex_to_t360[tex] = t360_name
    return tex_to_t360


def validate_m360(path: Path) -> tuple[int, int, tuple[float, float, float], tuple[float, float, float], int]:
    blob = path.read_bytes()
    if len(blob) < 48:
        raise AssertionError(f"{path.name}: too small ({len(blob)} bytes)")
    magic, ver, vc, ic, x0, y0, z0, x1, y1, z1, _mt, _res = struct.unpack_from(">IIII6fII", blob, 0)
    assert magic == MESH360_MAGIC, f"{path.name}: bad magic {hex(magic)}"
    assert ver == MESH360_VERSION, f"{path.name}: bad version {ver}"
    assert vc > 0, f"{path.name}: vc == 0"
    assert ic > 0 and ic % 3 == 0, f"{path.name}: bad ic == {ic}"
    assert len(blob) == 48 + vc * 32 + ic * 2, f"{path.name}: size mismatch {len(blob)}"

    unpack_v = struct.Struct(">8f").unpack_from
    for i in range(vc):
        vals = unpack_v(blob, 48 + i * 32)
        for fval in vals:
            if not math.isfinite(fval):
                raise AssertionError(f"{path.name}: non-finite float in vert {i}: {vals}")

    inds = struct.unpack_from(f">{ic}H", blob, 48 + vc * 32)
    assert max(inds) < vc, f"{path.name}: index {max(inds)} >= vc {vc}"
    return vc, ic // 3, (x0, y0, z0), (x1, y1, z1), len(blob)


def validate_t360(path: Path) -> tuple[int, int, int, int]:
    blob = path.read_bytes()
    if len(blob) < 20:
        raise AssertionError(f"{path.name}: too small ({len(blob)} bytes)")
    magic, ver, w, h, mips, fmt_id, _fl, dsize = struct.unpack_from(">IIHHBBHI", blob, 0)
    assert magic == TEX360_MAGIC, f"{path.name}: bad magic {hex(magic)}"
    assert ver == TEX360_VERSION, f"{path.name}: bad version {ver}"
    assert fmt_id == 1, f"{path.name}: bad fmt_id {fmt_id} (expected DXT1=1)"
    assert 1 <= w <= 512 and 1 <= h <= 512, f"{path.name}: dims {w}x{h} out of bounds"
    assert (w & (w - 1)) == 0 and (h & (h - 1)) == 0, f"{path.name}: non-pow2 {w}x{h}"
    assert len(blob) == 20 + dsize, f"{path.name}: size mismatch {len(blob)} != {20 + dsize}"
    return w, h, mips, len(blob)


def main() -> int:
    if not SOC_DIR.is_dir():
        print(f"ERROR: SoC directory not found: {SOC_DIR}", file=sys.stderr)
        return 1

    if OUT_DIR.exists():
        shutil.rmtree(OUT_DIR)
    OUT_DIR.mkdir(parents=True, exist_ok=True)
    OUT_TEXTURES.mkdir(parents=True, exist_ok=True)
    RAW_DIR.mkdir(parents=True, exist_ok=True)

    print("[1/4] Scanning chunk-1 index tables of gamedata.db*...")
    back = ess.make_ru_back_table()
    wanted_ogfs = {p for _id, p in TARGETS}
    ogf_found, dds_found = scan_db_entries(back, wanted_ogfs)
    for npc_id, ogf_path in TARGETS:
        if ogf_path.lower() not in ogf_found:
            raise RuntimeError(f"Target OGF not found for {npc_id}: {ogf_path}")
    print(f"  Found all {len(TARGETS)} target OGFs and {len(dds_found)} act\\*.dds candidates")

    print("[2/4] Extracting & parsing OGF actor meshes (LOD 0 via OGF_SWIDATA)...")
    npc_records = []
    wanted_tex: set[str] = set()
    for npc_id, ogf_path in TARGETS:
        entry = ogf_found[ogf_path.lower()]
        raw = read_entry(entry)
        submeshes = parse_actor_ogf(raw, ogf_path)
        normalize_npc_submeshes(submeshes)

        total_vc = 0
        total_tc = 0
        nbmin = [1e9, 1e9, 1e9]
        nbmax = [-1e9, -1e9, -1e9]
        sub_out = []

        for idx, sm in enumerate(submeshes):
            mname = f"{npc_id}_{idx}.m360"
            mpath = OUT_DIR / mname
            bmin, bmax = write_m360(mpath, sm["verts"], sm["inds"], mat_tag=1)
            wanted_tex.add(sm["tex"])
            vc, tc, vbmin, vbmax, mbytes = validate_m360(mpath)
            total_vc += vc
            total_tc += tc
            for a in range(3):
                if vbmin[a] < nbmin[a]: nbmin[a] = vbmin[a]
                if vbmax[a] > nbmax[a]: nbmax[a] = vbmax[a]
            sub_out.append((idx, mname, sm["tex"], vc, tc, mbytes))
            print(
                f"  {mname:<14} tex={sm['tex']:<28} stride={sm['stride']} "
                f"swi={sm['swi_count']:<4} verts={vc:<5} tris={tc:<5} "
                f"(raw={sm['raw_vcnt']}/{sm['raw_icnt']//3})"
            )

        height = nbmax[1] - nbmin[1]
        assert abs(nbmin[1]) < 1e-4, f"{npc_id}: feet minY={nbmin[1]:.5f} != 0"
        assert 1.55 <= height <= 2.00, f"{npc_id}: unexpected height {height:.3f} m"

        npc_records.append(
            {
                "id": npc_id,
                "ogf": ogf_path,
                "submeshes": sub_out,
                "verts": total_vc,
                "tris": total_tc,
                "bmin": tuple(nbmin),
                "bmax": tuple(nbmax),
            }
        )

    print(f"[3/4] Extracting & converting {len(wanted_tex)} diffuse DDS -> T360 (DXT1, <=512x512)...")
    tex_to_t360 = convert_textures(dds_found, wanted_tex)
    tex_info: dict[str, tuple[int, int, int, int]] = {}
    for _tex, tf in sorted(tex_to_t360.items()):
        tpath = OUT_TEXTURES / tf
        w, h, mips, tbytes = validate_t360(tpath)
        tex_info[tf] = (w, h, mips, tbytes)
        print(f"  Textures/{tf:<34} {w}x{h} mips={mips:<2} {tbytes:>8,} B")

    print("[4/4] Writing npcs_manifest.txt...")
    lines = [
        "# Stalker360_Native — Original SoC Cordon NPCs (.ogf -> .m360 + .t360, LOD 0, Y-up feet=0, facing +Z)",
        "# npc <id> <source_ogf> <submesh_count> <total_verts> <total_tris> <minX minY minZ> <maxX maxY maxZ>",
        "# submesh <npc_id> <idx> <m360_rel> <t360_rel> <verts> <tris>",
    ]
    mesh_bytes = 0
    for rec in npc_records:
        bmin = rec["bmin"]
        bmax = rec["bmax"]
        lines.append(
            f"npc {rec['id']} {rec['ogf']} {len(rec['submeshes'])} {rec['verts']} {rec['tris']} "
            f"{bmin[0]:.3f} {bmin[1]:.3f} {bmin[2]:.3f} {bmax[0]:.3f} {bmax[1]:.3f} {bmax[2]:.3f}"
        )
        for idx, mname, tex, vc, tc, mbytes in rec["submeshes"]:
            mesh_bytes += mbytes
            trel = f"Textures/{tex_to_t360[tex]}"
            lines.append(f"submesh {rec['id']} {idx} {mname} {trel} {vc} {tc}")

    manifest_path = OUT_DIR / "npcs_manifest.txt"
    manifest_path.write_text("\n".join(lines) + "\n", encoding="utf-8", newline="\n")

    tex_bytes = sum(info[3] for info in tex_info.values())
    total_mb = (mesh_bytes + tex_bytes) / (1024.0 * 1024.0)
    print()
    print("=== EXPORT SUMMARY ===")
    for rec in npc_records:
        h = rec["bmax"][1] - rec["bmin"][1]
        tex_list = ", ".join(tex_to_t360[s[2]] for s in rec["submeshes"])
        print(
            f"  {rec['id']:<7} | {rec['ogf']:<45} | {rec['verts']:>5} v / {rec['tris']:>5} t | "
            f"H={h:.2f}m | Y=[{rec['bmin'][1]:.2f}..{rec['bmax'][1]:.2f}] | {tex_list}"
        )
    print(f"  Total .m360: {sum(len(r['submeshes']) for r in npc_records)} files, {mesh_bytes/1024:.1f} KB")
    print(f"  Total .t360: {len(tex_info)} files, {tex_bytes/1024:.1f} KB")
    print(f"  Total size:  {total_mb:.2f} MB")
    print(f"  Manifest:    {manifest_path}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
