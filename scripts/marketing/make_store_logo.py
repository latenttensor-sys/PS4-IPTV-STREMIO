#!/usr/bin/env python3
"""V7 Player Lite's logo for the PS4 Homebrew Store (pkg-zone.com cover image), from the app's own brand geometry.

Usage: make_store_logo.py <new output folder>

The store shows the cover as a small square tile, so the monogram is drawn larger than on the PS4 icon (icon0.png),
without the thin rule, and with the word PLAYER under it. The monogram comes from src/ui/brand_art (V7 White, the
default accent), rendered at 2048 px by a small helper built here with g++, so every size stays sharp.

Writes store-cover-512.png (what the store uses, 512 x 512 RGB, like the other covers) and store-cover-1024.png.
Needs g++ and Pillow; fonts from scripts/marketing/fonts (Inter 4.1)."""
import os
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.abspath(os.path.join(HERE, '..', '..'))
sys.path.insert(0, HERE)
import make_launch_graphics as g  # noqa: E402
from PIL import Image, ImageDraw, ImageFilter  # noqa: E402

HELPER = r'''
#include <cstdio>
#include "raster.h"
int main(int, char **argv) {
    const brandart::Colors c = brandart::colorsOf(palette::ACCENTS[palette::DEFAULT_ACCENT]);
    brandart::Mesh m;
    brandart::icon::frame(m, c);
    for (auto &v: m) { v.x *= 4; v.y *= 4; }
    auto img = brandraster::render(m, 2048, 2048, c.background, 4, true);
    FILE *f = std::fopen(argv[1], "wb");
    std::fprintf(f, "P6\n%d %d\n255\n", img.w, img.h);
    std::fwrite(img.rgb.data(), 1, img.rgb.size(), f);
    return std::fclose(f);
}
'''


def monogram(work):
    src = os.path.join(work, 'store_logo_helper.cpp')
    exe = os.path.join(work, 'store_logo_helper')
    ppm = os.path.join(work, 'icon-2048.ppm')
    with open(src, 'w') as f:
        f.write(HELPER)
    subprocess.run(['g++', '-std=c++17', '-O2', '-I', os.path.join(REPO, 'src'), '-I', os.path.join(REPO, 'assets', 'brand'),
                    '-o', exe, src, os.path.join(REPO, 'src', 'ui', 'brand_art.cpp')], check=True)
    subprocess.run([exe, ppm], check=True)
    icon = Image.open(ppm).convert('RGB')
    # the monogram alone: bright pixels over the dark page (the rule under it is left out)
    lum = icon.convert('L')
    mask = lum.point(lambda v: 0 if v < 70 else min(255, (v - 70) * 3))
    box = mask.getbbox()
    # drop the thin rule: it sits well below the monogram's lowest point
    rows = [sum(1 for x in range(box[0], box[2], 8) if mask.getpixel((x, y)) > 128) for y in range(box[1], box[3])]
    bottom = box[1]
    gap = 0
    for i, n in enumerate(rows):
        if n:
            if gap > 40:
                break
            bottom, gap = box[1] + i, 0
        else:
            gap += 1
    box = (box[0], box[1], box[2], bottom + 1)
    return icon.crop(box), mask.crop(box)


def cover(mark, mask, size):
    s = size / 512
    im = Image.new('RGB', (size, size), (10, 11, 14))
    # a soft cool light behind the monogram
    glow = Image.new('L', (size, size), 0)
    ImageDraw.Draw(glow).ellipse((int(56 * s), int(20 * s), int(456 * s), int(380 * s)), fill=70)
    glow = glow.filter(ImageFilter.GaussianBlur(int(90 * s)))
    im.paste(Image.new('RGB', (size, size), (70, 78, 92)), (0, 0), glow)
    mw = int(400 * s)
    mh = round(mark.height * mw / mark.width)
    m = mark.resize((mw, mh), Image.LANCZOS)
    k = mask.resize((mw, mh), Image.LANCZOS)
    top = int(92 * s)
    # a faint shadow for depth
    sh = Image.new('L', (size, size), 0)
    sh.paste(k, ((size - mw) // 2, top + int(8 * s)))
    sh = sh.filter(ImageFilter.GaussianBlur(int(10 * s)))
    im.paste(Image.new('RGB', (size, size), (0, 0, 0)), (0, 0), sh.point(lambda v: v * 6 // 10))
    im.paste(m, ((size - mw) // 2, top), k)
    d = ImageDraw.Draw(im)
    f = g.font('semibold', int(50 * s))
    word = 'PLAYER'
    sp = int(22 * s)
    tw = sum(d.textlength(ch, font=f) + sp for ch in word) - sp
    x, y = (size - tw) / 2, top + mh + int(46 * s)
    lm = Image.new('L', (size, size), 0)
    ld = ImageDraw.Draw(lm)
    for ch in word:
        ld.text((x, y), ch, font=f, fill=255)
        x += d.textlength(ch, font=f) + sp
    bb = lm.getbbox()
    grad = Image.new('RGB', (size, size))
    gd = ImageDraw.Draw(grad)
    for yy in range(bb[1], bb[3] + 1):
        t = (yy - bb[1]) / max(1, bb[3] - bb[1])
        gd.line((0, yy, size, yy), fill=tuple(int(a + (b - a) * t) for a, b in zip(*g.SILVER)))
    im.paste(grad, (0, 0), lm)
    return im


def main():
    out = sys.argv[1]
    os.makedirs(out, exist_ok=True)
    mark, mask = monogram(out)
    for size in (512, 1024):
        im = cover(mark, mask, size)
        p = os.path.join(out, f'store-cover-{size}.png')
        im.save(p, format='PNG', optimize=True)
        print(p, im.size)
    for n in ('store_logo_helper.cpp', 'store_logo_helper', 'icon-2048.ppm'):
        os.remove(os.path.join(out, n))


if __name__ == '__main__':
    main()
