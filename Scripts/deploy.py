#!/usr/bin/env python3
"""
Xbox 360 (Freeboot / Aurora) build deployment script for StalkerRemake.

Standard Python 3 only (ftplib, socket, os, etc. — no third-party packages).

Features:
- Verifies Xbox 360 reachability on 192.168.10.2 (TCP FTP port check;
  Xbox 360 ignores ICMP ping by default).
- Recursively uploads /Build to /Usb0/Games/StalkerRemake/ over Aurora FTP,
  creating missing remote directories and overwriting new/modified files.
- Displays per-file upload progress, transfer speed, and total deploy time.
- Optionally triggers title launch/reboot via XBDM (TCP port 730) if xbdm.xex
  is active on the console, with automatic fallback to Aurora NOVA HTTP API
  (http://192.168.10.2:9999/authenticate + /title/launch).
- Optional direct local USB copy mode (--usb F:\\Games\\StalkerRemake) when the
  FAT32 flash drive is plugged directly into the PC.
"""

from __future__ import annotations

import argparse
import concurrent.futures
import ftplib
import hashlib
import json
import os
import posixpath
import re
import shutil
import socket
import subprocess
import sys
import time
import urllib.error
import urllib.parse
import urllib.request
from pathlib import Path
from typing import Dict, List, Optional, Set, Tuple

# Default Xbox 360 / Aurora configuration
DEFAULT_HOST = "auto"
DEFAULT_CONSOLE_MAC = "00-25-ae-8a-66-9e"
DEFAULT_FTP_PORT = 21
DEFAULT_FTP_USER = "xboxftp"
DEFAULT_FTP_PASS = "xboxftp"
DEFAULT_REMOTE_DIR = "/Usb0/Games/StalkerRemake"
DEFAULT_XBDM_PORT = 730
DEFAULT_XBDM_TITLE = r"Usb0:\Games\StalkerRemake\default.xex"
DEFAULT_NOVA_PORT = 9999
DEFAULT_NOVA_USER = "xboxhttp"
DEFAULT_NOVA_PASS = "xboxhttp"

# Xbox 360 drive alias -> NT kernel device path expected by Aurora NOVA /title/launch
XBOX_DEVICE_MAP = {
    "usb0:": r"\Device\Mass0",
    "usb1:": r"\Device\Mass1",
    "usb2:": r"\Device\Mass2",
    "hdd1:": r"\Device\Harddisk0\Partition1",
    "hdd0:": r"\Device\Harddisk0\Partition0",
    "onboardmu:": r"\Device\BuiltInMuUsb\Storage",
    "flash:": r"\SystemRoot",
}

IGNORED_NAMES = {".gitkeep", ".DS_Store", "Thumbs.db", "desktop.ini"}

PROJECT_ROOT = Path(__file__).resolve().parent.parent
DEFAULT_BUILD_DIR = PROJECT_ROOT / "Build"
DEFAULT_NATIVE_DATA_DIR = PROJECT_ROOT / "Stalker360_Native" / "Data"
MANIFEST_PATH = Path(__file__).resolve().parent / ".deploy_manifest.json"


def sync_data_to_build(build_dir: Path, data_src_dir: Path = DEFAULT_NATIVE_DATA_DIR) -> None:
    """Copy runtime Data/ files (e.g. game_config.txt, cordon_level.txt) into Build/Data/."""
    if not data_src_dir.is_dir():
        return
    dst_dir = build_dir / "Data"
    dst_dir.mkdir(parents=True, exist_ok=True)
    synced = 0
    for root, _, files in os.walk(data_src_dir):
        for fname in sorted(files):
            if fname in IGNORED_NAMES:
                continue
            src_path = Path(root) / fname
            rel_path = src_path.relative_to(data_src_dir)
            dst_path = dst_dir / rel_path
            dst_path.parent.mkdir(parents=True, exist_ok=True)
            shutil.copy2(src_path, dst_path)
            synced += 1
    print(f"[DATA] Synced {synced} file(s) from {data_src_dir} -> {dst_dir}")


def format_bytes(num_bytes: float) -> str:
    """Format byte count into a human-readable string."""
    units = ["B", "KB", "MB", "GB"]
    size = float(num_bytes)
    for unit in units:
        if size < 1024.0 or unit == units[-1]:
            return f"{size:.1f} {unit}" if unit != "B" else f"{int(size)} B"
        size /= 1024.0
    return f"{size:.1f} GB"


def sha256_file(path: Path) -> str:
    """Calculate SHA-256 hash of a local file."""
    hasher = hashlib.sha256()
    with path.open("rb") as f:
        while True:
            chunk = f.read(65536)
            if not chunk:
                break
            hasher.update(chunk)
    return hasher.hexdigest()


def load_manifest(path: Path) -> Dict[str, Dict[str, object]]:
    """Load local deploy cache manifest to detect modified files."""
    if not path.is_file():
        return {}
    try:
        with path.open("r", encoding="utf-8") as f:
            data = json.load(f)
            return data if isinstance(data, dict) else {}
    except (OSError, ValueError):
        return {}


def save_manifest(path: Path, manifest: Dict[str, Dict[str, object]]) -> None:
    """Save local deploy cache manifest."""
    try:
        with path.open("w", encoding="utf-8") as f:
            json.dump(manifest, f, indent=2, ensure_ascii=False)
    except OSError as exc:
        print(f"[WARN] Could not save deploy manifest: {exc}")


def check_tcp_port(host: str, port: int, timeout: float = 3.0) -> Tuple[bool, str]:
    """Check if a TCP port is reachable on the target host."""
    try:
        with socket.create_connection((host, port), timeout=timeout):
            return True, "OK"
    except socket.timeout:
        return False, f"timeout after {timeout:.1f}s"
    except OSError as exc:
        return False, str(exc)


def get_local_lan_ipv4s() -> List[str]:
    """Return active non-loopback, non-VPN (Radmin 26.x) IPv4 addresses on this PC."""
    ips: List[str] = []
    try:
        out = subprocess.check_output(["ipconfig"], text=True, errors="replace")
        for m in re.findall(r"IPv4[^:]*:\s*(\d+\.\d+\.\d+\.\d+)", out):
            if m.startswith(("127.", "26.")):
                continue
            if m not in ips:
                ips.append(m)
    except OSError:
        pass
    return ips


def find_ip_by_mac_in_arp(target_mac: str) -> Optional[str]:
    """Look up a normalized MAC address (e.g. 00-25-ae-8a-66-9e) in the OS ARP table."""
    norm_mac = target_mac.lower().replace(":", "-").strip()
    try:
        out = subprocess.check_output(["arp", "-a"], text=True, errors="replace")
    except OSError:
        return None

    for line in out.splitlines():
        if norm_mac in line.lower():
            m = re.search(r"(\d+\.\d+\.\d+\.\d+)", line)
            if m:
                return m.group(1)
    return None


def find_xbox_via_ssdp(local_ips: List[str], target_mac: str, timeout: float = 1.5) -> Optional[str]:
    """Send SSDP M-SEARCH bound to each local LAN interface and detect Xbox 360 UPnP replies."""
    mac_compact = target_mac.lower().replace("-", "").replace(":", "")
    msg = (
        "M-SEARCH * HTTP/1.1\r\n"
        "HOST: 239.255.255.250:1900\r\n"
        'MAN: "ssdp:discover"\r\n'
        "MX: 1\r\n"
        "ST: ssdp:all\r\n\r\n"
    ).encode("ascii")

    for bind_ip in local_ips:
        sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        try:
            sock.setsockopt(socket.SOL_SOCKET, socket.SO_BROADCAST, 1)
            sock.bind((bind_ip, 0))
            sock.settimeout(timeout)
            sock.sendto(msg, ("239.255.255.250", 1900))
            prefix = ".".join(bind_ip.split(".")[:3])
            sock.sendto(msg, (f"{prefix}.255", 1900))

            while True:
                try:
                    data, addr = sock.recvfrom(4096)
                    txt = data.decode("ascii", errors="replace").lower()
                    if "xbox" in txt or (mac_compact and mac_compact in txt):
                        return str(addr[0])
                except socket.timeout:
                    break
        except OSError:
            pass
        finally:
            sock.close()
    return None


def discover_xbox_ip(
    target_mac: str = DEFAULT_CONSOLE_MAC,
    ftp_port: int = DEFAULT_FTP_PORT,
    nova_port: int = DEFAULT_NOVA_PORT,
) -> Tuple[Optional[str], str]:
    """
    Auto-discover Xbox 360 on the current LAN subnet:
      1. Direct ARP table lookup by MAC (00-25-ae-8a-66-9e)
      2. SSDP UPnP discovery on every active LAN interface
      3. Fast parallel TCP 21 / 9999 sweep on local /24 subnets + post-sweep ARP check
    """
    # 1. Existing ARP cache
    ip = find_ip_by_mac_in_arp(target_mac)
    if ip:
        return ip, f"ARP cache (MAC {target_mac})"

    local_ips = get_local_lan_ipv4s()

    # 2. SSDP multicast/broadcast
    ip = find_xbox_via_ssdp(local_ips, target_mac, timeout=1.5)
    if ip:
        return ip, "SSDP UPnP (Xbox 360)"

    # 3. Fast /24 sweep for Aurora FTP (21) or NOVA HTTP (9999) + ARP trigger
    subnets = sorted({".".join(lip.split(".")[:3]) for lip in local_ips if not lip.startswith("169.254.")})

    def probe_candidate(cand_ip: str) -> Optional[Tuple[str, int]]:
        for port in (nova_port, ftp_port):
            try:
                with socket.create_connection((cand_ip, port), timeout=0.35):
                    return cand_ip, port
            except OSError:
                pass
        return None

    for subnet in subnets:
        candidates = [f"{subnet}.{i}" for i in range(1, 255) if f"{subnet}.{i}" not in local_ips]
        with concurrent.futures.ThreadPoolExecutor(max_workers=64) as ex:
            for hit in ex.map(probe_candidate, candidates):
                if hit:
                    hit_ip, hit_port = hit
                    # Confirm via NOVA webUI or Aurora FTP banner
                    if hit_port == nova_port:
                        try:
                            with urllib.request.urlopen(f"http://{hit_ip}:{nova_port}/", timeout=1.2) as r:
                                if "nova" in r.read(1024).decode("utf-8", errors="replace").lower():
                                    return hit_ip, f"Subnet scan (NOVA :{nova_port})"
                        except OSError:
                            pass
                    elif hit_port == ftp_port:
                        try:
                            with socket.create_connection((hit_ip, ftp_port), timeout=1.2) as s:
                                banner = s.recv(256).decode("ascii", errors="replace").lower()
                                if "ftpdll" in banner or "xbox" in banner or "aurora" in banner:
                                    return hit_ip, f"Subnet scan (FTP :{ftp_port})"
                        except OSError:
                            pass

    # Re-check ARP after sweep in case console replied to ARP even with closed ports
    ip = find_ip_by_mac_in_arp(target_mac)
    if ip:
        return ip, f"Post-scan ARP (MAC {target_mac})"

    return None, "Xbox 360 not found on current LAN subnets (" + (", ".join(local_ips) or "none") + ")"


def resolve_target_host(
    requested_host: str,
    target_mac: str,
    ftp_port: int,
    nova_port: int,
) -> Optional[str]:
    """Resolve explicit IP or run automatic LAN discovery."""
    if requested_host and requested_host.lower() != "auto":
        ok_ftp, _ = check_tcp_port(requested_host, ftp_port, timeout=1.5)
        ok_nova, _ = check_tcp_port(requested_host, nova_port, timeout=1.5)
        if ok_ftp or ok_nova:
            return requested_host
        print(f"[NET] Configured IP {requested_host} did not respond; running LAN auto-discovery...")

    print(f"[NET] Scanning LAN for Xbox 360 (MAC {target_mac}, ports {ftp_port}/{nova_port}) ...")
    found_ip, method = discover_xbox_ip(target_mac=target_mac, ftp_port=ftp_port, nova_port=nova_port)
    if found_ip:
        print(f"[NET] Found Xbox 360 at {found_ip} via {method}.")
        return found_ip

    print(f"[ERROR] {method}")
    return None


def collect_build_files(build_dir: Path) -> List[Tuple[Path, str]]:
    """Collect all deployable files under build_dir as (abs_path, posix_rel_path)."""
    files: List[Tuple[Path, str]] = []
    if not build_dir.is_dir():
        return files

    for dirpath, dirnames, filenames in os.walk(build_dir):
        dirnames.sort()
        filenames.sort()
        for filename in filenames:
            if filename in IGNORED_NAMES:
                continue
            abs_path = Path(dirpath) / filename
            rel_path = abs_path.relative_to(build_dir).as_posix()
            files.append((abs_path, rel_path))
    return files


def ensure_remote_dir(ftp: ftplib.FTP, remote_dir: str, created_cache: Set[str]) -> None:
    """Recursively ensure remote directory exists on Aurora FTP server."""
    normalized = posixpath.normpath(remote_dir)
    if normalized in created_cache or normalized in ("", "/"):
        return

    parts = [p for p in normalized.split("/") if p]
    current = ""
    for part in parts:
        current = f"{current}/{part}"
        if current in created_cache:
            continue
        try:
            ftp.cwd(current)
            created_cache.add(current)
        except ftplib.error_perm:
            try:
                ftp.mkd(current)
            except ftplib.error_perm:
                # Directory may already exist or server returned 550; verify via CWD
                pass
            ftp.cwd(current)
            created_cache.add(current)


def remote_file_size(ftp: ftplib.FTP, remote_path: str) -> int | None:
    """Return remote file size via FTP SIZE, or None if missing/unsupported."""
    try:
        size = ftp.size(remote_path)
        return int(size) if size is not None else None
    except ftplib.all_errors:
        return None


def upload_file_with_progress(
    ftp: ftplib.FTP,
    local_path: Path,
    remote_filename: str,
    index: int,
    total_files: int,
    rel_path: str,
) -> int:
    """Upload a single file into the current remote working directory with inline progress."""
    file_size = local_path.stat().st_size
    sent = 0
    started = time.perf_counter()
    last_print = 0.0

    def print_progress(done: bool = False) -> None:
        nonlocal last_print
        now = time.perf_counter()
        if not done and (now - last_print) < 0.1:
            return
        last_print = now
        elapsed = max(now - started, 1e-6)
        speed = sent / elapsed
        pct = 100.0 if file_size == 0 else min(100.0, (sent / file_size) * 100.0)
        bar_len = 20
        filled = int(bar_len * pct / 100.0)
        bar = "#" * filled + "-" * (bar_len - filled)
        end_char = "\n" if done else "\r"
        print(
            f"  [{index}/{total_files}] {rel_path:<40} [{bar}] "
            f"{pct:5.1f}% ({format_bytes(sent)}/{format_bytes(file_size)}) @ {format_bytes(speed)}/s   ",
            end=end_char,
            flush=True,
        )

    def on_block(block: bytes) -> None:
        nonlocal sent
        sent += len(block)
        print_progress(done=False)

    with local_path.open("rb") as f:
        ftp.storbinary(f"STOR {remote_filename}", f, blocksize=32768, callback=on_block)

    sent = file_size
    print_progress(done=True)
    return file_size


def trigger_xbdm_launch(host: str, port: int, title_path: str, timeout: float = 3.0) -> bool:
    """
    Optionally send magicboot command to XBDM (TCP port 730) if xbdm.xex is active.
    Never raises an exception to the caller.
    """
    cmd = f'magicboot title="{title_path}"\r\n'
    print(f"\n[XBDM] Checking {host}:{port} ...")
    try:
        with socket.create_connection((host, port), timeout=timeout) as sock:
            sock.settimeout(timeout)
            try:
                banner = sock.recv(1024).decode("ascii", errors="replace").strip()
                if banner:
                    print(f"[XBDM] Banner: {banner}")
            except socket.timeout:
                pass

            print(f"[XBDM] Sending: {cmd.strip()}")
            sock.sendall(cmd.encode("ascii"))

            try:
                reply = sock.recv(1024).decode("ascii", errors="replace").strip()
                if reply:
                    print(f"[XBDM] Reply: {reply}")
            except socket.timeout:
                # Console may reboot immediately before replying
                print("[XBDM] Command sent (console likely rebooting into title).")
            return True
    except OSError as exc:
        print(f"[XBDM] Unavailable on {host}:{port} ({exc}).")
        return False


def xbox_title_to_nova_parts(title_path: str) -> Tuple[str, str, int]:
    """
    Convert an Xbox title path such as 'Usb0:\\Games\\StalkerRemake\\default.xex'
    into Aurora NOVA /title/launch parameters: (device_dir_path, exec_name, exec_type).
    ExecTypes in Aurora NOVA: xex=0, xbe=1, xexcon=2, xbecon=3, xnacon=4.
    """
    normalized = title_path.replace("/", "\\").strip()
    parts = [p for p in normalized.split("\\") if p]
    if not parts:
        return r"\Device\Mass0\Games\StalkerRemake", "default.xex", 0

    exec_name = parts[-1]
    dir_parts = parts[:-1]

    if dir_parts and dir_parts[0].lower() in XBOX_DEVICE_MAP:
        device_root = XBOX_DEVICE_MAP[dir_parts[0].lower()]
        rest = dir_parts[1:]
        device_dir = "\\".join([device_root] + rest)
    elif normalized.startswith("\\"):
        device_dir = "\\" + "\\".join(dir_parts)
    else:
        device_dir = "\\".join(dir_parts)

    ext = exec_name.rsplit(".", 1)[-1].lower() if "." in exec_name else ""
    exec_type_map = {"xex": 0, "xbe": 1}
    exec_type = exec_type_map.get(ext, 2)
    return device_dir, exec_name, exec_type


def nova_authenticate(host: str, port: int, user: str, password: str, timeout: float = 3.0) -> Tuple[str | None, str]:
    """Authenticate against Aurora NOVA HTTP API and return (jwt_token, message)."""
    auth_url = f"http://{host}:{port}/authenticate"
    payload = urllib.parse.urlencode({"username": user, "password": password}).encode("utf-8")
    req = urllib.request.Request(
        auth_url,
        data=payload,
        headers={"Content-Type": "application/x-www-form-urlencoded"},
        method="POST",
    )
    try:
        with urllib.request.urlopen(req, timeout=timeout) as resp:
            body = resp.read().decode("utf-8", errors="replace")
            data = json.loads(body)
            token = data.get("token")
            if token:
                return str(token), f"HTTP {resp.status} OK"
            return None, f"HTTP {resp.status} without token"
    except urllib.error.HTTPError as exc:
        return None, f"HTTP {exc.code} {exc.reason}"
    except (OSError, ValueError) as exc:
        return None, str(exc)


def trigger_nova_launch(
    host: str,
    port: int,
    user: str,
    password: str,
    title_path: str,
    timeout: float = 4.0,
) -> bool:
    """
    Fallback remote launch via Aurora NOVA HTTP API (port 9999):
      1. POST /authenticate (username, password) -> JWT token
      2. POST /title/launch (path, exec, type) with Authorization: Bearer <token>
    Never raises an exception to the caller.
    """
    print(f"[NOVA] Trying fallback launch via http://{host}:{port} ...")
    token, auth_msg = nova_authenticate(host, port, user, password, timeout=timeout)
    if not token:
        print(f"[NOVA] Auth failed ({auth_msg}). Check Aurora NOVA HTTP credentials.")
        return False

    device_dir, exec_name, exec_type = xbox_title_to_nova_parts(title_path)
    launch_url = f"http://{host}:{port}/title/launch"
    payload = urllib.parse.urlencode(
        {"path": device_dir, "exec": exec_name, "type": str(exec_type)}
    ).encode("utf-8")
    req = urllib.request.Request(
        launch_url,
        data=payload,
        headers={
            "Authorization": f"Bearer {token}",
            "Content-Type": "application/x-www-form-urlencoded",
        },
        method="POST",
    )

    try:
        print(f"[NOVA] Launching path='{device_dir}', exec='{exec_name}', type={exec_type} ...")
        with urllib.request.urlopen(req, timeout=timeout) as resp:
            reply = resp.read().decode("utf-8", errors="replace").strip()
            print(f"[NOVA] Launch request accepted (HTTP {resp.status}){': ' + reply if reply else '.'}")
            return True
    except urllib.error.HTTPError as exc:
        err_body = ""
        try:
            err_body = exc.read().decode("utf-8", errors="replace").strip()
        except OSError:
            pass
        print(f"[NOVA] Launch failed: HTTP {exc.code} {exc.reason} {err_body}".strip())
        return False
    except OSError as exc:
        # Console may switch titles immediately and drop the HTTP connection
        print(f"[NOVA] Launch request sent (connection closed: {exc}).")
        return True


def trigger_remote_launch(
    host: str,
    xbdm_port: int,
    title_path: str,
    nova_port: int,
    nova_user: str,
    nova_password: str,
    timeout: float = 3.0,
) -> bool:
    """Try XBDM first; if unavailable, fall back to Aurora NOVA HTTP API."""
    if trigger_xbdm_launch(host, xbdm_port, title_path, timeout=timeout):
        return True
    return trigger_nova_launch(host, nova_port, nova_user, nova_password, title_path, timeout=timeout)


def deploy_via_ftp(
    host: str,
    port: int,
    user: str,
    password: str,
    build_dir: Path,
    remote_dir: str,
    force: bool,
    timeout: float,
    reboot: bool,
    xbdm_port: int,
    xbdm_title: str,
    nova_port: int,
    nova_user: str,
    nova_password: str,
    active_mode: bool,
) -> int:
    """Deploy /Build to Xbox 360 over Aurora FTP."""
    deploy_start = time.perf_counter()

    print(f"[NET] Checking Xbox 360 at {host}:{port} ...")
    ok, reason = check_tcp_port(host, port, timeout=timeout)
    if not ok:
        print(f"[ERROR] Console {host}:{port} is unreachable ({reason}).")
        print("        Verify:")
        print(f"        1. PC Ethernet static IP is 192.168.10.1 / 255.255.255.0")
        print(f"        2. Xbox 360 static IP is {host} / 255.255.255.0")
        print(f"        3. Aurora FTP server is enabled on port {port} (user: {user})")
        return 1
    print(f"[NET] Console {host}:{port} is online.")

    files = collect_build_files(build_dir)
    if not files:
        print(f"[WARN] Build directory '{build_dir}' is empty — nothing to deploy.")
        return 0

    manifest_key = f"ftp://{host}:{port}{remote_dir}"
    all_manifests = load_manifest(MANIFEST_PATH)
    target_manifest: Dict[str, Dict[str, object]] = all_manifests.get(manifest_key, {})
    if not isinstance(target_manifest, dict):
        target_manifest = {}

    print(f"[FTP] Connecting to {host}:{port} as '{user}' ...")
    ftp = ftplib.FTP()
    ftp.encoding = "utf-8"

    uploaded_count = 0
    skipped_count = 0
    total_uploaded_bytes = 0

    try:
        ftp.connect(host, port, timeout=timeout)
        welcome = ftp.getwelcome().strip()
        if welcome:
            print(f"[FTP] {welcome}")
        ftp.login(user, password)
        ftp.set_pasv(not active_mode)
        ftp.voidcmd("TYPE I")

        created_dirs: Set[str] = set()
        remote_root = "/" + remote_dir.strip("/")
        ensure_remote_dir(ftp, remote_root, created_dirs)
        current_cwd = remote_root
        print(f"[FTP] Target directory ready: {remote_root}")

        total_files = len(files)
        for idx, (local_path, rel_path) in enumerate(files, start=1):
            remote_path = posixpath.join(remote_root, rel_path)
            remote_parent = posixpath.dirname(remote_path)
            remote_name = posixpath.basename(remote_path)

            ensure_remote_dir(ftp, remote_parent, created_dirs)
            if current_cwd != remote_parent:
                ftp.cwd(remote_parent)
                current_cwd = remote_parent

            stat = local_path.stat()
            file_hash = sha256_file(local_path)
            cached = target_manifest.get(rel_path)
            is_unchanged = (
                not force
                and isinstance(cached, dict)
                and cached.get("sha256") == file_hash
                and cached.get("size") == stat.st_size
            )

            if is_unchanged:
                # Double-check the remote file still exists with the expected size
                r_size = remote_file_size(ftp, remote_name)
                if r_size == stat.st_size:
                    skipped_count += 1
                    print(f"  [{idx}/{total_files}] {rel_path:<40} [SKIP unchanged]")
                    continue

            try:
                bytes_sent = upload_file_with_progress(
                    ftp, local_path, remote_name, idx, total_files, rel_path
                )
            except ftplib.all_errors:
                # Fallback to active mode if passive data connection fails on direct Ethernet
                if not active_mode:
                    print("\n[FTP] Passive data transfer failed, retrying in active mode...")
                    active_mode = True
                    ftp.set_pasv(False)
                    bytes_sent = upload_file_with_progress(
                        ftp, local_path, remote_name, idx, total_files, rel_path
                    )
                else:
                    raise

            uploaded_count += 1
            total_uploaded_bytes += bytes_sent
            target_manifest[rel_path] = {
                "size": stat.st_size,
                "mtime": stat.st_mtime,
                "sha256": file_hash,
            }

        all_manifests[manifest_key] = target_manifest
        save_manifest(MANIFEST_PATH, all_manifests)

        # Verify default.xex size on the console flash drive if present in /Build
        local_xex = build_dir / "default.xex"
        if local_xex.is_file():
            ftp.cwd(remote_root)
            remote_xex_size = remote_file_size(ftp, "default.xex")
            local_xex_size = local_xex.stat().st_size
            if remote_xex_size == local_xex_size:
                print(f"[VERIFY] default.xex size verified on console: {local_xex_size} bytes ({format_bytes(local_xex_size)})")
            else:
                print(
                    f"[WARN] default.xex size mismatch! Local={local_xex_size} B, "
                    f"Remote={remote_xex_size if remote_xex_size is not None else 'unknown'}"
                )

        try:
            ftp.quit()
        except ftplib.all_errors:
            ftp.close()
    except ftplib.all_errors as exc:
        print(f"\n[ERROR] FTP deployment failed: {exc}")
        try:
            ftp.close()
        except Exception:
            pass
        return 1

    elapsed = time.perf_counter() - deploy_start
    avg_speed = total_uploaded_bytes / max(elapsed, 1e-6)
    print("\n" + "=" * 64)
    print(f"[DONE] Deploy finished in {elapsed:.2f}s")
    print(
        f"       Uploaded: {uploaded_count} file(s) ({format_bytes(total_uploaded_bytes)}) | "
        f"Skipped: {skipped_count} | Avg speed: {format_bytes(avg_speed)}/s"
    )
    print("=" * 64)

    if reboot:
        trigger_remote_launch(
            host=host,
            xbdm_port=xbdm_port,
            title_path=xbdm_title,
            nova_port=nova_port,
            nova_user=nova_user,
            nova_password=nova_password,
            timeout=timeout,
        )

    return 0


def deploy_to_local_usb(build_dir: Path, usb_target: Path, force: bool) -> int:
    """Copy /Build directly to a locally mounted FAT32 USB flash drive (e.g. F:\\Games\\StalkerRemake)."""
    deploy_start = time.perf_counter()
    drive_root = Path(usb_target.anchor)
    if not drive_root.exists():
        print(f"[ERROR] USB drive '{drive_root}' is not mounted.")
        return 1

    files = collect_build_files(build_dir)
    if not files:
        print(f"[WARN] Build directory '{build_dir}' is empty — nothing to copy.")
        return 0

    usb_target.mkdir(parents=True, exist_ok=True)
    copied = 0
    skipped = 0
    total_bytes = 0

    for idx, (local_path, rel_path) in enumerate(files, start=1):
        dst = usb_target / Path(rel_path)
        dst.parent.mkdir(parents=True, exist_ok=True)

        if (
            not force
            and dst.is_file()
            and dst.stat().st_size == local_path.stat().st_size
            and sha256_file(dst) == sha256_file(local_path)
        ):
            skipped += 1
            print(f"  [{idx}/{len(files)}] {rel_path:<40} [SKIP unchanged]")
            continue

        shutil.copy2(local_path, dst)
        size = local_path.stat().st_size
        copied += 1
        total_bytes += size
        print(f"  [{idx}/{len(files)}] {rel_path:<40} [COPIED {format_bytes(size)}]")

    elapsed = time.perf_counter() - deploy_start
    print(
        f"\n[DONE] USB deploy to '{usb_target}' finished in {elapsed:.2f}s "
        f"(Copied: {copied}, Skipped: {skipped}, Total: {format_bytes(total_bytes)})"
    )
    return 0


def parse_args() -> argparse.Namespace:
    parser = argparse.ArgumentParser(
        description="Deploy StalkerRemake /Build to Xbox 360 (Aurora FTP + optional XBDM launch)."
    )
    parser.add_argument(
        "--host",
        default=DEFAULT_HOST,
        help=f"Xbox 360 IP or 'auto' for LAN discovery (default: {DEFAULT_HOST})",
    )
    parser.add_argument(
        "--mac",
        default=DEFAULT_CONSOLE_MAC,
        help=f"Xbox 360 MAC address for auto-discovery (default: {DEFAULT_CONSOLE_MAC})",
    )
    parser.add_argument("--port", type=int, default=DEFAULT_FTP_PORT, help=f"FTP port (default: {DEFAULT_FTP_PORT})")
    parser.add_argument("--user", default=DEFAULT_FTP_USER, help=f"FTP username (default: {DEFAULT_FTP_USER})")
    parser.add_argument("--password", default=DEFAULT_FTP_PASS, help="FTP password (default: xboxftp)")
    parser.add_argument(
        "--remote-dir",
        default=DEFAULT_REMOTE_DIR,
        help=f"Remote Aurora FTP path (default: {DEFAULT_REMOTE_DIR})",
    )
    parser.add_argument(
        "--build-dir",
        type=Path,
        default=DEFAULT_BUILD_DIR,
        help=f"Local Build directory (default: {DEFAULT_BUILD_DIR})",
    )
    parser.add_argument("--timeout", type=float, default=4.0, help="Network timeout in seconds (default: 4.0)")
    parser.add_argument("--force", action="store_true", help="Upload and overwrite all files even if unchanged")
    parser.add_argument("--active", action="store_true", help="Use active FTP mode instead of passive")
    parser.add_argument("--no-reboot", action="store_true", help="Do not trigger remote launch (XBDM/NOVA) after deploy")
    parser.add_argument("--no-data", action="store_true", help="Skip syncing Stalker360_Native/Data/ into Build/Data/")
    parser.add_argument("--xbdm-port", type=int, default=DEFAULT_XBDM_PORT, help=f"XBDM port (default: {DEFAULT_XBDM_PORT})")
    parser.add_argument(
        "--xbdm-title",
        default=DEFAULT_XBDM_TITLE,
        help=f"Title path to launch via XBDM/NOVA (default: {DEFAULT_XBDM_TITLE})",
    )
    parser.add_argument("--nova-port", type=int, default=DEFAULT_NOVA_PORT, help=f"Aurora NOVA HTTP port (default: {DEFAULT_NOVA_PORT})")
    parser.add_argument("--nova-user", default=DEFAULT_NOVA_USER, help=f"Aurora NOVA username (default: {DEFAULT_NOVA_USER})")
    parser.add_argument("--nova-password", default=DEFAULT_NOVA_PASS, help="Aurora NOVA password (default: xboxhttp)")
    parser.add_argument(
        "--check-only",
        action="store_true",
        help="Only check reachability of FTP (21), XBDM (730), and Aurora NOVA HTTP (9999)",
    )
    parser.add_argument(
        "--usb",
        type=Path,
        default=None,
        help=r"Optional direct local USB deploy target (e.g. F:\Games\StalkerRemake)",
    )
    return parser.parse_args()


def main() -> int:
    args = parse_args()

    if not args.check_only and not args.no_data:
        sync_data_to_build(args.build_dir)

    if args.usb is not None:
        return deploy_to_local_usb(args.build_dir, args.usb, args.force)

    resolved_host = resolve_target_host(args.host, args.mac, args.port, args.nova_port)
    if not resolved_host:
        print("        Check that:")
        print("        1. Xbox 360 is powered ON and connected to the same router as this PC.")
        print("        2. Xbox 360 Network Settings are set to Automatic (DHCP) instead of old static 192.168.10.2.")
        print("        3. Aurora FTP Server (port 21) and/or NOVA HTTP (port 9999) are enabled.")
        return 1

    if args.check_only:
        print(f"[CHECK] Probing Xbox 360 at {resolved_host} (timeout {args.timeout:.1f}s)...")
        ftp_ok, ftp_msg = check_tcp_port(resolved_host, args.port, args.timeout)
        xbdm_ok, xbdm_msg = check_tcp_port(resolved_host, args.xbdm_port, args.timeout)
        nova_ok, nova_msg = check_tcp_port(resolved_host, args.nova_port, args.timeout)
        print(f"  FTP  ({resolved_host}:{args.port}): {'OPEN' if ftp_ok else 'UNREACHABLE (' + ftp_msg + ')'}")
        print(f"  XBDM ({resolved_host}:{args.xbdm_port}): {'OPEN' if xbdm_ok else 'UNREACHABLE (' + xbdm_msg + ')'}")
        if nova_ok:
            token, auth_msg = nova_authenticate(resolved_host, args.nova_port, args.nova_user, args.nova_password, args.timeout)
            print(f"  NOVA ({resolved_host}:{args.nova_port}): OPEN (Auth: {'OK' if token else auth_msg})")
        else:
            print(f"  NOVA ({resolved_host}:{args.nova_port}): UNREACHABLE ({nova_msg})")
        return 0 if ftp_ok else 1

    return deploy_via_ftp(
        host=resolved_host,
        port=args.port,
        user=args.user,
        password=args.password,
        build_dir=args.build_dir,
        remote_dir=args.remote_dir,
        force=args.force,
        timeout=args.timeout,
        reboot=not args.no_reboot,
        xbdm_port=args.xbdm_port,
        xbdm_title=args.xbdm_title,
        nova_port=args.nova_port,
        nova_user=args.nova_user,
        nova_password=args.nova_password,
        active_mode=args.active,
    )


if __name__ == "__main__":
    sys.exit(main())
