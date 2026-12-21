#!/usr/bin/env python3
"""
convert_tex.py — PNG/BMP/TGA -> Xbox 360 .t360 (Big-Endian PowerPC + full mip chain).

Matches Tex360Header in Stalker360_Native/Engine/LevelTypes.h:
  magic     (uint32 BE) = 0x54333630 ('T360')
  version   (uint32 BE) = 1
  width     (uint16 BE)
  height    (uint16 BE)
  mipLevels (uint8)
  format    (uint8)     : 0 = A8R8G8B8 (8in32), 1 = DXT1 (8in16), 2 = DXT5 (8in16)
  flags     (uint16 BE) = 0
  dataSize  (uint32 BE) : Total payload bytes across mip levels 0..mipLevels-1
"""

from __future__ import annotations

import argparse
import math
import struct
import sys
from pathlib import Path
from PIL import Image

TEX360_MAGIC = 0x54333630
TEX360_VERSION = 1

FMT_ARGB8888 = 0
FMT_DXT1 = 1
FMT_DXT5 = 2


def nearest_pow2_capped(val: int, max_size: int) -> int:
    capped = min(max(val, 4), max_size)
    p = 1
    while (p << 1) <= capped:
        p <<= 1
    return p


def swap_16bit_words(data: bytes) -> bytes:
    """Xbox 360 DXTn GPUENDIAN_8IN16 byte swap per 16-bit word."""
    out = bytearray(len(data))
    out[0::2] = data[1::2]
    out[1::2] = data[0::2]
    return bytes(out)


def verify_t360_colors(src_resized_rgba: Image.Image, t360_path: Path) -> tuple[tuple[float, float, float], tuple[float, float, float]]:
    """Decode mip 0 of .t360 simulating Xbox 360 Xenos endianness and verify mean RGB vs source PNG."""
    raw_px = list(src_resized_rgba.getdata())
    src_avg = (
        sum(p[0] for p in raw_px) / len(raw_px),
        sum(p[1] for p in raw_px) / len(raw_px),
        sum(p[2] for p in raw_px) / len(raw_px),
    )

    blob = t360_path.read_bytes()
    magic, ver, w, h, mips, fmt_id, flags, dsize = struct.unpack(">IIHHBBHI", blob[:20])
    if magic != TEX360_MAGIC or ver != TEX360_VERSION:
        raise ValueError(f"Header verification failed in {t360_path}")
    payload = blob[20:]

    if fmt_id == FMT_ARGB8888:
        lvl_bytes = w * h * 4
        rs = gs = bs = 0
        for off in range(0, lvl_bytes, 4):
            rs += payload[off + 1]
            gs += payload[off + 2]
            bs += payload[off + 3]
        dec_avg = (rs / (w * h), gs / (w * h), bs / (w * h))
    else:
        bx = max(1, (w + 3) // 4)
        by = max(1, (h + 3) // 4)
        blk_bytes = 8 if fmt_id == FMT_DXT1 else 16
        lvl0 = swap_16bit_words(payload[: bx * by * blk_bytes])
        rs = gs = bs = cnt = 0
        col_off = 8 if fmt_id == FMT_DXT5 else 0
        for off in range(0, len(lvl0), blk_bytes):
            c0, c1, idxs = struct.unpack_from("<HHI", lvl0, off + col_off)
            p0, p1 = decode_565(c0), decode_565(c1)
            pal = (
                p0,
                p1,
                ((2 * p0[0] + p1[0]) // 3, (2 * p0[1] + p1[1]) // 3, (2 * p0[2] + p1[2]) // 3),
                ((p0[0] + 2 * p1[0]) // 3, (p0[1] + 2 * p1[1]) // 3, (p0[2] + 2 * p1[2]) // 3),
            )
            for i in range(16):
                c = pal[(idxs >> (i * 2)) & 3]
                rs += c[0]
                gs += c[1]
                bs += c[2]
                cnt += 1
        dec_avg = (rs / cnt, gs / cnt, bs / cnt)

    max_diff = max(abs(src_avg[i] - dec_avg[i]) for i in range(3))
    if max_diff > 6.0:
        raise ValueError(f"Channel drift too high in {t360_path.name}: src={src_avg}, dec={dec_avg}")
    return src_avg, dec_avg


def rgb_to_565(r: int, g: int, b: int) -> int:
    return ((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3)


def decode_565(c: int) -> tuple[int, int, int]:
    r5 = (c >> 11) & 0x1F
    g6 = (c >> 5) & 0x3F
    b5 = c & 0x1F
    return ((r5 << 3) | (r5 >> 2), (g6 << 2) | (g6 >> 4), (b5 << 3) | (b5 >> 2))


def compress_dxt1_block(pixels: list[tuple[int, int, int, int]]) -> bytes:
    """Fast deterministic 4x4 opaque DXT1 block encoder (LE 8 bytes)."""
    min_r = min(p[0] for p in pixels)
    min_g = min(p[1] for p in pixels)
    min_b = min(p[2] for p in pixels)
    max_r = max(p[0] for p in pixels)
    max_g = max(p[1] for p in pixels)
    max_b = max(p[2] for p in pixels)

    # 1/16 bounding box inset improves gradient accuracy
    ins_r = (max_r - min_r) >> 4
    ins_g = (max_g - min_g) >> 4
    ins_b = (max_b - min_b) >> 4
    max_r = max(0, max_r - ins_r)
    max_g = max(0, max_g - ins_g)
    max_b = max(0, max_b - ins_b)
    min_r = min(255, min_r + ins_r)
    min_g = min(255, min_g + ins_g)
    min_b = min(255, min_b + ins_b)

    c0 = rgb_to_565(max_r, max_g, max_b)
    c1 = rgb_to_565(min_r, min_g, min_b)
    if c0 < c1:
        c0, c1 = c1, c0

    r0, g0, b0 = decode_565(c0)
    r1, g1, b1 = decode_565(c1)

    if c0 == c1:
        return struct.pack("<HHI", c0, c1, 0)

    pal = (
        (r0, g0, b0),
        (r1, g1, b1),
        ((2 * r0 + r1) // 3, (2 * g0 + g1) // 3, (2 * b0 + b1) // 3),
        ((r0 + 2 * r1) // 3, (g0 + 2 * g1) // 3, (b0 + 2 * b1) // 3),
    )

    indices = 0
    for i, (pr, pg, pb, _) in enumerate(pixels):
        best_idx = 0
        best_err = 0x7FFFFFFF
        for pi, (qr, qg, qb) in enumerate(pal):
            dr = pr - qr
            dg = pg - qg
            db = pb - qb
            err = dr * dr * 3 + dg * dg * 6 + db * db * 2
            if err < best_err:
                best_err = err
                best_idx = pi
        indices |= (best_idx << (i * 2))

    return struct.pack("<HHI", c0, c1, indices)


def compress_dxt5_alpha_block(alphas: list[int]) -> bytes:
    """Fast 8-byte LE DXT5 alpha block."""
    a0 = max(alphas)
    a1 = min(alphas)
    if a0 == a1:
        return struct.pack("<BB6s", a0, a1, b"\x00" * 6)

    pal = [
        a0,
        a1,
        (6 * a0 + 1 * a1) // 7,
        (5 * a0 + 2 * a1) // 7,
        (4 * a0 + 3 * a1) // 7,
        (3 * a0 + 4 * a1) // 7,
        (2 * a0 + 5 * a1) // 7,
        (1 * a0 + 6 * a1) // 7,
    ]
    bits = 0
    for i, a in enumerate(alphas):
        best_idx = 0
        best_err = 999
        for pi, qa in enumerate(pal):
            err = abs(a - qa)
            if err < best_err:
                best_err = err
                best_idx = pi
        bits |= (best_idx << (i * 3))
    return struct.pack("<BB", a0, a1) + bits.to_bytes(6, "little")


def encode_mip_level(img: Image.Image, fmt_id: int) -> bytes:
    w, h = img.size
    rgba = list(img.getdata())

    if fmt_id == FMT_ARGB8888:
        out = bytearray(w * h * 4)
        idx = 0
        for r, g, b, a in rgba:
            out[idx + 0] = a
            out[idx + 1] = r
            out[idx + 2] = g
            out[idx + 3] = b
            idx += 4
        return bytes(out)

    blocks_x = max(1, (w + 3) // 4)
    blocks_y = max(1, (h + 3) // 4)
    out = bytearray()
    for by in range(blocks_y):
        for bx in range(blocks_x):
            block_px: list[tuple[int, int, int, int]] = []
            for py in range(4):
                sy = min(h - 1, by * 4 + py)
                row_off = sy * w
                for px in range(4):
                    sx = min(w - 1, bx * 4 + px)
                    block_px.append(rgba[row_off + sx])
            if fmt_id == FMT_DXT5:
                ablock = compress_dxt5_alpha_block([p[3] for p in block_px])
                cblock = compress_dxt1_block(block_px)
                out.extend(swap_16bit_words(ablock + cblock))
            else:
                cblock = compress_dxt1_block(block_px)
                out.extend(swap_16bit_words(cblock))
    return bytes(out)


def convert_image_to_t360(
    img_path: Path,
    out_path: Path,
    fmt_name: str = "dxt1",
    max_size: int = 256,
) -> tuple[int, int, int, int]:
    fmt_key = fmt_name.lower()
    if fmt_key == "argb8888":
        fmt_id = FMT_ARGB8888
    elif fmt_key == "dxt5":
        fmt_id = FMT_DXT5
    else:
        fmt_id = FMT_DXT1

    with Image.open(img_path) as src:
        img = src.convert("RGBA")
        w = nearest_pow2_capped(img.width, max_size)
        h = nearest_pow2_capped(img.height, max_size)
        if img.size != (w, h):
            img = img.resize((w, h), Image.Resampling.LANCZOS)

        mip_levels = int(math.log2(max(w, h))) + 1
        payload = bytearray()

        cur = img
        for _ in range(mip_levels):
            payload.extend(encode_mip_level(cur, fmt_id))
            nw = max(1, cur.width // 2)
            nh = max(1, cur.height // 2)
            if cur.width == 1 and cur.height == 1:
                break
            cur = cur.resize((nw, nh), Image.Resampling.BOX)

    out_path.parent.mkdir(parents=True, exist_ok=True)
    header = struct.pack(
        ">IIHHBBHI",
        TEX360_MAGIC,
        TEX360_VERSION,
        w,
        h,
        mip_levels,
        fmt_id,
        0,
        len(payload),
    )
    with out_path.open("wb") as f:
        f.write(header)
        f.write(payload)

    src_avg, dec_avg = verify_t360_colors(img, out_path)
    print(
        f"[T360 VERIFY] {out_path.name}: PNG RGB=({src_avg[0]:.1f},{src_avg[1]:.1f},{src_avg[2]:.1f}) "
        f"vs Xenos RGB=({dec_avg[0]:.1f},{dec_avg[1]:.1f},{dec_avg[2]:.1f})"
    )

    return w, h, mip_levels, out_path.stat().st_size


def main() -> int:
    parser = argparse.ArgumentParser(description="Convert image to Big-Endian Xbox 360 .t360 with full mips")
    parser.add_argument("input_image", type=Path, help="Input image (.png/.bmp/.tga)")
    parser.add_argument("output_t360", type=Path, help="Output .t360 path")
    parser.add_argument("--format", default="dxt1", choices=["dxt1", "dxt5", "argb8888"], help="Output pixel format (default: dxt1)")
    parser.add_argument("--max-size", type=int, default=256, help="Max dimension capped to power of 2 (default: 256)")
    args = parser.parse_args()

    w, h, mips, nbytes = convert_image_to_t360(
        args.input_image,
        args.output_t360,
        fmt_name=args.format,
        max_size=args.max_size,
    )
    print(f"[T360] {args.input_image.name} -> {args.output_t360} | {w}x{h} mips={mips} fmt={args.format.upper()} size={nbytes} B")
    return 0


if __name__ == "__main__":
    sys.exit(main())
