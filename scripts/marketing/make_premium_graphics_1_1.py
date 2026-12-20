#!/usr/bin/env python3
"""V7 Player Premium 1.1.x pictures for Patreon and GitHub, from V7 Player 1.1.1's own engine output.

Usage: make_premium_graphics_1_1.py <workdir> <new output folder>

<workdir>/v111/shots/tos-bridge/{off,on}.y4m  render_shots.sh with motion-demo/shots-1.1.txt (see motion-demo/README.md):
the same 59.94 Hz refreshes of Tears of Steel with Motion Smoothing off (what the TV shows) and on (V7's output).

Writes:
  premium-motion-smoothing.png   1600x900: ten refreshes side by side + where the picture is, refresh by refresh
  patreon-product-holiday.png    1920x1080 with the Holiday Launch Price ($4.99 through December 31, 2026)
  patreon-product.png            1920x1080 with the regular price ($9.99)
  patreon-video-poster.png       1920x1080 poster frame for the showcase video
  video-premium-showcase.png     1600x900 the same poster with a play button, for the README's video link
  premium-picture-restoration.png  1600x900: a 4 Mbit/s MPEG-2 stream before / after at 3x, with measured blocking
                                 (<workdir>/v111/restore/m2market4/full-{off,on}.y4m, see motion-demo/README.md)
Needs Pillow and NumPy; palette, fonts and icons come from make_launch_graphics.py / make_premium_graphics.py."""
import os
import sys

import numpy as np

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
sys.path.insert(0, os.path.join(HERE, 'motion-demo'))
import make_launch_graphics as g  # noqa: E402
import make_premium_graphics as pg  # noqa: E402
from compose_premium_showcase import y4m_frames  # noqa: E402
from PIL import Image, ImageDraw, ImageFilter  # noqa: E402

GOLD_LINE = pg.GOLD_LINE
SILVER_LINE = (150, 160, 176)
FAINT = pg.FAINT
FIRST = 120          # the first refresh shown (tos-bridge, 2 s into the shot)
TILES = 10           # 1/6 of a second
CREDIT_TOS = pg.CREDIT_TOS


def rgb(pic):
    y, u, v = (p.astype(np.float32) for p in pic)
    u = np.repeat(np.repeat(u, 2, 0), 2, 1) - 128
    v = np.repeat(np.repeat(v, 2, 0), 2, 1) - 128
    y = (y - 16) * 1.164
    r, gg, b = y + 1.793 * v, y - 0.213 * u - 0.533 * v, y + 2.112 * u
    return Image.fromarray(np.clip(np.dstack([r, gg, b]), 0, 255).astype(np.uint8))


def shift(a, b):
    """horizontal movement between two pictures (phase correlation, sub-pixel)"""
    a, b = a - a.mean(), b - b.mean()
    f = np.fft.fft2(a) * np.conj(np.fft.fft2(b))
    r = np.fft.ifft2(f / (np.abs(f) + 1e-9)).real
    y, x = np.unravel_index(r.argmax(), r.shape)
    w = r.shape[1]
    lo, c, hi = r[y, (x - 1) % w], r[y, x], r[y, (x + 1) % w]
    den = lo - 2 * c + hi
    xs = x + ((lo - hi) / (2 * den) if den else 0)
    return xs if xs < w / 2 else xs - w


def load(work):
    d = os.path.join(work, 'v111', 'shots', 'tos-bridge')
    tiles, pos, prev = {}, {}, {}
    for k in ('off', 'on'):
        tiles[k], pos[k] = [], [0.0]
        for i, pic in enumerate(y4m_frames(os.path.join(d, f'{k}.y4m'))):
            if i < FIRST:
                continue
            if i >= FIRST + TILES:
                break
            reg = pic[0][100:500, 1100:1900].astype(np.float32)
            if k in prev:
                pos[k].append(pos[k][-1] + shift(prev[k], reg))
            prev[k] = reg
            if FIRST <= i < FIRST + TILES:
                tiles[k].append((rgb(pic).crop((1318, 300, 1318 + 136, 300 + 330)), pic[0][::4, ::4].copy()))
    return tiles, pos


def motion_card(work, out):
    tiles, pos = load(work)
    w, h = 1600, 900
    im = g.canvas(w, h, (60, 52, 34), (0.8, 0.2), 0.18)
    d = ImageDraw.Draw(im)
    pg.feature_head(im, d, 'V7 PLAYER PREMIUM', 'Motion Smoothing',
                    'Ten refreshes of a 60 Hz TV: 1/6 of a second of a 24 FPS film')
    x0, tw, th, gap = 300, 112, 176, 10
    rows = [('off', 'Original', '24 FPS film'), ('on', 'V7 Motion', '60 FPS')]
    for r, (k, label, rate) in enumerate(rows):
        y = 256 + r * (th + 34)
        on = k == 'on'
        d.text((80, y + 30), label, font=g.font('semibold', 30), fill=g.GOLD[0] if on else g.TEXT)
        if on:
            d.text((80, y + 68), 'Smoothing', font=g.font('semibold', 30), fill=g.GOLD[0])
        d.text((80, y + (112 if on else 72)), rate, font=g.font('medium', 24), fill=g.MUTED)
        prev = None
        for i, (tile, key) in enumerate(tiles[k]):
            new = prev is None or not np.array_equal(key, prev)
            prev = key
            t = tile.resize((tw, th), Image.LANCZOS)
            if not new:
                t = Image.blend(Image.new('RGB', t.size, g.BG), t, 0.35)
            x = x0 + i * (tw + gap)
            pg.frame_box(im, t, (x, y), GOLD_LINE if (on and new) else ((150, 155, 163) if new else (50, 53, 60)), 8)
            # a fixed mark: the post moves past it smoothly or in jumps
            if not new:
                f = g.font('semibold', 17)
                tag = 'repeat'
                d.text((x + (tw - d.textlength(tag, font=f)) / 2, y + th // 2 - 10), tag, font=f, fill=g.MUTED)
    # where the picture is, refresh by refresh: one point under each tile
    cy0, ch = 690, 120
    n = len(pos['on'])
    top = max(max(pos['on']), max(pos['off']))
    d.text((80, cy0 + 6), 'Movement', font=g.font('semibold', 26), fill=g.TEXT)
    d.text((80, cy0 + 42), 'refresh by refresh', font=g.font('medium', 19), fill=g.MUTED)
    for i in range(n):
        x = x0 + i * (tw + gap) + tw // 2
        d.line((x, cy0, x, cy0 + ch), fill=(30, 32, 37), width=2)

    def pt(i, p):
        return x0 + i * (tw + gap) + tw // 2, cy0 + ch - p / top * ch
    off = [pt(i, p) for i, p in enumerate(pos['off'])]
    steps = [off[0]]
    for a, b in zip(off, off[1:]):
        steps += [(b[0], a[1]), b]
    d.line(steps, fill=SILVER_LINE, width=4)
    d.line([pt(i, p) for i, p in enumerate(pos['on'])], fill=GOLD_LINE, width=5)
    for i, p in enumerate(pos['on']):
        x, y = pt(i, p)
        d.ellipse((x - 6, y - 6, x + 6, y + 6), fill=GOLD_LINE)
    lx = x0 + n * (tw + gap) - 4
    d.text((lx - 300, cy0 + ch - 34), 'Original: jumps, then stands still', font=g.font('semibold', 19),
           fill=SILVER_LINE)
    d.text((x0 + 4, cy0 - 4), 'V7: moves a little on every refresh', font=g.font('semibold', 19), fill=g.GOLD[0])
    d.text((80, 832), f'Rendered on a PC by V7 Player 1.1.1’s own Motion Smoothing code; the PS4 draws the same frames '
                      f'on its graphics processor. Not a PS4 capture.', font=g.font('medium', 16), fill=FAINT)
    pg.credit(d, w, h, CREDIT_TOS)
    im.save(os.path.join(out, 'premium-motion-smoothing.png'), optimize=True)


BENEFITS = [
    ('Motion Smoothing', '24 FPS films at a fluid 50 or 60 FPS, up to 1080p'),
    ('Picture Restoration', 'Cleaner low-bitrate IPTV streams'),
    ('Dialogue Enhancement', 'Voices clearer over music and effects'),
    ('Night Mode', 'Quiet scenes lifted, loud ones tamed'),
]


def product(work, out, holiday):
    w, h = 1920, 1080
    im = g.canvas(w, h, (60, 52, 34), (0.75, 0.35), 0.20)
    # artwork: the right half of the frame from Tears of Steel (V7's output), fading into the page
    d0 = os.path.join(work, 'v111', 'shots', 'tos-bridge', 'on.y4m')
    for i, pic in enumerate(y4m_frames(d0)):
        if i == 300:
            still = rgb(pic)
            break
    still = pg.fill(still, 1100, h, (0.62, 0.5))
    pg.fade(im, still, w - 1100, width=0.62)
    d = ImageDraw.Draw(im)
    ic = g.icon(True, 140)
    im.paste(ic, (120, 100), ic)
    pg.tracked(d, (124, 282), 'V7 PLAYER', g.font('semibold', 30), g.GOLD[0], 8)
    g.gradient_text(im, (114, 322), 'Premium', g.font('display', 190), g.GOLD)
    d.text((122, 500), 'A better picture and sound on your PS4', font=g.font('semibold', 42), fill=g.TEXT)
    y = 572
    for name, benefit in BENEFITS:
        g.check(d, 126, y + 10, 28, g.GOLD[1])
        d.text((176, y), name, font=g.font('semibold', 36), fill=g.GOLD[0])
        d.text((176, y + 44), benefit, font=g.font('medium', 26), fill=g.TEXT)
        y += 86
    f = g.font('semibold', 28)
    if holiday:
        x = pg.pill(d, (122, 966), 'Holiday Launch Price  $4.99  through December 31, 2026', f)
        d.text((x + 20, 976), '$9.99 from January 1, 2027', font=g.font('medium', 24), fill=g.MUTED)
    else:
        x = pg.pill(d, (122, 966), '$9.99  one-time purchase', f)
        pg.pill(d, (x + 16, 966), 'Every Premium 1.x update included', f, gold=False)
    if holiday:
        d.text((122, 922), 'One-time purchase · every Premium 1.x update included', font=g.font('medium', 22),
               fill=g.TEXT)
    pg.credit(d, w, h, 'Artwork: ' + CREDIT_TOS + ' · picture by V7 Motion Smoothing', size=17)
    im.save(os.path.join(out, 'patreon-product-holiday.png' if holiday else 'patreon-product.png'), optimize=True)


def poster(work, out):
    """the showcase video's poster: the split frame with big 24 / 60"""
    w, h = 1920, 1080
    d0 = os.path.join(work, 'v111', 'shots', 'tos-bridge')
    pics = {}
    for k in ('off', 'on'):
        for i, pic in enumerate(y4m_frames(os.path.join(d0, f'{k}.y4m'))):
            if i == 182:
                pics[k] = rgb(pic)
                break
    frame = Image.new('RGB', (1920, 800))
    frame.paste(pics['off'].crop((0, 0, 960, 800)), (0, 0))
    frame.paste(pics['on'].crop((960, 0, 1920, 800)), (960, 0))
    im = g.canvas(w, h)
    im.paste(pg.fill(frame, w, h, (0.5, 0.5)), (0, 0))
    shade = Image.new('L', (w, h), 0)
    sd = ImageDraw.Draw(shade)
    sd.rectangle((0, 0, w, 330), fill=190)
    sd.rectangle((0, h - 230, w, h), fill=225)
    from PIL import ImageFilter
    shade = shade.filter(ImageFilter.GaussianBlur(70))
    im.paste(Image.new('RGB', (w, h), g.BG), (0, 0), shade)
    d = ImageDraw.Draw(im)
    d.rectangle((w // 2 - 3, 0, w // 2 + 3, h - 250), fill=GOLD_LINE)
    f = g.font('display', 260)
    g.gradient_text(im, (90, 50), '24', f, g.SILVER)
    g.gradient_text(im, (w // 2 + 90, 50), '60', f, g.GOLD)
    d.text((98, 280), 'FPS film', font=g.font('semibold', 52), fill=g.TEXT)
    d.text((w // 2 + 98, 280), 'FPS with V7 Premium', font=g.font('semibold', 52), fill=g.GOLD[0])
    ic = g.icon(True, 120)
    im.paste(ic, (90, h - 170), ic)
    d.text((236, h - 168), 'V7 Player Premium', font=g.font('semibold', 52), fill=g.TEXT)
    d.text((236, h - 104), 'Motion Smoothing · Picture Restoration · Dialogue Enhancement · Night Mode',
           font=g.font('medium', 32), fill=g.MUTED)
    pg.credit(d, w, h, CREDIT_TOS, size=17)
    im.save(os.path.join(out, 'patreon-video-poster.png'), optimize=True)
    # the README's version: a play button in the middle of the frame and how long the video is
    r = 120
    cx, cy = w // 2, 560
    halo = Image.new('L', (w, h), 0)
    ImageDraw.Draw(halo).ellipse((cx - r - 30, cy - r - 30, cx + r + 30, cy + r + 30), fill=150)
    halo = halo.filter(ImageFilter.GaussianBlur(40))
    im.paste(Image.new('RGB', (w, h), (0, 0, 0)), (0, 0), halo)
    d.ellipse((cx - r, cy - r, cx + r, cy + r), fill=(18, 16, 12), outline=g.GOLD[1], width=6)
    t = r * 0.42
    d.polygon([(cx - t * 0.8, cy - t), (cx - t * 0.8, cy + t), (cx + t * 1.05, cy)], fill=g.GOLD[0])
    lab = 'Watch: Premium in one minute'
    f = g.font('semibold', 40)
    tw = d.textlength(lab, font=f)
    d.rounded_rectangle((cx - tw / 2 - 30, cy + r + 34, cx + tw / 2 + 30, cy + r + 104), 35, fill=(18, 16, 12),
                        outline=(120, 96, 50), width=2)
    d.text((cx - tw / 2, cy + r + 44), lab, font=f, fill=g.TEXT)
    im.resize((1600, 900), Image.LANCZOS).save(os.path.join(out, 'video-premium-showcase.png'), optimize=True)


def block_edges(y, x0=0):
    """how much stronger the steps are on the 8-pixel block grid than between it (8-bit code values)"""
    y = y.astype(np.float32)
    dx = np.abs(np.diff(y, axis=1))
    mx = (np.arange(dx.shape[1]) + x0) % 8 == 7
    dy = np.abs(np.diff(y, axis=0))
    my = np.arange(dy.shape[0]) % 8 == 7
    return (dx[:, mx].mean() - dx[:, ~mx].mean() + dy[my].mean() - dy[~my].mean()) / 2


def restoration_card(work, out):
    d0 = os.path.join(work, 'v111', 'restore', 'm2market4')
    x, y, cw, ch = 736, 680, 234, 150   # dark wood beside lit stakes: the strongest blocking in the clip
    whole = None
    pics, score = {}, {}
    for k in ('off', 'on'):
        score[k] = []
        for i, pic in enumerate(y4m_frames(os.path.join(d0, f'full-{k}.y4m'))):
            if i >= 96:
                break
            score[k].append(block_edges(pic[0]))
            if i == 24:
                full = rgb(pic)
                pics[k] = full.crop((x, y, x + cw, y + ch))
                if k == 'off':
                    whole = full
    w, h = 1600, 900
    im = g.canvas(w, h, (60, 52, 34), (0.8, 0.2), 0.18)
    d = ImageDraw.Draw(im)
    pg.feature_head(im, d, 'V7 PLAYER PREMIUM', 'Picture Restoration',
                    'Blocky, banded streams cleaned up, detail kept')
    # where the zoom comes from
    tw, th = 320, 180
    thumb = whole.resize((tw, th), Image.LANCZOS)
    td = ImageDraw.Draw(thumb)
    sx = tw / whole.width
    td.rectangle((x * sx, y * sx, (x + cw) * sx, (y + ch) * sx), outline=g.GOLD[0], width=2)
    pg.frame_box(im, thumb, (w - 80 - tw, 34))
    f = g.font('medium', 17)
    d.text((w - 80 - tw, 34 + th + 10), 'Gold box: the part zoomed below', font=f, fill=g.MUTED)
    pw, ph = cw * 3, ch * 3
    for c, (k, tag) in enumerate([('off', 'Stream as received'), ('on', 'V7 Picture Restoration')]):
        px = 80 + c * (pw + 36)
        pg.frame_box(im, pics[k].resize((pw, ph), Image.NEAREST), (px, 262),
                     (150, 120, 60) if k == 'on' else (60, 63, 70))
        pg.pill(d, (px + 16, 278), tag, g.font('semibold', 20), gold=(k == 'on'))
    a, b = float(np.mean(score['off'])), float(np.mean(score['on']))
    y0 = 742
    d.text((80, y0), 'Block edges, whole picture', font=g.font('semibold', 26), fill=g.TEXT)
    d.text((80, y0 + 36), f'{a:.2f}', font=g.font('semibold', 38), fill=(150, 155, 163))
    d.text((80 + 92, y0 + 40), '→', font=g.font('semibold', 34), fill=g.MUTED)
    d.text((80 + 136, y0 + 36), f'{b:.2f}', font=g.font('semibold', 38), fill=g.GOLD[0])
    d.text((80 + 236, y0 + 50), f'{round(100 * (1 - b / a))} % less, measured over 96 frames',
           font=g.font('medium', 22), fill=g.MUTED)
    d.text((818, y0 + 4), 'Look at the dark wood on the right: the square', font=g.font('medium', 22), fill=g.TEXT)
    d.text((818, y0 + 34), 'blocks are smoothed away, while the edges, colour', font=g.font('medium', 22),
           fill=g.TEXT)
    d.text((818, y0 + 64), 'and brightness stay as they are.', font=g.font('medium', 22), fill=g.TEXT)
    d.text((80, 842), '3× zoom (pixels repeated) of Sintel as a 4 Mbit/s MPEG-2 stream, like a crowded DVB / IPTV '
                      'channel. Restored by V7 Player 1.1.1’s own code on a PC; the PS4 draws the same pixels.',
           font=g.font('medium', 15), fill=FAINT)
    pg.credit(d, w, h, pg.CREDIT_SINTEL)
    im.save(os.path.join(out, 'premium-picture-restoration.png'), optimize=True)


def main():
    work, out = sys.argv[1], sys.argv[2]
    os.makedirs(out, exist_ok=True)
    motion_card(work, out)
    product(work, out, True)
    product(work, out, False)
    poster(work, out)
    restoration_card(work, out)
    for n in sorted(os.listdir(out)):
        print(n)


if __name__ == '__main__':
    main()
