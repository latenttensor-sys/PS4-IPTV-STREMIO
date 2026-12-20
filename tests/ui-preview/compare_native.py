#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""compare_native.py <OpenGL pictures> <native pictures> [difference folder]: the same screens drawn by OpenGL and by
src/native (PREVIEW_NATIVE=1). Prints per picture: the mean and largest difference, the share of pixels that differ by
more than 2 and by more than 24 (of 255). Differences in time (a clock, an animation) show as larger numbers too."""
import sys
from pathlib import Path

from PIL import Image, ImageChops

gl, native = Path(sys.argv[1]), Path(sys.argv[2])
out = Path(sys.argv[3]) if len(sys.argv) > 3 else None
if out:
    out.mkdir(parents=True, exist_ok=True)
for a in sorted(gl.glob("*.png")):
    b = native / a.name
    if not b.exists():
        print(f"{a.stem}: missing")
        continue
    x, y = (Image.open(p).convert("RGB") for p in (a, b))
    r, g, c = ImageChops.difference(x, y).split()
    d = ImageChops.lighter(ImageChops.lighter(r, g), c)   # the largest of the three channels
    h, n = d.histogram(), d.width * d.height
    share = lambda limit: sum(h[limit + 1:]) / n * 100
    mean = sum(i * v for i, v in enumerate(h)) / n
    print(f"{a.stem:20s} mean {mean:.3f} max {max(i for i, v in enumerate(h) if v):3d}  >2: {share(2):.3f} %  >24: {share(24):.3f} %")
    if out:
        d.point(lambda v: min(255, v * 8)).save(out / a.name)
