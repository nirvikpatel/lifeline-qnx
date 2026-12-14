#!/usr/bin/env python3
"""Cut a square face crop out of a photo and save it the way the landmark model wants it.

The model's input is one 256 x 256 RGB image, stored as float32 values from 0 to 1 in NHWC order
(row by row, and R, G, B for each pixel). The QNX program reads exactly these bytes.

  work/crop.png    the 256 x 256 crop, to look at
  work/input.bin   256 * 256 * 3 float32 values = 786,432 bytes

The default box fits the NASA test photo from get_files.py. For your own photo, give the square around the face
(left, top, side in pixels). Make the side about 1.5 times the face height, with the face in the middle.

Usage: python make_input.py [--photo work/photo.jpg] [--box 1211,981,3049]
"""
import argparse
import sys
from pathlib import Path

import numpy as np
from PIL import Image

WORK = Path(__file__).resolve().parent / "work"
SIZE = 256


def main():
    sys.stdout.reconfigure(line_buffering=True)
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--photo", default=str(WORK / "photo.jpg"))
    ap.add_argument("--box", default="1211,981,3049", help="left,top,side of the square crop, in photo pixels")
    args = ap.parse_args()

    photo = Image.open(args.photo).convert("RGB")
    left, top, side = (int(v) for v in args.box.split(","))
    if side <= 0 or left < 0 or top < 0 or left + side > photo.width or top + side > photo.height:
        sys.exit(f"the box {args.box} does not fit inside the {photo.width} x {photo.height} photo")

    crop = photo.crop((left, top, left + side, top + side)).resize((SIZE, SIZE), Image.BILINEAR)
    WORK.mkdir(exist_ok=True)
    crop.save(WORK / "crop.png")
    pixels = np.asarray(crop, dtype=np.float32) / 255.0   # shape (256, 256, 3): rows, columns, RGB
    pixels.tofile(WORK / "input.bin")                      # float32, NHWC order, no header
    print(f"photo {photo.width} x {photo.height}, crop box {left},{top} side {side} -> {SIZE} x {SIZE}")
    print(f"wrote work/crop.png and work/input.bin ({pixels.nbytes:,} bytes)")


if __name__ == "__main__":
    main()
