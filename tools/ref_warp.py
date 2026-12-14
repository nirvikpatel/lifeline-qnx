#!/usr/bin/env python3
"""Reference values for tests/test_warp.cpp: OpenCV warpAffine (INTER_LINEAR, inverse map, constant 0 border)
on the test pattern with the crop_square(8.3, 5.7, 9.0, 0.3, 8) transform. Usage: python tools/ref_warp.py"""
import numpy as np, cv2, math
W, H = 16, 12
img = np.zeros((H, W, 3), np.float32)
for y in range(H):
    for x in range(W):
        for c in range(3):
            img[y, x, c] = (x * 31 + y * 17 + c * 50) % 256
# Our affine (dst pixel centre -> src continuous): crop_square(cx=8.3, cy=5.7, size=9.0, angle=0.3, dst=8)
cx, cy, size, ang, D = 8.3, 5.7, 9.0, 0.3, 8
s = size / D; co, si = math.cos(ang), math.sin(ang)
a, b, d, e = s*co, -s*si, s*si, s*co
h = 0.5 * D
c = cx - (a*h + b*h); f = cy - (d*h + e*h)
# OpenCV inverse map on integer pixel coords: fx = a*x + b*y + (a*.5 + b*.5 + c - .5)
M = np.array([[a, b, a*.5 + b*.5 + c - .5], [d, e, d*.5 + e*.5 + f - .5]], np.float64)
out = cv2.warpAffine(img, M, (D, D), flags=cv2.INTER_LINEAR | cv2.WARP_INVERSE_MAP, borderMode=cv2.BORDER_CONSTANT, borderValue=0)
for (x, y) in [(0, 0), (3, 4), (7, 7), (5, 1), (2, 6)]:
    print(f"{{{x}, {y}, {{{out[y, x, 0]:.3f}f, {out[y, x, 1]:.3f}f, {out[y, x, 2]:.3f}f}}}},")

