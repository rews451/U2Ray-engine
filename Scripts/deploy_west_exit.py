#!/usr/bin/env python3
"""
deploy_west_exit.py - Upload ONLY Build/default.xex to the Xbox 360 over Aurora FTP and
launch the title through the NOVA HTTP API. Nothing else is written: no data files, and the
remote Saves\\ directory is never listed for writing, renamed or deleted.

  python deploy_west_exit.py --check            only probe FTP (21) / NOVA (9999)
  python deploy_west_exit.py                    upload + launch
  python deploy_west_exit.py --no-launch        upload only
"""

from __future__ import annotations

import argparse
import base64
import hashlib
import json
import socket
import sys
import time
import urllib.request
from pathlib import Path

import ftplib

ROOT = Path(__file__).resolve().parent.parent
LOCAL_XEX = ROOT / "Build" / "default.xex"
HOST = "192.168.0.125"
FTP_PORT = 21
NOVA_PORT = 9999
FTP_USER, FTP_PASS = "xboxftp", "xboxftp"
NOVA_USER, NOVA_PASS = "xboxhttp", "xboxhttp"
REMOTE_DIR = "/Usb0/Games/StalkerRemake"
REMOTE_XEX = REMOTE_DIR + "/default.xex"


def tcp_open(host, port, timeout=3.0):
    try:
        with socket.create_connection((host, port), timeout=timeout):
            return True
    except OSError as e:
        print("  %s:%d closed (%s)" % (host, port, e.__class__.__name__))
        return False


def sha256(path):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for chunk in iter(lambda: f.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()


def ftp_size(ftp, path):
    try:
        return ftp.size(path)
    except ftplib.all_errors:
        return None


def nova(host, method, path, body=None):
    url = "http://%s:%d%s" % (host, NOVA_PORT, path)
    data = json.dumps(body).encode("utf-8") if body is not None else None
    req = urllib.request.Request(url, data=data, method=method)
    req.add_header("Content-Type", "application/json")
    auth = base64.b64encode(("%s:%s" % (NOVA_USER, NOVA_PASS)).encode("utf-8")).decode("ascii")
    req.add_header("Authorization", "Basic %s" % auth)
    try:
        with urllib.request.urlopen(req, timeout=6.0) as r:
            return r.status, r.read().decode("utf-8", "replace")[:300]
    except urllib.error.HTTPError as e:
        return e.code, e.read().decode("utf-8", "replace")[:300]
    except OSError as e:
        return None, str(e)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--check", action="store_true", help="only probe the ports")
    ap.add_argument("--no-launch", action="store_true", help="upload only")
    ap.add_argument("--host", default=HOST)
    args = ap.parse_args()
    host = args.host

    print("probing %s" % host)
    ftp_ok = tcp_open(host, FTP_PORT)
    nova_ok = tcp_open(host, NOVA_PORT)
    print("  FTP %s, NOVA %s" % ("OPEN" if ftp_ok else "closed", "OPEN" if nova_ok else "closed"))
    if args.check or not ftp_ok:
        return 0 if ftp_ok else 2

    local_size = LOCAL_XEX.stat().st_size
    local_hash = sha256(LOCAL_XEX)
    print("local  %s  %d bytes  sha256 %s" % (LOCAL_XEX.name, local_size, local_hash[:16]))

    ftp = ftplib.FTP()
    ftp.connect(host, FTP_PORT, timeout=20.0)
    ftp.login(FTP_USER, FTP_PASS)
    ftp.voidcmd("TYPE I")
    before = ftp_size(ftp, REMOTE_XEX)
    print("remote %s  before: %s bytes" % (REMOTE_XEX, before))
    if before == local_size:
        print("remote file already has the local size; uploading anyway to be sure of the content")

    with open(LOCAL_XEX, "rb") as f:
        t0 = time.time()
        ftp.storbinary("STOR " + REMOTE_XEX, f)
    dt = time.time() - t0
    after = ftp_size(ftp, REMOTE_XEX)
    print("uploaded %d bytes in %.1f s; remote size now: %s" % (local_size, dt, after))
    # read the file back and compare hashes: an FTP size match alone does not prove content
    buf = bytearray()
    ftp.retrbinary("RETR " + REMOTE_XEX, buf.extend)
    remote_hash = hashlib.sha256(buf).hexdigest()
    ftp.quit()
    ok = (remote_hash == local_hash)
    print("remote sha256 %s -> %s" % (remote_hash[:16], "VERIFIED identical" if ok else "MISMATCH"))
    if not ok:
        print("FAILED: remote default.xex differs from the local build")
        return 3

    if args.no_launch:
        return 0
    if not nova_ok:
        print("NOVA not open: file is on the console, launch it from the Aurora dashboard")
        return 0
    code, body = nova(host, "GET", "/authenticate")
    print("NOVA /authenticate -> %s %s" % (code, body.replace("\n", " ")[:120]))
    body_json = {"path": "Hdd:\\Games\\StalkerRemake\\default.xex"}
    code, body = nova(host, "POST", "/title/launch", body_json)
    print("NOVA /title/launch -> %s %s" % (code, body.replace("\n", " ")[:160]))
    return 0


if __name__ == "__main__":
    sys.exit(main())
