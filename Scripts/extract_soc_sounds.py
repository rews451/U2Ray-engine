#!/usr/bin/env python3
"""
extract_soc_sounds.py — Extract authentic S.T.A.L.K.E.R.: Shadow of Chernobyl
.ogg sounds directly from gamedata.db* archives WITHOUT loading entire archives
into RAM (reads only chunk 1 index table and seeks straight to target offsets),
then converts them to 16-bit PCM .wav (22050 Hz, Mono) in:
  - Stalker360_Native/Data/Sounds/
  - Build/Data/Sounds/

Decoder priority:
  1. ffmpeg on PATH (or imageio_ffmpeg if installed)
  2. Blender 5.2 background Python `aud` (backed by built-in avcodec/avformat)

Does NOT touch any C++ files, shaders, .vcxproj, or Xbox 360 deploy.
"""

from __future__ import annotations

import array
import glob
import os
import shutil
import struct
import subprocess
import sys
import tempfile
import wave
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
SOC_DIR = Path(r"C:\Games\S.T.A.L.K.E.R. Shadow of Chernobyl")
OUT_DATA = ROOT / "Stalker360_Native" / "Data" / "Sounds"
OUT_BUILD = ROOT / "Build" / "Data" / "Sounds"
SAMPLE_RATE = 22050

# Target outputs: (wav_name, candidate substrings in priority order, max_sec, fade_sec)
TARGETS = [
    (
        "ambient_cordon.wav",
        [
            r"sounds\ambient\wind_2.ogg",
            r"sounds\ambient\wind_1.ogg",
            r"sounds\nature\new_wind2b.ogg",
            r"sounds\nature\new_wind",
            r"sounds\nature\wind",
            r"sounds\ambient\wind",
        ],
        22.0,
        1.5,
    ),
    (
        "campfire.wav",
        [
            r"sounds\ambient\fire2.ogg",
            r"sounds\ambient\fire1.ogg",
            r"sounds\ambient\campfire",
            r"sounds\ambient\fire",
        ],
        8.0,
        0.8,
    ),
    (
        "ak74_shoot.wav",
        [
            r"sounds\weapons\n_ak74_shot.ogg",
            r"sounds\weapons\ak74_shoot.ogg",
            r"sounds\weapons\ak74_shot",
            r"sounds\weapons\ak74_shoot",
        ],
        0.0,
        0.0,
    ),
    (
        "bm16_shoot.wav",
        [
            r"sounds\weapons\n_toz34_shot.ogg",
            r"sounds\weapons\bm16_shoot.ogg",
            r"sounds\weapons\n_bm16_shot.ogg",
            r"sounds\weapons\bm16_shot",
            r"sounds\weapons\toz34_shoot",
            r"sounds\weapons\shotgun_shoot",
        ],
        0.0,
        0.0,
    ),
    (
        "reload.wav",
        [
            r"sounds\weapons\ak74_reload.ogg",
            r"sounds\weapons\ak74_reload",
            r"sounds\weapons\ak47_reload",
        ],
        0.0,
        0.0,
    ),
    (
        "empty.wav",
        [
            r"sounds\weapons\gen_empty.ogg",
            r"sounds\weapons\ak74_empty.ogg",
            r"sounds\weapons\generic_empty",
            r"sounds\weapons\empty",
        ],
        0.0,
        0.0,
    ),
    (
        "step_1.wav",
        [
            r"sounds\material\actor\step\n_earth_1.ogg",
            r"sounds\material\actor\step\n_asphalt_1.ogg",
            r"sounds\material\actor\step\gravel1.ogg",
            r"sounds\material\actor\step\earth",
        ],
        0.0,
        0.0,
    ),
    (
        "step_2.wav",
        [
            r"sounds\material\actor\step\n_earth_2.ogg",
            r"sounds\material\actor\step\n_asphalt_2.ogg",
            r"sounds\material\actor\step\gravel2.ogg",
            r"sounds\material\actor\step\asphalt",
        ],
        0.0,
        0.0,
    ),
    (
        "anom_blast.wav",
        [
            r"sounds\anomaly\gravi_blowout1.ogg",
            r"sounds\anomaly\gravi_blowout",
            r"sounds\anomaly\anomaly_gravy_blast1.ogg",
            r"sounds\anomaly\anomaly_gravy_blast",
            r"sounds\monsters\burer\burer_gravi_wave_0.ogg",
        ],
        2.5,
        0.0,
    ),
    (
        "anom_electro.wav",
        [
            r"sounds\anomaly\electra_blast1.ogg",
            r"sounds\anomaly\electra_blast",
            r"sounds\anomaly\bfuzz_blowout.ogg",
            r"sounds\anomaly\electra_hit",
        ],
        2.5,
        0.0,
    ),
    (
        "detector_beep.wav",
        [
            r"sounds\detectors\da-2_beep1.ogg",
            r"sounds\detectors\da-2_beep",
            r"sounds\detectors\geiger_1.ogg",
        ],
        0.0,
        0.0,
    ),
    (
        "bolt_hit.wav",
        [
            r"sounds\material\small-metal\collide\metal_small_1.ogg",
            r"sounds\material\bullet\collide\metall01gr.ogg",
            r"sounds\material\bullet\collide\metall",
        ],
        0.0,
        0.0,
    ),
    (
        "pickup.wav",
        [
            r"sounds\interface\inv_slot.ogg",
            r"sounds\device\pda\pda_tip.ogg",
        ],
        0.0,
        0.0,
    ),
    (
        "hit_flesh.wav",
        [
            r"sounds\actor\bullet_hit_1.ogg",
            r"sounds\material\bullet\collide\flesh",
            r"sounds\actor\hurt1.ogg",
        ],
        0.0,
        0.0,
    ),
]


# ---------------------------------------------------------------------------
# X-Ray RU trivial_encryptor + Haruhiko Okumura LZHUF (MAX_FREQ = 0x4000)
# ---------------------------------------------------------------------------
class XrRand:
    def __init__(self, seed: int):
        self.s = seed & 0xFFFFFFFF

    def random(self, rng: int) -> int:
        self.s = (self.s * 0x08088405 + 1) & 0xFFFFFFFF
        return (self.s * rng) >> 32


def make_ru_back_table() -> list[int]:
    r = XrRand(20091958)
    alpha = list(range(256))
    for _ in range(2048):
        a = r.random(256)
        b = r.random(256)
        while a == b:
            b = r.random(256)
        alpha[a], alpha[b] = alpha[b], alpha[a]
    back = [0] * 256
    for i, v in enumerate(alpha):
        back[v] = i
    return back


def decrypt_ru(data: bytes, back: list[int]) -> bytes:
    r = XrRand(20031955)
    return bytes(back[b ^ r.random(256)] for b in data)


_D_CODE = (
    [0x00] * 32 + [0x01] * 16 + [0x02] * 16 + [0x03] * 16 +
    [0x04] * 8 + [0x05] * 8 + [0x06] * 8 + [0x07] * 8 +
    [0x08] * 8 + [0x09] * 8 + [0x0A] * 8 + [0x0B] * 8 +
    [0x0C] * 4 + [0x0D] * 4 + [0x0E] * 4 + [0x0F] * 4 +
    [0x10] * 4 + [0x11] * 4 + [0x12] * 4 + [0x13] * 4 +
    [0x14] * 4 + [0x15] * 4 + [0x16] * 4 + [0x17] * 4 +
    [0x18] * 2 + [0x19] * 2 + [0x1A] * 2 + [0x1B] * 2 +
    [0x1C] * 2 + [0x1D] * 2 + [0x1E] * 2 + [0x1F] * 2 +
    [0x20] * 2 + [0x21] * 2 + [0x22] * 2 + [0x23] * 2 +
    [0x24] * 2 + [0x25] * 2 + [0x26] * 2 + [0x27] * 2 +
    [0x28] * 2 + [0x29] * 2 + [0x2A] * 2 + [0x2B] * 2 +
    [0x2C] * 2 + [0x2D] * 2 + [0x2E] * 2 + [0x2F] * 2 +
    list(range(0x30, 0x40))
)
_D_LEN = [3] * 32 + [4] * 48 + [5] * 64 + [6] * 48 + [7] * 48 + [8] * 16


def lzhuf_decompress(src: bytes, textsize: int) -> bytes:
    N = 4096
    F = 60
    THRESHOLD = 2
    N_CHAR = 256 - THRESHOLD + F
    T = N_CHAR * 2 - 1
    R = T - 1
    MAX_FREQ = 0x4000

    freq = [0] * (T + 1)
    prnt = [0] * (T + N_CHAR)
    son = [0] * T
    for i in range(N_CHAR):
        freq[i] = 1
        son[i] = i + T
        prnt[i + T] = i
    i = 0
    j = N_CHAR
    while j <= R:
        freq[j] = freq[i] + freq[i + 1]
        son[j] = i
        prnt[i] = prnt[i + 1] = j
        i += 2
        j += 1
    freq[T] = 0xFFFF
    prnt[R] = 0

    ip = 0
    getbuf = 0
    getlen = 0
    srclen = len(src)

    def getbit() -> int:
        nonlocal ip, getbuf, getlen
        while getlen <= 8:
            b = src[ip] if ip < srclen else 0
            ip += 1
            getbuf |= (b << (8 - getlen)) & 0xFFFF
            getlen += 8
        res = (getbuf >> 15) & 1
        getbuf = (getbuf << 1) & 0xFFFF
        getlen -= 1
        return res

    def getbyte() -> int:
        nonlocal ip, getbuf, getlen
        while getlen <= 8:
            b = src[ip] if ip < srclen else 0
            ip += 1
            getbuf |= (b << (8 - getlen)) & 0xFFFF
            getlen += 8
        res = (getbuf >> 8) & 0xFF
        getbuf = (getbuf << 8) & 0xFFFF
        getlen -= 8
        return res

    def reconst() -> None:
        jj = 0
        for ii in range(T):
            if son[ii] >= T:
                freq[jj] = (freq[ii] + 1) >> 1
                son[jj] = son[ii]
                jj += 1
        ii = 0
        jj = N_CHAR
        while jj < T:
            k = ii + 1
            f = freq[jj] = freq[ii] + freq[k]
            k = jj - 1
            while k >= 0 and f < freq[k]:
                k -= 1
            k += 1
            l = jj - k
            freq[k + 1 : k + 1 + l] = freq[k : k + l]
            freq[k] = f
            son[k + 1 : k + 1 + l] = son[k : k + l]
            son[k] = ii
            ii += 2
            jj += 1
        for ii in range(T):
            k = son[ii]
            if k >= T:
                prnt[k] = ii
            else:
                prnt[k] = prnt[k + 1] = ii

    def update(c: int) -> None:
        if freq[R] == MAX_FREQ:
            reconst()
        c = prnt[c + T]
        while True:
            freq[c] += 1
            k = freq[c]
            l = c + 1
            if k > freq[l]:
                while k > freq[l + 1]:
                    l += 1
                freq[c] = freq[l]
                freq[l] = k
                ii = son[c]
                prnt[ii] = l
                if ii < T:
                    prnt[ii + 1] = l
                jj = son[l]
                son[l] = ii
                prnt[jj] = c
                if jj < T:
                    prnt[jj + 1] = c
                son[c] = jj
                c = l
            c = prnt[c]
            if c == 0:
                break

    text_buf = bytearray([0x20] * (N + F - 1))
    r = N - F
    out = bytearray()
    while len(out) < textsize:
        c = son[R]
        while c < T:
            c = son[c + getbit()]
        c -= T
        update(c)
        if c < 256:
            out.append(c)
            text_buf[r] = c
            r = (r + 1) & (N - 1)
        else:
            ii = getbyte()
            c2 = _D_CODE[ii] << 6
            jj = _D_LEN[ii] - 2
            while jj > 0:
                jj -= 1
                ii = ((ii << 1) | getbit()) & 0xFF
            pos = (r - (c2 | (ii & 0x3F)) - 1) & (N - 1)
            ln = c - 255 + THRESHOLD
            for k in range(ln):
                ch = text_buf[(pos + k) & (N - 1)]
                out.append(ch)
                text_buf[r] = ch
                r = (r + 1) & (N - 1)
                if len(out) >= textsize:
                    break
    return bytes(out)


def scan_db_index(db_path: Path, back: list[int]) -> list[tuple[Path, str, int, int, int]]:
    """Read ONLY chunk 1 index table from a .db archive without loading chunk 0."""
    entries: list[tuple[Path, str, int, int, int]] = []
    with open(db_path, "rb") as f:
        hdr0 = f.read(8)
        if len(hdr0) < 8:
            return entries
        _cid0, csz0 = struct.unpack("<II", hdr0)
        f.seek(8 + csz0)
        hdr1 = f.read(8)
        if len(hdr1) < 8:
            return entries
        _cid1, csz1 = struct.unpack("<II", hdr1)
        raw_tbl = f.read(csz1)
    if len(raw_tbl) < 4:
        return entries
    dec = decrypt_ru(raw_tbl, back)
    ulen = struct.unpack("<I", dec[:4])[0]
    if ulen == 0 or ulen > 20_000_000:
        return entries
    tbl = lzhuf_decompress(dec[4:], ulen)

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
        name = ent[12:-4].decode("cp1251", errors="replace")
        if name.lower().endswith(".ogg") and comp_sz > 0 and ptr > 0:
            entries.append((db_path, name, ptr, comp_sz, real_sz))
    return entries


def extract_ogg_entry(entry: tuple[Path, str, int, int, int], dst_path: Path) -> None:
    """Seek directly to entry offset in .db and read only comp_sz bytes."""
    db_path, name, ptr, comp_sz, real_sz = entry
    with open(db_path, "rb") as f:
        f.seek(ptr)
        data = f.read(comp_sz)
        if data[:4] != b"OggS":
            # Safety fallback if offset is relative to chunk 0 payload
            f.seek(ptr + 8)
            alt = f.read(comp_sz)
            if alt[:4] == b"OggS":
                data = alt
    if data[:4] != b"OggS":
        raise RuntimeError(f"Offset mismatch for {name} in {db_path.name} (got {data[:4]!r})")
    if comp_sz != real_sz:
        data = lzhuf_decompress(data, real_sz)
    dst_path.write_bytes(data)


def find_ffmpeg() -> str | None:
    exe = shutil.which("ffmpeg")
    if exe:
        return exe
    try:
        import imageio_ffmpeg  # type: ignore

        return imageio_ffmpeg.get_ffmpeg_exe()
    except Exception:
        return None


def find_blender() -> str | None:
    exe = shutil.which("blender")
    if exe:
        return exe
    candidates = sorted(glob.glob(r"C:\Program Files\Blender Foundation\Blender*\blender.exe"), reverse=True)
    return candidates[0] if candidates else None


def convert_batch_ffmpeg(ffmpeg_exe: str, pairs: list[tuple[Path, Path]]) -> None:
    for src_ogg, dst_wav in pairs:
        cmd = [
            ffmpeg_exe,
            "-y",
            "-loglevel",
            "error",
            "-i",
            str(src_ogg),
            "-ac",
            "1",
            "-ar",
            str(SAMPLE_RATE),
            "-sample_fmt",
            "s16",
            "-c:a",
            "pcm_s16le",
            str(dst_wav),
        ]
        subprocess.run(cmd, check=True)


def convert_batch_blender(blender_exe: str, pairs: list[tuple[Path, Path]]) -> None:
    job_lines = []
    for src_ogg, dst_wav in pairs:
        job_lines.append(f"({str(src_ogg)!r}, {str(dst_wav)!r})")
    py_script = (
        "import aud\n"
        f"SR = {SAMPLE_RATE}\n"
        f"JOBS = [{', '.join(job_lines)}]\n"
        "for src, dst in JOBS:\n"
        "    s = aud.Sound(src).rechannel(aud.CHANNELS_MONO).resample(SR, False)\n"
        "    s.write(dst, rate=SR, channels=aud.CHANNELS_MONO, format=aud.FORMAT_S16, "
        "container=aud.CONTAINER_WAV, codec=aud.CODEC_PCM, bitrate=0, buffersize=4096)\n"
        "    print('CONVERTED:', dst)\n"
    )
    with tempfile.NamedTemporaryFile("w", suffix=".py", delete=False, encoding="utf-8") as tf:
        tf.write(py_script)
        script_path = Path(tf.name)
    try:
        res = subprocess.run(
            [blender_exe, "--background", "--python", str(script_path)],
            capture_output=True,
            text=True,
            check=False,
        )
        if res.returncode != 0:
            raise RuntimeError(f"Blender conversion failed ({res.returncode}):\n{res.stdout}\n{res.stderr}")
    finally:
        script_path.unlink(missing_ok=True)


def trim_and_crossfade_wav(wav_path: Path, max_sec: float, fade_sec: float) -> float:
    """Trim WAV to max_sec and apply seamless linear loop crossfade if fade_sec > 0."""
    with wave.open(str(wav_path), "rb") as wf:
        ch = wf.getnchannels()
        sw = wf.getsampwidth()
        sr = wf.getframerate()
        raw = wf.readframes(wf.getnframes())
    if ch != 1 or sw != 2 or sr != SAMPLE_RATE:
        raise RuntimeError(f"Unexpected WAV format in {wav_path.name}: ch={ch} sw={sw} sr={sr}")

    samples = array.array("h")
    samples.frombytes(raw)
    if sys.byteorder != "little":
        samples.byteswap()

    changed = False
    if max_sec > 0.0:
        max_n = int(round(max_sec * sr))
        if len(samples) > max_n:
            samples = samples[:max_n]
            changed = True

    if fade_sec > 0.0:
        fade_n = int(round(fade_sec * sr))
        if len(samples) > fade_n * 2 and fade_n > 1:
            # Blend last fade_n samples over the first fade_n samples for a click-free loop
            head = array.array("h", [0] * (len(samples) - fade_n))
            for i in range(fade_n):
                t = i / float(fade_n)
                tail_s = samples[len(samples) - fade_n + i]
                head_s = samples[i]
                v = int(round(tail_s * (1.0 - t) + head_s * t))
                if v > 32767:
                    v = 32767
                elif v < -32768:
                    v = -32768
                head[i] = v
            head[fade_n:] = samples[fade_n : len(samples) - fade_n]
            samples = head
            changed = True

    if changed:
        out_samples = array.array("h", samples)
        if sys.byteorder != "little":
            out_samples.byteswap()
        with wave.open(str(wav_path), "wb") as wf:
            wf.setnchannels(1)
            wf.setsampwidth(2)
            wf.setframerate(sr)
            wf.writeframes(out_samples.tobytes())

    return len(samples) / float(sr)


def match_entry(
    all_entries: list[tuple[Path, str, int, int, int]],
    patterns: list[str],
    used_names: set[str],
) -> tuple[Path, str, int, int, int] | None:
    for pat in patterns:
        pl = pat.lower()
        # Exact suffix match first
        for e in all_entries:
            nl = e[1].lower()
            if nl == pl and nl not in used_names:
                return e
        # Substring match next (skip voice/dialog lines unless explicitly requested)
        for e in all_entries:
            nl = e[1].lower()
            if pl in nl and nl not in used_names:
                if "characters_voice" in nl and "characters_voice" not in pl:
                    continue
                return e
    return None


def main() -> int:
    if not SOC_DIR.is_dir():
        print(f"ERROR: Shadow of Chernobyl folder not found: {SOC_DIR}", file=sys.stderr)
        return 1

    ffmpeg_exe = find_ffmpeg()
    blender_exe = None if ffmpeg_exe else find_blender()
    if ffmpeg_exe:
        print(f"[DECODER] Using ffmpeg: {ffmpeg_exe}")
    elif blender_exe:
        print(f"[DECODER] Using Blender aud: {blender_exe}")
    else:
        print("ERROR: Neither ffmpeg nor Blender found for OGG decoding.", file=sys.stderr)
        return 1

    back = make_ru_back_table()
    # Read only chunk 1 index tables from gamedata.db5 (main sounds) and db4/db6..db9 if needed
    db_files = sorted(SOC_DIR.glob("gamedata.db*"))
    all_entries: list[tuple[Path, str, int, int, int]] = []
    for db in db_files:
        # Only parse small index headers via seek() — zero full-file reads
        entries = scan_db_index(db, back)
        if entries:
            print(f"[INDEX] {db.name}: {len(entries)} .ogg entries")
            all_entries.extend(entries)

    if not all_entries:
        print("ERROR: No .ogg entries found in gamedata.db*!", file=sys.stderr)
        return 1

    OUT_DATA.mkdir(parents=True, exist_ok=True)
    OUT_BUILD.mkdir(parents=True, exist_ok=True)

    selected: list[tuple[str, tuple[Path, str, int, int, int], float, float]] = []
    used_names: set[str] = set()
    for wav_name, patterns, max_sec, fade_sec in TARGETS:
        hit = match_entry(all_entries, patterns, used_names)
        if hit is None:
            print(f"[MISS] {wav_name}: no match for {patterns}")
            continue
        used_names.add(hit[1].lower())
        selected.append((wav_name, hit, max_sec, fade_sec))

    if not selected:
        print("ERROR: No target sounds matched.", file=sys.stderr)
        return 1

    total_bytes = 0
    with tempfile.TemporaryDirectory(prefix="soc_sfx_") as tmp:
        tmp_dir = Path(tmp)
        pairs: list[tuple[Path, Path]] = []
        for wav_name, entry, _max_s, _fade_s in selected:
            ogg_path = tmp_dir / (Path(wav_name).stem + ".ogg")
            wav_path = OUT_DATA / wav_name
            extract_ogg_entry(entry, ogg_path)
            pairs.append((ogg_path, wav_path))

        if ffmpeg_exe:
            convert_batch_ffmpeg(ffmpeg_exe, pairs)
        else:
            assert blender_exe is not None
            convert_batch_blender(blender_exe, pairs)

    print()
    print(f"{'WAV':<20} {'DB':<14} {'DUR':>6} {'SIZE':>8}  SOURCE")
    print("-" * 96)
    for wav_name, entry, max_sec, fade_sec in selected:
        wav_path = OUT_DATA / wav_name
        dur = trim_and_crossfade_wav(wav_path, max_sec, fade_sec)
        sz = wav_path.stat().st_size
        total_bytes += sz
        shutil.copy2(wav_path, OUT_BUILD / wav_name)
        print(f"{wav_name:<20} {entry[0].name:<14} {dur:5.2f}s {sz / 1024.0:6.1f}KB  {entry[1]}")

    print("-" * 96)
    print(f"Total: {len(selected)} files, {total_bytes / (1024.0 * 1024.0):.2f} MB (22050 Hz, 16-bit PCM, Mono)")
    print(f"Output: {OUT_DATA}")
    print(f"Synced: {OUT_BUILD}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
