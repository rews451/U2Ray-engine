#!/usr/bin/env python3
"""
Xbox 360 texture budget optimizer for StalkerRemake (Pillow-based).

Target platform budget (Xbox 360 — 512 MB unified RAM, 720p):
- Weapons & Characters: max 1024x1024
- Environment & Props:  max 512x512

Features:
- Scans /AssetsRaw recursively for new or modified textures.
- Categorizes each texture automatically by folder/file name:
    * Weapons / Characters -> 1024x1024 cap
    * Environment (default) -> 512x512 cap
- Resizes down with LANCZOS filtering (never upscales small textures).
- Optional --pot flag snaps dimensions down to nearest power of two for strict
  Xenos GPU tiling / mipmap chains.
- Strips unused alpha channels (RGBA -> RGB when alpha is 100% opaque) to save
  VRAM and allow DXT1 instead of DXT5 downstream.
- Writes optimized textures to /Build/Assets/Textures/ and reports estimated
  Xbox 360 VRAM footprint (raw vs DXT1/DXT5 with mipmaps).
"""

from __future__ import annotations

import argparse
import json
import math
import sys
import time
from pathlib import Path
from typing import Dict, Tuple

try:
    from PIL import Image, ImageOps
except ImportError:
    print("[ERROR] Pillow (PIL) is not installed.")
    print("        Install it with: pip install Pillow")
    sys.exit(1)

PROJECT_ROOT = Path(__file__).resolve().parent.parent
DEFAULT_RAW_DIR = PROJECT_ROOT / "AssetsRaw"
DEFAULT_OUT_DIR = PROJECT_ROOT / "Build" / "Assets" / "Textures"
CACHE_PATH = Path(__file__).resolve().parent / ".texture_cache.json"

SUPPORTED_EXTENSIONS = {".png", ".jpg", ".jpeg", ".tga", ".bmp", ".tif", ".tiff", ".webp"}

# Keywords identifying high-priority hero assets (1024x1024 budget)
HERO_KEYWORDS = {
    "weapon",
    "weapons",
    "wpn",
    "gun",
    "guns",
    "hands",
    "arms",
    "viewmodel",
    "character",
    "characters",
    "char",
    "chars",
    "actor",
    "actors",
    "npc",
    "player",
    "stalker",
    "stalkers",
    "mutant",
    "mutants",
    "enemy",
    "enemies",
    "face",
    "head",
}

HERO_MAX_DIM = 1024
ENV_MAX_DIM = 512
XBOX360_RAM_BYTES = 512 * 1024 * 1024


def format_bytes(num_bytes: float) -> str:
    units = ["B", "KB", "MB", "GB"]
    size = float(num_bytes)
    for unit in units:
        if size < 1024.0 or unit == units[-1]:
            return f"{size:.2f} {unit}" if unit != "B" else f"{int(size)} B"
        size /= 1024.0
    return f"{size:.2f} GB"


def floor_power_of_two(value: int) -> int:
    if value <= 1:
        return 1
    return 1 << int(math.floor(math.log2(value)))


def classify_texture(rel_path: Path) -> Tuple[str, int]:
    """Determine texture category and max dimension from relative path."""
    tokens = set()
    for part in rel_path.parts:
        stem = Path(part).stem.lower()
        for chunk in stem.replace("-", "_").split("_"):
            if chunk:
                tokens.add(chunk)
        tokens.add(stem)

    if tokens & HERO_KEYWORDS:
        return "weapon/character", HERO_MAX_DIM
    return "environment", ENV_MAX_DIM


def compute_target_size(width: int, height: int, max_dim: int, force_pot: bool) -> Tuple[int, int]:
    """Compute target (width, height) within max_dim without upscaling."""
    w, h = width, height
    if w > max_dim or h > max_dim:
        scale = min(max_dim / float(w), max_dim / float(h))
        w = max(1, int(round(w * scale)))
        h = max(1, int(round(h * scale)))

    if force_pot:
        w = min(max_dim, floor_power_of_two(w))
        h = min(max_dim, floor_power_of_two(h))

    return w, h


def has_meaningful_alpha(img: Image.Image) -> bool:
    """Return True if image has an alpha channel with any non-opaque pixel."""
    if img.mode in ("RGBA", "LA") or (img.mode == "P" and "transparency" in img.info):
        alpha = img.convert("RGBA").getchannel("A")
        min_alpha, _ = alpha.getextrema()
        return min_alpha < 255
    return False


def estimate_vram_dxt_with_mips(width: int, height: int, has_alpha: bool) -> int:
    """Estimate Xbox 360 DXT1 (0.5 B/px) or DXT5 (1.0 B/px) size including ~33% mip chain."""
    bytes_per_pixel = 1.0 if has_alpha else 0.5
    base = max(4, width) * max(4, height) * bytes_per_pixel
    return int(base * 4.0 / 3.0)


def load_cache(path: Path) -> Dict[str, Dict[str, object]]:
    if not path.is_file():
        return {}
    try:
        with path.open("r", encoding="utf-8") as f:
            data = json.load(f)
            return data if isinstance(data, dict) else {}
    except (OSError, ValueError):
        return {}


def save_cache(path: Path, cache: Dict[str, Dict[str, object]]) -> None:
    try:
        with path.open("w", encoding="utf-8") as f:
            json.dump(cache, f, indent=2, ensure_ascii=False)
    except OSError as exc:
        print(f"[WARN] Could not save texture cache: {exc}")


def resolve_output_rel_path(rel_path: Path, out_format: str) -> Path:
    """Strip leading 'Textures/' prefix if present and apply target extension."""
    parts = list(rel_path.parts)
    if parts and parts[0].lower() == "textures":
        parts = parts[1:]
    stripped = Path(*parts) if parts else rel_path
    if out_format == "keep":
        return stripped
    return stripped.with_suffix(f".{out_format}")


def optimize_texture(
    src_path: Path,
    dst_path: Path,
    max_dim: int,
    force_pot: bool,
    out_format: str,
    jpg_quality: int,
) -> Tuple[Tuple[int, int], Tuple[int, int], bool, int]:
    """Resize/compress a single texture and write it to dst_path."""
    dst_path.parent.mkdir(parents=True, exist_ok=True)

    with Image.open(src_path) as raw_img:
        img = ImageOps.exif_transpose(raw_img)
        orig_size = img.size
        target_size = compute_target_size(orig_size[0], orig_size[1], max_dim, force_pot)
        use_alpha = has_meaningful_alpha(img)

        img = img.convert("RGBA" if use_alpha else "RGB")
        if target_size != orig_size:
            img = img.resize(target_size, Image.Resampling.LANCZOS)

        ext = dst_path.suffix.lower()
        if out_format == "png" or ext == ".png":
            img.save(dst_path, format="PNG", optimize=True, compress_level=9)
        elif out_format in ("jpg", "jpeg") or ext in (".jpg", ".jpeg"):
            if img.mode != "RGB":
                img = img.convert("RGB")
                use_alpha = False
            img.save(dst_path, format="JPEG", quality=jpg_quality, optimize=True)
        elif out_format == "tga" or ext == ".tga":
            img.save(dst_path, format="TGA", compression="tga_rle")
        else:
            # Default fallback: optimized PNG
            dst_path = dst_path.with_suffix(".png")
            img.save(dst_path, format="PNG", optimize=True, compress_level=9)

    vram_est = estimate_vram_dxt_with_mips(target_size[0], target_size[1], use_alpha)
    return orig_size, target_size, use_alpha, vram_est


def parse_args() -> argparse.Namespace:
    parser = argparse.ArgumentParser(
        description="Optimize textures from /AssetsRaw for Xbox 360 memory budget."
    )
    parser.add_argument("--raw-dir", type=Path, default=DEFAULT_RAW_DIR, help=f"Raw assets dir (default: {DEFAULT_RAW_DIR})")
    parser.add_argument("--out-dir", type=Path, default=DEFAULT_OUT_DIR, help=f"Output dir (default: {DEFAULT_OUT_DIR})")
    parser.add_argument("--hero-max", type=int, default=HERO_MAX_DIM, help=f"Max size for weapons/characters (default: {HERO_MAX_DIM})")
    parser.add_argument("--env-max", type=int, default=ENV_MAX_DIM, help=f"Max size for environment (default: {ENV_MAX_DIM})")
    parser.add_argument("--pot", action="store_true", help="Snap output dimensions down to nearest power of two")
    parser.add_argument(
        "--format",
        choices=("png", "tga", "jpg", "keep"),
        default="png",
        help="Output texture format (default: png)",
    )
    parser.add_argument("--jpg-quality", type=int, default=85, help="JPEG quality if saving as jpg (default: 85)")
    parser.add_argument("--force", action="store_true", help="Re-process all textures even if already up to date")
    return parser.parse_args()


def main() -> int:
    args = parse_args()
    started = time.perf_counter()

    if not args.raw_dir.is_dir():
        print(f"[ERROR] Raw assets directory not found: {args.raw_dir}")
        return 1

    sources = sorted(
        p
        for p in args.raw_dir.rglob("*")
        if p.is_file() and p.suffix.lower() in SUPPORTED_EXTENSIONS
    )

    if not sources:
        print(f"[INFO] No textures found in '{args.raw_dir}'.")
        print("       Drop source textures into:")
        print(f"         - {args.raw_dir / 'Textures' / 'Weapons'}     (max {args.hero_max}x{args.hero_max})")
        print(f"         - {args.raw_dir / 'Textures' / 'Characters'}  (max {args.hero_max}x{args.hero_max})")
        print(f"         - {args.raw_dir / 'Textures' / 'Environment'} (max {args.env_max}x{args.env_max})")
        return 0

    cache = load_cache(CACHE_PATH)
    processed = 0
    skipped = 0
    total_src_bytes = 0
    total_dst_bytes = 0
    total_vram_est = 0

    for src_path in sources:
        rel_path = src_path.relative_to(args.raw_dir)
        category, default_cap = classify_texture(rel_path)
        max_dim = args.hero_max if category == "weapon/character" else args.env_max
        dst_rel = resolve_output_rel_path(rel_path, args.format)
        dst_path = args.out_dir / dst_rel

        stat = src_path.stat()
        cache_key = rel_path.as_posix()
        entry = cache.get(cache_key)
        config_sig = f"{max_dim}:{args.pot}:{args.format}:{args.jpg_quality}"

        if (
            not args.force
            and dst_path.is_file()
            and isinstance(entry, dict)
            and entry.get("mtime") == stat.st_mtime
            and entry.get("size") == stat.st_size
            and entry.get("config") == config_sig
        ):
            skipped += 1
            total_src_bytes += stat.st_size
            total_dst_bytes += dst_path.stat().st_size
            total_vram_est += int(entry.get("vram_est", 0))
            continue

        orig_size, new_size, use_alpha, vram_est = optimize_texture(
            src_path=src_path,
            dst_path=dst_path,
            max_dim=max_dim,
            force_pot=args.pot,
            out_format=args.format,
            jpg_quality=args.jpg_quality,
        )

        dst_size = dst_path.stat().st_size
        total_src_bytes += stat.st_size
        total_dst_bytes += dst_size
        total_vram_est += vram_est
        processed += 1

        fmt_tag = "DXT5-est" if use_alpha else "DXT1-est"
        print(
            f"  [OK] {rel_path.as_posix():<38} ({category:<16}) "
            f"{orig_size[0]}x{orig_size[1]} -> {new_size[0]}x{new_size[1]} | "
            f"{format_bytes(stat.st_size)} -> {format_bytes(dst_size)} | {fmt_tag}: {format_bytes(vram_est)}"
        )

        cache[cache_key] = {
            "mtime": stat.st_mtime,
            "size": stat.st_size,
            "config": config_sig,
            "vram_est": vram_est,
        }

    save_cache(CACHE_PATH, cache)
    elapsed = time.perf_counter() - started
    ram_pct = (total_vram_est / XBOX360_RAM_BYTES) * 100.0

    print("\n" + "=" * 72)
    print(f"[DONE] Texture optimization completed in {elapsed:.2f}s")
    print(f"       Processed: {processed} | Skipped (up to date): {skipped}")
    print(f"       Disk size: {format_bytes(total_src_bytes)} -> {format_bytes(total_dst_bytes)}")
    print(
        f"       Est. Xbox 360 VRAM (DXT + mipmaps): {format_bytes(total_vram_est)} "
        f"({ram_pct:.2f}% of 512 MB unified RAM)"
    )
    print("=" * 72)
    return 0


if __name__ == "__main__":
    sys.exit(main())
