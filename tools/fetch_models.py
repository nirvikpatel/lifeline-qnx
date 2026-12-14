#!/usr/bin/env python3
"""Download the pinned face models into models/ and verify their SHA-256 (see models/MODELS.md).

  face_landmark.onnx          MediaPipe face landmarks (478 points incl. iris), ONNX conversion
  face_detector.tflite        BlazeFace short-range, taken from the MediaPipe Face Landmarker bundle
  canonical_face_model.obj    MediaPipe canonical face model (3D reference for head pose)

Then run tools/convert_models.py to produce the ncnn files the QNX side loads.
Usage: python tools/fetch_models.py
"""
import hashlib
import shutil
import sys
import urllib.request
import zipfile
from pathlib import Path

REPO = Path(__file__).resolve().parent.parent
MODELS = REPO / "models"
CACHE = REPO / "third_party" / "cache"

BUNDLE = {
    "url": "https://storage.googleapis.com/mediapipe-models/face_landmarker/face_landmarker/float16/1/"
           "face_landmarker.task",
    "sha256": "64184e229b263107bc2b804c6625db1341ff2bb731874b0bcc2fe6544e0bc9ff",
}
DIRECT = [
    ("face_landmark.onnx",
     "https://huggingface.co/senty-au/face_landmarks_detector-ONNX/resolve/"
     "337d58218b5b1cc597ca3c67360880b920f6ce7b/onnx/model.onnx",
     "7d6e82dee82a1dca5fbddb282b3cc74571833a530de317fc22ae325c3358beeb"),
    ("canonical_face_model.obj",
     "https://raw.githubusercontent.com/google-ai-edge/mediapipe/6c5e473160a803e724cf461c0192978ad40bef9e/"
     "mediapipe/modules/face_geometry/data/canonical_face_model.obj",
     "8bac80443397e113f41a8b565ea72c59390bc031d9defab289dba7bc0c54e618"),
]
FROM_BUNDLE = [
    ("face_detector.tflite", "b4578f35940bf5a1a655214a1cce5cab13eba73c1297cd78e1a04c2380b0152f"),
]


def sha256(path):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for chunk in iter(lambda: f.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()


def get(url, dest, digest):
    if not dest.exists():
        print("download", url)
        dest.parent.mkdir(parents=True, exist_ok=True)
        tmp = dest.with_name(dest.name + ".part")
        with urllib.request.urlopen(url, timeout=120) as r, open(tmp, "wb") as f:
            shutil.copyfileobj(r, f)
        tmp.replace(dest)
    check(dest, digest)


def check(path, digest):
    got = sha256(path)
    if got != digest:
        path.unlink()
        sys.exit(f"SHA-256 mismatch for {path.name}: expected {digest}, got {got} (file deleted)")
    print(f"verified {path.relative_to(REPO)}")


def main():
    for name, url, digest in DIRECT:
        get(url, MODELS / name, digest)
    bundle = CACHE / "face_landmarker.task"
    get(BUNDLE["url"], bundle, BUNDLE["sha256"])
    with zipfile.ZipFile(bundle) as z:  # the .task file is a zip archive
        for name, digest in FROM_BUNDLE:
            dest = MODELS / name
            if not dest.exists():
                dest.write_bytes(z.read(name))
            check(dest, digest)


if __name__ == "__main__":
    main()
