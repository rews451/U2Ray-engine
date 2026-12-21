#!/usr/bin/env python3
"""
extract_soc_textures.py — Extract authentic S.T.A.L.K.E.R.: Shadow of Chernobyl
diffuse .dds textures from gamedata.db* (chunk-1 index + direct seek() reads
ONLY — never loads gigabyte archives into RAM), rebuild all 15 512x512 .t360
tiles and UV-matched atlases using convert_tex.py (DXT1, 10 mips, Big-Endian
Xbox 360 format, 174796 bytes each), and sync to Build/Data/Assets/.

Does NOT touch C++ code, shaders, .m360 meshes, cordon_level.txt, default.xex,
or Xbox 360 deploy.
"""

from __future__ import annotations

import hashlib
import importlib.util
import io
import shutil
import struct
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
from PIL import Image, ImageDraw, ImageEnhance, ImageStat

SCRIPTS = Path(__file__).resolve().parent
ROOT = SCRIPTS.parent
SOC_DIR = Path(r"C:\Games\S.T.A.L.K.E.R. Shadow of Chernobyl")
RAW_DIR = ROOT / "AssetsRaw" / "SocTextures"
ASSETS_DIR = ROOT / "Stalker360_Native" / "Data" / "Assets"
BUILD_ASSETS = ROOT / "Build" / "Data" / "Assets"
CONVERT_TEX = SCRIPTS / "convert_tex.py"

sys.path.insert(0, str(SCRIPTS))
import extract_soc_sounds as ess  # reuse verified RU trivial_encryptor + LZHUF (MAX_FREQ=0x4000)

# Exact verified SoC diffuse .dds sources (all non-bump, non-thm)
SOC_DDS = {
    "zemlya":   r"textures\grnd\grnd_zemlya_iov.dds",
    "asphalt":  r"textures\grnd\grnd_asphalt1.dds",
    "dirt":     r"textures\grnd\grnd_dirt2.dds",
    "brick":    r"textures\ston\ston_brick_cegla.dds",
    "rebar":    r"textures\crete\crete_walls_j12.dds",
    "beton":    r"textures\crete\crete_beton_1.dds",
    "planks":   r"textures\wood\wood_doski2.dds",
    "box":      r"textures\prop\prop_box1.dds",
    "rust04":   r"textures\mtl\mtl_rja_iov_01.dds",
    "rust05":   r"textures\mtl\mtl_rust_dark_iov.dds",
    "barrel":   r"textures\prop\prop_barrel2.dds",
    "stucco":   r"textures\ston\ston_stuccowall_iov_01.dds",
    "kamaz":    r"textures\veh\veh_kamaz_base1.dds",
    "rocks":    r"textures\ston\ston_rocks1.dds",
    "pole":     r"textures\ston\ston_beton_03_stolb.dds",
    "bark":     r"textures\trees\trees_bark_a_01.dds",
    "grass":    r"textures\grnd\grnd_trava_kuchki.dds",
}

# Mapping for the final report: t360_name -> list of SOC_DDS keys
T360_SOURCES = {
    "ground_mud_leaves.t360":  ["zemlya"],
    "asphalt_worn.t360":       ["asphalt"],
    "trail_rocky.t360":        ["dirt"],
    "brick_broken.t360":       ["brick"],
    "concrete_rebar.t360":     ["rebar"],
    "planks_black.t360":       ["planks"],
    "metal_rust_04.t360":      ["rust04"],
    "metal_rust_05.t360":      ["rust05"],
    "house_village.t360":      ["stucco", "rust04", "planks", "brick", "beton"],
    "crate_wood.t360":         ["box"],
    "barrel_rust.t360":        ["barrel"],
    "concrete_fbs.t360":       ["beton"],
    "truck_rust.t360":         ["kamaz", "planks"],
    "cordon_props_atlas.t360": ["rocks", "beton", "pole", "rust05"],
    "pine_tree.t360":          ["bark", "grass"],
}


def load_legacy(name: str):
    path = SCRIPTS / f"{name}.py"
    spec = importlib.util.spec_from_file_location(name, path)
    mod = importlib.util.module_from_spec(spec)
    sys.modules[name] = mod
    spec.loader.exec_module(mod)
    return mod


def scan_dds_index(db_paths: list[Path], back: list[int], wanted_lower: set[str]) -> dict[str, tuple[Path, str, int, int, int]]:
    """Read ONLY chunk 1 index table from each .db archive to locate wanted .dds files."""
    found: dict[str, tuple[Path, str, int, int, int]] = {}
    for db_path in db_paths:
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
            if nl in wanted_lower and nl not in found:
                found[nl] = (db_path, nm, ptr, comp_sz, real_sz)
        if len(found) == len(wanted_lower):
            break
    return found


def extract_dds_image(entry: tuple[Path, str, int, int, int], bg_rgb=(46, 54, 32)) -> Image.Image:
    """Seek straight to DDS offset, read only comp_sz bytes, decode via Pillow DdsImagePlugin."""
    db_path, nm, ptr, comp_sz, real_sz = entry
    with open(db_path, "rb") as f:
        f.seek(ptr)
        data = f.read(comp_sz)
        if data[:4] != b"DDS ":
            f.seek(ptr + 8)
            alt = f.read(comp_sz)
            if alt[:4] == b"DDS ":
                data = alt
    if data[:4] != b"DDS ":
        raise RuntimeError(f"DDS header mismatch for {nm} in {db_path.name}: {data[:4]!r}")
    if comp_sz != real_sz:
        data = ess.lzhuf_decompress(data, real_sz)

    im = Image.open(io.BytesIO(data))
    im.load()
    if im.mode in ("RGBA", "LA") or ("transparency" in im.info):
        rgba = im.convert("RGBA")
        # Composite semi-transparent foliage/decals over earthy dark olive so opaque DXT1 has no black holes
        bg = Image.new("RGBA", rgba.size, (bg_rgb[0], bg_rgb[1], bg_rgb[2], 255))
        return Image.alpha_composite(bg, rgba).convert("RGB")
    return im.convert("RGB")


def fit(img: Image.Image, size: tuple[int, int], rotate: int = 0, gain: float = 1.0) -> Image.Image:
    out = img.rotate(rotate, expand=True) if rotate else img
    if out.size != size:
        out = out.resize(size, Image.Resampling.LANCZOS)
    if gain != 1.0:
        out = ImageEnhance.Brightness(out).enhance(gain)
    return out


def vgrad_mask(size: tuple[int, int], y0: float, y1: float, v0: int = 0, v1: int = 255) -> Image.Image:
    w, h = size
    mask = Image.new("L", (1, h))
    px = mask.load()
    for y in range(h):
        t = (y / max(1, h - 1) - y0) / max(1e-6, y1 - y0)
        t = 0.0 if t < 0.0 else (1.0 if t > 1.0 else t)
        px[0, y] = int(v0 + (v1 - v0) * t)
    return mask.resize(size, Image.Resampling.BILINEAR)


def damp_bottom(img: Image.Image, start: float, keep: float) -> Image.Image:
    dark = ImageEnhance.Brightness(img).enhance(keep)
    return Image.composite(dark, img, vgrad_mask(img.size, start, 1.0))


def build_house_atlas(tex: dict[str, Image.Image]) -> Image.Image:
    """512x512 house atlas matching cordon_house.m360 UVs:
         y   0..255  full width          plaster wall strip
         y 256..383  full width          rusty metal roof strip
         y 384..511  x 0..127 planks | 128..255 window | 256..383 brick | 384..511 concrete
    """
    img = Image.new("RGB", (512, 512))
    img.paste(damp_bottom(fit(tex["stucco"], (512, 256)), 0.68, 0.72), (0, 0))
    img.paste(fit(tex["rust04"], (512, 128), gain=0.88), (0, 256))
    img.paste(fit(tex["planks"], (128, 128)), (0, 384))

    glass = Image.new("RGB", (128, 128), (20, 25, 31))
    refl = Image.new("RGB", (128, 128), (52, 60, 70))
    band = Image.new("L", (128, 128), 0)
    ImageDraw.Draw(band).polygon([(6, 118), (44, 118), (104, 8), (78, 8)], fill=150)
    glass = Image.composite(refl, glass, band)
    glass = damp_bottom(glass, 0.55, 1.35)
    img.paste(glass, (128, 384))

    img.paste(fit(tex["brick"], (128, 128)), (256, 384))
    img.paste(fit(tex["beton"], (128, 128)), (384, 384))

    draw = ImageDraw.Draw(img)
    frame = (74, 62, 50)
    draw.rectangle([128, 384, 255, 511], outline=frame, width=9)
    draw.line([(192, 384), (192, 511)], fill=frame, width=7)
    draw.line([(128, 448), (255, 448)], fill=frame, width=7)
    return img


def build_crate_atlas(tex: dict[str, Image.Image]) -> Image.Image:
    """crate_wood.t360: authentic SoC prop_box1 + dark iron rim & rivets."""
    img = fit(tex["box"], (512, 512))
    draw = ImageDraw.Draw(img)
    draw.rectangle([0, 0, 511, 511], outline=(56, 54, 48), width=20)
    draw.rectangle([20, 20, 491, 491], outline=(82, 74, 62), width=3)
    for rx in (11, 500):
        for ry in (11, 128, 256, 384, 500):
            draw.ellipse([rx - 4, ry - 4, rx + 4, ry + 4], fill=(104, 98, 88), outline=(28, 26, 24))
    for rx in (128, 256, 384):
        for ry in (11, 500):
            draw.ellipse([rx - 4, ry - 4, rx + 4, ry + 4], fill=(104, 98, 88), outline=(28, 26, 24))
    return img


def build_barrel_atlas(tex: dict[str, Image.Image]) -> Image.Image:
    """barrel_rust.t360: authentic SoC prop_barrel2 + rolled rib shadow lines."""
    img = fit(tex["barrel"], (512, 512))
    draw = ImageDraw.Draw(img)
    for ry in (160, 176, 336, 352):
        draw.line([(0, ry), (511, ry)], fill=(34, 24, 20), width=2)
    return img


def build_fbs_atlas(tex: dict[str, Image.Image]) -> Image.Image:
    """concrete_fbs.t360: authentic SoC crete_beton_1 + formwork seams."""
    img = fit(tex["beton"], (512, 512))
    draw = ImageDraw.Draw(img)
    draw.rectangle([3, 3, 508, 508], outline=(68, 70, 64), width=6)
    draw.line([(0, 256), (511, 256)], fill=(74, 76, 70), width=4)
    return img


def build_truck_atlas(tex: dict[str, Image.Image], props) -> Image.Image:
    """truck_rust.t360: TL cab <- veh_kamaz_base1, BL cargo bed <- wood_doski2 + stakes;
    TR (windshield/grille) and BR (tyres/chassis) preserved from legacy builder."""
    base = RAW_DIR / "_proc_truck_rust.png"
    props.gen_truck_rust_texture(base)
    img = Image.open(base).convert("RGB")
    img.paste(fit(tex["kamaz"], (256, 256)), (0, 0))
    img.paste(fit(tex["planks"], (256, 256), rotate=90, gain=1.08), (0, 256))
    draw = ImageDraw.Draw(img)
    for sx in (18, 124, 232):
        draw.rectangle([sx - 4, 256, sx + 4, 511], fill=(78, 52, 38), outline=(44, 30, 22))
    return img


def build_props_atlas(tex: dict[str, Image.Image], props) -> Image.Image:
    """cordon_props_atlas.t360: TR-left hearth stones <- ston_rocks1,
    BL PO-2 fence <- crete_beton_1, BR-top pole <- ston_beton_03_stolb,
    BR-bottom-left steel <- mtl_rust_dark_iov."""
    base = RAW_DIR / "_proc_cordon_props_atlas.png"
    props.gen_cordon_props_atlas_texture(base)
    img = Image.open(base).convert("RGB")
    img.paste(fit(tex["rocks"], (128, 256), gain=0.82), (256, 0))
    img.paste(damp_bottom(fit(tex["beton"], (256, 256)), 0.70, 0.78), (0, 256))
    img.paste(fit(tex["pole"], (256, 128)), (256, 256))
    img.paste(fit(tex["rust05"], (128, 128)), (256, 384))
    draw = ImageDraw.Draw(img)
    draw.line([(384, 0), (384, 255)], fill=(22, 20, 18), width=2)
    draw.rectangle([3, 259, 252, 508], outline=(78, 80, 74), width=4)
    draw.line([(256, 384), (511, 384)], fill=(42, 38, 34), width=2)
    draw.line([(384, 384), (384, 511)], fill=(42, 38, 34), width=2)
    return img


def build_pine_tree_atlas(tex: dict[str, Image.Image]) -> Image.Image:
    """pine_tree.t360 matching cordon_tree.m360 & nature props:
         x   0..255  UV_BARK  <- trees_bark_a_01.dds (vertical bark)
         x 256..511  UV_GRASS <- grnd_trava_kuchki.dds (opaque olive grass/needles)
    """
    img = Image.new("RGB", (512, 512))
    img.paste(fit(tex["bark"], (256, 512)), (0, 0))
    img.paste(fit(tex["grass"], (256, 512)), (256, 0))
    return img


def convert_tex_job(png: Path, t360: Path) -> str:
    cmd = [sys.executable, "-I", str(CONVERT_TEX), str(png), str(t360), "--format", "dxt1", "--max-size", "512"]
    res = subprocess.run(cmd, check=False, capture_output=True, text=True)
    out = (res.stdout or "") + (res.stderr or "")
    if res.returncode != 0:
        raise RuntimeError(f"convert_tex failed ({res.returncode}) for {png.name}:\n{out}")
    return out


def verify_t360(path: Path) -> tuple[int, int, int, int]:
    blob = path.read_bytes()
    magic, ver, w, h, mips, fmt_id, _flags, dsize = struct.unpack(">IIHHBBHI", blob[:20])
    assert magic == 0x54333630 and ver == 1, f"Bad header in {path.name}: magic={hex(magic)} ver={ver}"
    assert (w, h) == (512, 512) and fmt_id == 1 and mips == 10, (
        f"Unexpected format in {path.name}: {w}x{h} mips={mips} fmt={fmt_id}"
    )
    assert len(blob) == 20 + dsize == 174796, f"Size mismatch in {path.name}: {len(blob)}"
    payload = blob[20:]
    assert any(payload), f"Zero payload in {path.name}"
    assert len(set(payload[:4096])) > 4, f"Constant payload in {path.name}"
    return w, h, mips, len(blob)


def sha256_file(path: Path) -> str:
    return hashlib.sha256(path.read_bytes()).hexdigest()


def main() -> int:
    if not SOC_DIR.is_dir():
        print(f"ERROR: SoC directory not found: {SOC_DIR}", file=sys.stderr)
        return 1

    RAW_DIR.mkdir(parents=True, exist_ok=True)
    ASSETS_DIR.mkdir(parents=True, exist_ok=True)
    BUILD_ASSETS.mkdir(parents=True, exist_ok=True)

    back = ess.make_ru_back_table()
    # Prefer sound/texture archives first (db5, db7, db8), fall back to all others if missing
    primary = [SOC_DIR / n for n in ("gamedata.db5", "gamedata.db7", "gamedata.db8") if (SOC_DIR / n).is_file()]
    others = [p for p in sorted(SOC_DIR.glob("gamedata.db*")) if p not in primary]
    wanted_lower = {v.lower() for v in SOC_DDS.values()}

    print("[INDEX] Scanning chunk-1 tables for 17 SoC diffuse .dds textures...")
    entries = scan_dds_index(primary + others, back, wanted_lower)
    missing = [k for k, v in SOC_DDS.items() if v.lower() not in entries]
    if missing:
        print(f"ERROR: Missing DDS entries in gamedata.db*: {missing}", file=sys.stderr)
        return 2

    tex: dict[str, Image.Image] = {}
    src_db: dict[str, str] = {}
    for key, rel in SOC_DDS.items():
        ent = entries[rel.lower()]
        tex[key] = extract_dds_image(ent)
        src_db[key] = ent[0].name
    print(f"[EXTRACT] Decoded {len(tex)}/{len(SOC_DDS)} SoC .dds textures via seek() + Pillow DdsImagePlugin")

    props = load_legacy("gen_cordon_props_hd")

    built_images: dict[str, Image.Image] = {
        "ground_mud_leaves.t360":  fit(tex["zemlya"], (512, 512)),
        "asphalt_worn.t360":       fit(tex["asphalt"], (512, 512)),
        "trail_rocky.t360":        fit(tex["dirt"], (512, 512)),
        "brick_broken.t360":       fit(tex["brick"], (512, 512)),
        "concrete_rebar.t360":     fit(tex["rebar"], (512, 512)),
        "planks_black.t360":       fit(tex["planks"], (512, 512)),
        "metal_rust_04.t360":      fit(tex["rust04"], (512, 512)),
        "metal_rust_05.t360":      fit(tex["rust05"], (512, 512)),
        "house_village.t360":      build_house_atlas(tex),
        "crate_wood.t360":         build_crate_atlas(tex),
        "barrel_rust.t360":        build_barrel_atlas(tex),
        "concrete_fbs.t360":       build_fbs_atlas(tex),
        "truck_rust.t360":         build_truck_atlas(tex, props),
        "cordon_props_atlas.t360": build_props_atlas(tex, props),
        "pine_tree.t360":          build_pine_tree_atlas(tex),
    }

    jobs: list[tuple[str, Path, Path]] = []
    for t360_name, img in built_images.items():
        png = RAW_DIR / (Path(t360_name).stem + "_soc_512.png")
        t360 = ASSETS_DIR / t360_name
        img.save(png)
        jobs.append((t360_name, png, t360))

    print(f"[ENCODE] Converting {len(jobs)} textures to 512x512 DXT1 .t360 (10 mips, Big-Endian)...")
    with ThreadPoolExecutor(max_workers=6) as pool:
        list(pool.map(lambda j: convert_tex_job(j[1], j[2]), jobs))

    total_bytes = 0
    print()
    print(f"{'T360':<25} {'BYTES':>7} {'MEAN_RGB':<13} {'SYNC':<5} SOURCES (.dds / .db)")
    print("-" * 110)
    for t360_name, _png, t360 in jobs:
        verify_t360(t360)
        dst = BUILD_ASSETS / t360_name
        shutil.copy2(t360, dst)
        synced = (sha256_file(t360) == sha256_file(dst)) and (t360.stat().st_size == dst.stat().st_size)
        assert synced, f"Sync mismatch for {t360_name}"
        mean = ImageStat.Stat(built_images[t360_name]).mean
        mean_str = f"{mean[0]:.0f},{mean[1]:.0f},{mean[2]:.0f}"
        sz = t360.stat().st_size
        total_bytes += sz
        src_desc = ", ".join(f"{Path(SOC_DDS[k]).name} ({src_db[k]})" for k in T360_SOURCES[t360_name])
        print(f"{t360_name:<25} {sz:>7} {mean_str:<13} {'OK':<5} {src_desc}")

    print("-" * 110)
    print(f"Total: {len(jobs)} .t360 files, {total_bytes / (1024.0 * 1024.0):.2f} MB (512x512 DXT1, 10 mips, BE)")
    print(f"Assets: {ASSETS_DIR}")
    print(f"Synced: {BUILD_ASSETS}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
