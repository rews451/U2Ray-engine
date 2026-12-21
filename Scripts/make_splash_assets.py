#!/usr/bin/env python3
"""make_splash_assets.py - XENRAY splash resources for Stalker360_Native.

1. Pads the chosen 1280x720 intro frame into a 2048x1024 black pow2 canvas
   (Xenos t360 mips need power-of-two) and encodes it as Data/Splash/xenray_logo.t360
   (DXT1, full mip chain) via convert_tex.py.
2. Extracts the intro sting from the source video: 16-bit PCM 22050 Hz mono,
   3.5 s, fade-out 0.8 s (matches the splash fade 2.7..3.5 s) -> Data/Sounds/splash_xenray.wav.

  python make_splash_assets.py <frame_png> <video_mp4>
"""
import shutil
import struct
import subprocess
import sys
import wave
from pathlib import Path

from PIL import Image

SCRIPTS = Path(__file__).resolve().parent
ROOT = SCRIPTS.parent
sys.path.insert(0, str(SCRIPTS))
import convert_tex  # noqa: E402

CANVAS_W, CANVAS_H = 2048, 1024
CONTENT_W, CONTENT_H = 1280, 720
SPLASH_T360 = ROOT / "Stalker360_Native" / "Data" / "Splash" / "xenray_logo.t360"
SPLASH_WAV = ROOT / "Stalker360_Native" / "Data" / "Sounds" / "splash_xenray.wav"
CLIP_SEC = 3.5
FADE_SEC = 0.8


def ffmpeg_exe():
    import imageio_ffmpeg
    return imageio_ffmpeg.get_ffmpeg_exe()


def make_texture(frame_png: Path) -> None:
    src = Image.open(frame_png).convert("RGB")
    if src.size != (CONTENT_W, CONTENT_H):
        raise SystemExit("frame is %s, expected %dx%d" % (src.size, CONTENT_W, CONTENT_H))
    canvas = Image.new("RGB", (CANVAS_W, CANVAS_H), (0, 0, 0))
    canvas.paste(src, (0, 0))
    SPLASH_T360.parent.mkdir(parents=True, exist_ok=True)
    tmp = SPLASH_T360.parent / "_xenray_padded.png"
    canvas.save(tmp)
    w, h, mips, nbytes = convert_tex.convert_image_to_t360(tmp, SPLASH_T360, fmt_name="dxt1", max_size=2048)
    tmp.unlink()
    print("texture: %s  %dx%d mips=%d bytes=%d" % (SPLASH_T360, w, h, mips, nbytes))
    assert (w, h) == (CANVAS_W, CANVAS_H)


def make_wav(video: Path) -> None:
    raw = SPLASH_WAV.with_suffix(".raw.wav")
    cmd = [
        ffmpeg_exe(), "-hide_banner", "-loglevel", "error",
        "-i", str(video),
        "-vn", "-t", "%.2f" % CLIP_SEC,
        "-af", "afade=t=out:st=%.2f:d=%.2f" % (CLIP_SEC - FADE_SEC, FADE_SEC),
        "-ar", "22050", "-ac", "1", "-c:a", "pcm_s16le",
        str(raw),
    ]
    subprocess.run(cmd, check=True)

    # re-mux through the stdlib so the wav is a plain canonical RIFF the engine parses
    with wave.open(str(raw), "rb") as w:
        assert w.getframerate() == 22050 and w.getnchannels() == 1 and w.getsampwidth() == 2
        frames = w.readframes(w.getnframes())
    raw.unlink()

    SPLASH_WAV.parent.mkdir(parents=True, exist_ok=True)
    with wave.open(str(SPLASH_WAV), "wb") as w:
        w.setframerate(22050)
        w.setnchannels(1)
        w.setsampwidth(2)
        w.writeframes(frames)
    dur = len(frames) / 2 / 22050.0
    print("sound:   %s  %.2f s (%d samples)" % (SPLASH_WAV, dur, len(frames) // 2))
    assert 3.4 <= dur <= 4.0


def main() -> int:
    if len(sys.argv) < 3:
        raise SystemExit(__doc__)
    make_texture(Path(sys.argv[1]))
    make_wav(Path(sys.argv[2]))
    print("also copy both files into Build\\Data\\ by hand or deploy script")
    return 0


if __name__ == "__main__":
    sys.exit(main())
