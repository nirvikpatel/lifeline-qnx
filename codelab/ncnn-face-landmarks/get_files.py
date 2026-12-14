#!/usr/bin/env python3
"""Download everything the PC side needs, check each SHA-256, and unpack it.

  work/face_landmarker.task             Google's MediaPipe Face Landmarker bundle (a zip file)
  work/face_landmarks_detector.tflite   the 478-point face landmark model inside it
  work/photo.jpg                        a public-domain NASA portrait to test with
  work/pnnx/                            the pnnx 20261020 converter (standalone executable, no PyTorch)

Usage: python get_files.py
"""
import hashlib
import os
import platform
import shutil
import sys
import urllib.request
import zipfile
from pathlib import Path

WORK = Path(__file__).resolve().parent / "work"

BUNDLE = ("face_landmarker.task",
          "https://storage.googleapis.com/mediapipe-models/face_landmarker/face_landmarker/float16/1/face_landmarker.task",
          "64184e229b263107bc2b804c6625db1341ff2bb731874b0bcc2fe6544e0bc9ff")
MODEL = ("face_landmarks_detector.tflite", "c7d54204ce0448474c7f3fa9af494787c0965cbdd6f20fc72867e43046bd43d5")
# Official NASA portrait of JAXA astronaut Kimiya Yui (2009). NASA images are public domain:
# https://commons.wikimedia.org/wiki/File:Kimiya_Yui_NASA_official_portrait.jpg
PHOTO = ("photo.jpg",
         "https://upload.wikimedia.org/wikipedia/commons/a/a7/Kimiya_Yui_NASA_official_portrait.jpg",
         "7050e60881c350bbdf3f6d9d4e6e98a65be6e5b991daf280ba23b25da030a09b")
# pnnx, the ONNX -> ncnn converter, from https://github.com/pnnx/pnnx/releases/tag/20261020
PNNX = {
    "Windows": ("pnnx-20261020-windows.zip", "e4f91348a399a0060a6e7dd323d40427e1cbdcab67469cf1904b5d09b23606c5"),
    "Linux": ("pnnx-20261020-linux.zip", "6cfff631178e02e62542e72bf14e0045dfce62095bbc1f633176e9c0778ab8a6"),
}
PNNX_URL = "https://github.com/pnnx/pnnx/releases/download/20261020/"
# Wikimedia refuses downloads without a descriptive User-Agent.
HEADERS = {"User-Agent": "qnx-codelab-ncnn-face-landmarks/1.0 (https://github.com/nirvikpatel/lifeline-qnx)"}


def sha256(path):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for chunk in iter(lambda: f.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()


def check(path, digest):
    got = sha256(path)
    if got != digest:
        path.unlink()
        sys.exit(f"SHA-256 mismatch for {path.name}: expected {digest}, got {got}. The file was deleted; run again.")
    print(f"  {path.name:32} {path.stat().st_size:>9,} bytes  SHA-256 OK")


def download(name, url, digest):
    dest = WORK / name
    if not dest.exists():
        print(f"downloading {url}")
        tmp = dest.with_name(name + ".part")
        with urllib.request.urlopen(urllib.request.Request(url, headers=HEADERS), timeout=120) as r, open(tmp, "wb") as f:
            shutil.copyfileobj(r, f)
        tmp.replace(dest)
    check(dest, digest)
    return dest


def main():
    sys.stdout.reconfigure(line_buffering=True)
    WORK.mkdir(exist_ok=True)
    bundle = download(*BUNDLE)
    with zipfile.ZipFile(bundle) as z:  # a .task file is a zip archive of .tflite models
        print("the bundle contains:", ", ".join(z.namelist()))
        name, digest = MODEL
        (WORK / name).write_bytes(z.read(name))
    check(WORK / MODEL[0], MODEL[1])
    download(*PHOTO)
    system = platform.system()
    if system not in PNNX or platform.machine().lower() not in ("amd64", "x86_64"):
        sys.exit(f"no pinned pnnx download for {system} {platform.machine()}: the QNX SDP runs on x86_64 Windows and Linux")
    archive = download(PNNX[system][0], PNNX_URL + PNNX[system][0], PNNX[system][1])
    exe = WORK / "pnnx" / ("pnnx.exe" if system == "Windows" else "pnnx")
    with zipfile.ZipFile(archive) as z:
        member = next(n for n in z.namelist() if n.endswith("/" + exe.name))
        exe.parent.mkdir(exist_ok=True)
        exe.write_bytes(z.read(member))
    if system != "Windows":
        os.chmod(exe, 0o755)
    print(f"  unpacked {exe.relative_to(WORK.parent)}")
    print("done: next, python make_input.py")


if __name__ == "__main__":
    main()
