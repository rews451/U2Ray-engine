#!/usr/bin/env python3
"""
Stalker360 Live Preview — Real-time ~30 FPS TCP LAN viewer for Xbox 360.

Connects outbound to Stream360.cpp TCP server on port 7777, receives
320x180 Little-Endian RGB565 frames, and displays them in a Tkinter window.

Hotkeys in preview window:
  C   - Toggle RGB565 byte/channel order (BGR;16 <-> RGB;16)
  F   - Toggle scaling filter (Bilinear <-> Nearest)
  Esc - Disconnect and close window
"""

from __future__ import annotations

import argparse
import socket
import struct
import sys
import threading
import time
from pathlib import Path
from typing import Optional

from PIL import Image, ImageStat, ImageTk

SCRIPT_DIR = Path(__file__).resolve().parent
if str(SCRIPT_DIR) not in sys.path:
    sys.path.insert(0, str(SCRIPT_DIR))

STREAM_W = 320
STREAM_H = 180
FRAME_BYTES = STREAM_W * STREAM_H * 2
DEFAULT_PORT = 7777
FALLBACK_HOST = "192.168.0.125"


def resolve_xbox_host(requested: str) -> str:
    if requested and requested.lower() != "auto":
        return requested
    try:
        import deploy  # local Scripts/deploy.py
        found_ip, method = deploy.discover_xbox_ip()
        if found_ip:
            print(f"[NET] Found Xbox 360 at {found_ip} ({method})")
            return found_ip
    except Exception as exc:
        print(f"[WARN] Auto-discovery error ({exc}), falling back to {FALLBACK_HOST}")
    return FALLBACK_HOST


def recv_exact(sock: socket.socket, size: int) -> Optional[bytes]:
    buf = bytearray(size)
    view = memoryview(buf)
    pos = 0
    while pos < size:
        n = sock.recv_into(view[pos:])
        if n <= 0:
            return None
        pos += n
    return bytes(buf)


class StreamReceiver:
    def __init__(self, host: str, port: int) -> None:
        self.host = host
        self.port = port
        self.sock: Optional[socket.socket] = None

        self.lock = threading.Lock()
        self.framebuffer = bytes(FRAME_BYTES)
        self.width = STREAM_W
        self.height = STREAM_H
        self.running = False
        self.connected = False
        self.last_error = ""
        self.thread: Optional[threading.Thread] = None

        self.frame_seq = 0
        self.bytes_received = 0
        self.fps_window_start = time.perf_counter()
        self.fps_window_frames = 0
        self.current_fps = 0.0

    def start(self) -> None:
        self.running = True
        self.thread = threading.Thread(target=self._recv_loop, daemon=True)
        self.thread.start()

    def stop(self) -> None:
        self.running = False
        self.connected = False
        sock = self.sock
        self.sock = None
        if sock is not None:
            try:
                sock.close()
            except OSError:
                pass
        if self.thread is not None:
            self.thread.join(timeout=1.5)

    def _close_sock(self) -> None:
        self.connected = False
        sock = self.sock
        self.sock = None
        if sock is not None:
            try:
                sock.close()
            except OSError:
                pass

    def _recv_loop(self) -> None:
        while self.running:
            if self.sock is None:
                try:
                    s = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
                    s.settimeout(3.0)
                    s.connect((self.host, self.port))
                    s.setsockopt(socket.SOL_SOCKET, socket.SO_RCVBUF, 2 * 1024 * 1024)
                    s.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
                    self.sock = s
                    self.connected = True
                    self.last_error = ""
                    with self.lock:
                        self.fps_window_start = time.perf_counter()
                        self.fps_window_frames = 0
                except OSError as exc:
                    self.last_error = str(exc)
                    self._close_sock()
                    time.sleep(0.5)
                    continue

            try:
                hdr = recv_exact(self.sock, 8)
                if hdr is None:
                    self._close_sock()
                    time.sleep(0.25)
                    continue

                if hdr[:4] != b"SX36":
                    # Lost framing; reconnect cleanly
                    self._close_sock()
                    time.sleep(0.2)
                    continue

                w, h = struct.unpack(">HH", hdr[4:8])
                if w == 0 or h == 0 or w > 1280 or h > 720:
                    self._close_sock()
                    time.sleep(0.2)
                    continue

                payload = recv_exact(self.sock, w * h * 2)
                if payload is None:
                    self._close_sock()
                    time.sleep(0.25)
                    continue

                now = time.perf_counter()
                with self.lock:
                    self.width = w
                    self.height = h
                    self.framebuffer = payload
                    self.frame_seq += 1
                    self.bytes_received += 8 + len(payload)
                    self.fps_window_frames += 1

                    elapsed = now - self.fps_window_start
                    if elapsed >= 0.5:
                        self.current_fps = self.fps_window_frames / elapsed
                        self.fps_window_frames = 0
                        self.fps_window_start = now

            except OSError as exc:
                self.last_error = str(exc)
                self._close_sock()
                time.sleep(0.3)

    def snapshot(self) -> tuple[bytes, int, int, int, float, bool, str]:
        with self.lock:
            return (
                self.framebuffer,
                self.width,
                self.height,
                self.frame_seq,
                self.current_fps,
                self.connected,
                self.last_error,
            )


def run_headless_test(host: str, port: int, target_frames: int, timeout_sec: float = 8.0) -> int:
    print(f"[TEST] Connecting to Xbox 360 TCP stream at {host}:{port} (waiting for {target_frames} frames)...")
    rx = StreamReceiver(host, port)
    rx.start()
    started = time.perf_counter()
    first_frame_time: Optional[float] = None

    try:
        while True:
            _, _, _, seq, _, conn, err = rx.snapshot()
            now = time.perf_counter()
            if seq > 0 and first_frame_time is None:
                first_frame_time = now
            if seq >= target_frames:
                snap, w, h, seq, _, _, _ = rx.snapshot()
                dur = max(now - (first_frame_time or started), 1e-3)
                measured_fps = (seq - 1) / dur if seq > 1 else seq / max(now - started, 1e-3)
                im = Image.frombytes("RGB", (w, h), snap, "raw", "BGR;16")
                stat = ImageStat.Stat(im)
                avg_rgb = tuple(round(v, 1) for v in stat.mean)
                brightness = round(sum(stat.mean) / 3.0, 2)
                print(
                    f"[TEST PASS] Received {seq} TCP frames ({w}x{h}) @ {measured_fps:.1f} FPS | "
                    f"Mean RGB={avg_rgb} | Brightness={brightness}/255"
                )
                return 0 if brightness > 0.5 else 1

            if (now - started) >= timeout_sec:
                print(f"[TEST FAIL] Timed out after {timeout_sec:.1f}s (connected={conn}, frames={seq}, err='{err}')")
                return 1
            time.sleep(0.02)
    finally:
        rx.stop()


def run_gui(host: str, port: int, scale: int) -> int:
    import tkinter as tk

    win_w = STREAM_W * scale
    win_h = STREAM_H * scale

    root = tk.Tk()
    root.title(f"Stalker360 Live Preview ({host}:{port}) — Connecting...")
    root.configure(bg="#121614")
    root.resizable(False, False)

    canvas = tk.Canvas(root, width=win_w, height=win_h, bg="#121614", highlightthickness=0)
    canvas.pack()

    status_var = tk.StringVar(value=f"Connecting to Xbox 360 TCP stream at {host}:{port}...")
    status_lbl = tk.Label(
        root,
        textvariable=status_var,
        bg="#121614",
        fg="#a9b8a5",
        font=("Consolas", 9),
        anchor="w",
        padx=8,
        pady=3,
    )
    status_lbl.pack(fill="x")

    img_item = canvas.create_image(0, 0, anchor="nw")
    state = {
        "raw_mode": "BGR;16",
        "bilinear": True,
        "last_seq": -1,
        "photo": None,
    }

    rx = StreamReceiver(host, port)
    rx.start()

    def on_close() -> None:
        rx.stop()
        root.destroy()

    def on_key(event: tk.Event) -> None:
        k = (event.keysym or "").lower()
        if k == "escape":
            on_close()
        elif k == "c":
            state["raw_mode"] = "RGB;16" if state["raw_mode"] == "BGR;16" else "BGR;16"
            state["last_seq"] = -1
        elif k == "f":
            state["bilinear"] = not state["bilinear"]
            state["last_seq"] = -1

    root.protocol("WM_DELETE_WINDOW", on_close)
    root.bind("<Key>", on_key)

    resample_bilinear = getattr(Image, "Resampling", Image).BILINEAR
    resample_nearest = getattr(Image, "Resampling", Image).NEAREST

    def refresh() -> None:
        if not rx.running:
            return
        snap, w, h, seq, fps, conn, err = rx.snapshot()
        if seq > 0 and seq != state["last_seq"]:
            state["last_seq"] = seq
            im = Image.frombytes("RGB", (w, h), snap, "raw", state["raw_mode"])
            filt = resample_bilinear if state["bilinear"] else resample_nearest
            if (win_w, win_h) != (w, h):
                im = im.resize((win_w, win_h), filt)
            photo = ImageTk.PhotoImage(im)
            state["photo"] = photo
            canvas.itemconfig(img_item, image=photo)
            filt_name = "Bilinear" if state["bilinear"] else "Nearest"
            root.title(f"Stalker360 Live Preview — {fps:.1f} FPS | {host}:{port}")
            status_var.set(
                f"{w}x{h} -> {win_w}x{win_h} | {fps:.1f} FPS | Frames: {seq} | "
                f"[C] {state['raw_mode']}  [F] {filt_name}  [Esc] Exit"
            )
        elif not conn:
            status_var.set(f"Connecting to {host}:{port}... ({err or 'waiting for game'})")

        root.after(12, refresh)

    root.after(12, refresh)
    try:
        root.mainloop()
    finally:
        rx.stop()
    return 0


def parse_args() -> argparse.Namespace:
    parser = argparse.ArgumentParser(description="Live TCP LAN video preview for Stalker360_Native.")
    parser.add_argument("--host", default="auto", help="Xbox 360 IP or 'auto' (default: auto)")
    parser.add_argument("--port", type=int, default=DEFAULT_PORT, help=f"Xbox TCP stream port (default: {DEFAULT_PORT})")
    parser.add_argument("--scale", type=int, default=3, help="Window scale factor (default: 3 -> 960x540)")
    parser.add_argument("--test-frames", type=int, default=0, help="Headless verification mode: wait for N frames and exit")
    return parser.parse_args()


def main() -> int:
    args = parse_args()
    host = resolve_xbox_host(args.host)
    if args.test_frames > 0:
        return run_headless_test(host, args.port, args.test_frames)
    return run_gui(host, args.port, max(1, args.scale))


if __name__ == "__main__":
    sys.exit(main())
