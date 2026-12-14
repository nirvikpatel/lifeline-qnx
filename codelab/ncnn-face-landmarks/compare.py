#!/usr/bin/env python3
"""Compare the landmarks the QNX program found with onnxruntime's answer on the PC, and draw them.

  work/expected.bin   from python convert.py check (onnxruntime on the PC)
  work/output.bin     copied back from the QNX target (face_landmarks -o output.bin)
  work/result.png     the face crop at 2x with the 478 landmarks drawn on it

Usage: python compare.py [--output work/output.bin]
"""
import argparse
import sys
from pathlib import Path

import numpy as np
from PIL import Image, ImageDraw

WORK = Path(__file__).resolve().parent / "work"
TOLERANCE_PX = 0.01
SCALE = 2


def load(path):
    v = np.fromfile(path, dtype=np.float32)
    if v.size != 478 * 3 + 1:
        sys.exit(f"{path}: expected 1435 float32 values, found {v.size}")
    return v[:-1].reshape(478, 3), float(v[-1])


def main():
    sys.stdout.reconfigure(line_buffering=True)
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--output", default=str(WORK / "output.bin"), help="the file face_landmarks wrote on QNX")
    args = ap.parse_args()

    qnx, qnx_logit = load(args.output)
    ref, ref_logit = load(WORK / "expected.bin")
    diff = np.abs(qnx - ref)
    worst = int(np.argmax(diff.max(axis=1)))
    print(f"QNX (ncnn) vs PC (onnxruntime), 478 landmarks:")
    print(f"  max difference  {diff.max():.6f} px (landmark {worst})")
    print(f"  mean difference {diff.mean():.6f} px")
    print(f"  presence logit  {qnx_logit:+.4f} vs {ref_logit:+.4f}")

    crop = Image.open(WORK / "crop.png").convert("RGB").resize((256 * SCALE, 256 * SCALE), Image.LANCZOS)
    draw = ImageDraw.Draw(crop)
    for i, (x, y, _) in enumerate(qnx):
        r = 2.2 if i >= 468 else 1.6                      # 468 face mesh points, then 10 iris points
        color = (255, 196, 0) if i >= 468 else (0, 230, 160)
        draw.ellipse([x * SCALE - r, y * SCALE - r, x * SCALE + r, y * SCALE + r], fill=color)
    crop.save(WORK / "result.png")
    print("  wrote work/result.png")

    ok = diff.max() <= TOLERANCE_PX
    print(f"{'OK' if ok else 'FAILED'}: QNX matches the PC within {TOLERANCE_PX} px" if ok else
          f"FAILED: difference above {TOLERANCE_PX} px")
    sys.exit(0 if ok else 1)


if __name__ == "__main__":
    main()
