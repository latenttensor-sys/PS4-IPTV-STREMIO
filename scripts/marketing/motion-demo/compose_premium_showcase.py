#!/usr/bin/env python3
"""V7 Player Premium showcase (1.1.x): the four Premium features in about a minute, with clear before / after.

Usage: compose_premium_showcase.py <workdir> <outdir> [full|motion]

  full    V7-Premium-Showcase-1080p60.mp4: Motion Smoothing, Picture Restoration, Dialogue Enhancement, Night Mode
  motion  V7-Premium-Motion-Smoothing-1080p60.mp4: the Motion Smoothing part alone (no sound needed)

Needs (all made by the steps in README.md, nothing is invented here):
  <workdir>/v111/shots/<name>/{off,on}.y4m  render_shots.sh with shots-1.1.txt and the renderer built from the 1.1.1
                                            source (V7 Player's own engine; off = what a 59.94 Hz TV shows without it)
  <workdir>/v111/restore/m2market/full-{off,on}.y4m  an 8 Mbit/s MPEG-2 encode (older DVB / IPTV, no deblocking;
                                            as tests/v7-ng18/make_encodes.sh) of Sintel 4:16, 4 s, restoration off / on
                                            (v7_motion_render <clip.y4m> <dir> off 1)
  <workdir>/audio/{dlg,night}-video.mkv, {dlg,night}-clip-{off,on}.wav, dlg-clip-51.wav  (see README.md, audio)

Every panel is the engine's own output, copied in YUV 4:2:0 without scaling (Picture Restoration: 4x by pixel
repetition, so no smoothing is added). Slow motion repeats each 59.94 Hz refresh twice: it slows the film, it never
makes pictures. The voice / music meters use the clip's 5.1 channels with the downmix levels of audio_fx plan(6)
(centre 0.707 off, 1.189 on; surrounds 0.707 off, 0.5 on). Sound is left as the chain makes it.
Needs Pillow and NumPy, and fonts / icons from ../make_launch_graphics.py."""
import os
import subprocess
import sys
from collections import deque

import numpy as np

sys.path.insert(0, os.path.join(os.path.dirname(__file__), '..'))
import make_launch_graphics as g  # noqa: E402
from PIL import Image, ImageDraw  # noqa: E402

W, H = 1920, 1080
RATE = (60000, 1001)
SR = 48000
FAINT = (118, 123, 131)
GOLD_BAR = (214, 178, 102)
SILVER_BAR = (150, 160, 176)
TRACK = (30, 32, 37)
FILM_Y = 200
ENGINE = 'V7 Player 1.1.1'
CREDIT = {
    'tos': 'Tears of Steel © 2012 Blender Foundation · mango.blender.org · CC BY 3.0',
    'sintel': 'Sintel © 2010 Blender Foundation · durian.blender.org · CC BY 3.0',
    'bbb': 'Big Buck Bunny © 2008 Blender Foundation · peach.blender.org · CC BY 3.0',
}
FEATURES = ['Motion Smoothing', 'Picture Restoration', 'Dialogue Enhancement', 'Night Mode']


# ---------------------------------------------------------------- pictures in YUV 4:2:0 (BT.709, limited range)

def to_yuv(rgb):
    """H x W x 3 uint8 RGB -> (Y, U, V) planes as float32 (U, V at half size)"""
    f = rgb.astype(np.float32)
    r, gg, b = f[..., 0], f[..., 1], f[..., 2]
    y = 16 + (0.2126 * r + 0.7152 * gg + 0.0722 * b) * 219 / 255
    u = 128 + (-0.1146 * r - 0.3854 * gg + 0.5 * b) * 224 / 255
    v = 128 + (0.5 * r - 0.4542 * gg - 0.0458 * b) * 224 / 255

    def half(p):
        return (p[0::2, 0::2] + p[1::2, 0::2] + p[0::2, 1::2] + p[1::2, 1::2]) / 4
    return y, half(u), half(v)


class Sprite:
    """an RGBA picture ready to blend into a YUV frame at an even position"""

    def __init__(self, im):
        im = im.convert('RGBA')
        w, h = im.size
        if w % 2 or h % 2:
            pad = Image.new('RGBA', (w + w % 2, h + h % 2), (0, 0, 0, 0))
            pad.paste(im, (0, 0))
            im = pad
        a = np.asarray(im)
        self.y, self.u, self.v = to_yuv(a[..., :3])
        al = a[..., 3].astype(np.float32) / 255
        self.a = al
        self.ah = (al[0::2, 0::2] + al[1::2, 0::2] + al[0::2, 1::2] + al[1::2, 1::2]) / 4
        self.w, self.h = im.size

    def blend(self, fr, x, y):
        x, y = x - x % 2, y - y % 2
        Y, U, V = fr
        sy = Y[y:y + self.h, x:x + self.w]
        sy[:] = (sy * (1 - self.a) + self.y * self.a).astype(np.uint8)
        hx, hy = x // 2, y // 2
        for P, s in ((U, self.u), (V, self.v)):
            sp = P[hy:hy + self.h // 2, hx:hx + self.w // 2]
            sp[:] = (sp * (1 - self.ah) + s * self.ah).astype(np.uint8)


def background(rgb_im):
    y, u, v = to_yuv(np.asarray(rgb_im.convert('RGB')))
    return tuple(np.clip(np.rint(p), 0, 255).astype(np.uint8) for p in (y, u, v))


def copy_frame(fr):
    return tuple(p.copy() for p in fr)


def paste(fr, pic, x, y):
    """pic: (Y, U, V) uint8 planes; x, y even"""
    for i, p in enumerate(pic):
        s = 1 if i == 0 else 2
        fr[i][y // s:y // s + p.shape[0], x // s:x // s + p.shape[1]] = p


def crop(pic, x, y, w, h):
    return (pic[0][y:y + h, x:x + w], pic[1][y // 2:(y + h) // 2, x // 2:(x + w) // 2],
            pic[2][y // 2:(y + h) // 2, x // 2:(x + w) // 2])


def zoom(pic, k):
    return tuple(np.repeat(np.repeat(p, k, 0), k, 1) for p in pic)


def y4m_frames(path):
    with open(path, 'rb') as f:
        head = f.readline().split()
        w = int(next(t for t in head if t.startswith(b'W'))[1:])
        h = int(next(t for t in head if t.startswith(b'H'))[1:])
        n = w * h
        while True:
            tag = f.readline()
            if not tag.startswith(b'FRAME'):
                return
            b = f.read(n * 3 // 2)
            if len(b) < n * 3 // 2:
                return
            a = np.frombuffer(b, np.uint8)
            yield (a[:n].reshape(h, w), a[n:n + n // 4].reshape(h // 2, w // 2),
                   a[n + n // 4:].reshape(h // 2, w // 2))


def video_frames(path, start, seconds, w, h, vf):
    """the film's own pictures (24 fps), scaled for an audio panel"""
    out = subprocess.run(['ffmpeg', '-nostdin', '-v', 'error', '-ss', str(start), '-i', path, '-t', str(seconds),
                          '-vf', f'{vf},scale={w}:{h}:flags=lanczos:out_color_matrix=bt709:out_range=tv',
                          '-pix_fmt', 'yuv420p', '-f', 'rawvideo', '-'], capture_output=True, check=True).stdout
    n = w * h
    fs = n * 3 // 2
    pics = []
    for i in range(len(out) // fs):
        a = np.frombuffer(out[i * fs:(i + 1) * fs], np.uint8)
        pics.append((a[:n].reshape(h, w), a[n:n + n // 4].reshape(h // 2, w // 2),
                     a[n + n // 4:].reshape(h // 2, w // 2)))
    return pics


def read_audio(path, ch):
    b = subprocess.run(['ffmpeg', '-nostdin', '-v', 'error', '-i', path, '-f', 'f32le', '-ac', str(ch), '-ar', str(SR),
                        '-'], capture_output=True, check=True).stdout
    return np.frombuffer(b, np.float32).reshape(-1, ch)


# ---------------------------------------------------------------- drawing

def tracked(d, xy, text, fnt, fill, spacing):
    x, y = xy
    for ch in text:
        d.text((x, y), ch, font=fnt, fill=fill)
        x += d.textlength(ch, font=fnt) + spacing
    return x


def pill_sprite(text, size=28, on=True, dot=False):
    f = g.font('semibold', size)
    tmp = ImageDraw.Draw(Image.new('RGBA', (1, 1)))
    tw = tmp.textlength(text, font=f)
    pad = size
    extra = size if dot else 0
    hh = size + 26
    im = Image.new('RGBA', (int(tw + 2 * pad + extra) + 4, hh + 4), (0, 0, 0, 0))
    d = ImageDraw.Draw(im)
    d.rounded_rectangle((1, 1, im.width - 2, hh + 1), hh // 2, fill=(22, 19, 12, 232) if on else (18, 20, 24, 232),
                        outline=g.GOLD[1] if on else (96, 100, 108), width=3)
    if dot:
        r = size // 4
        cy = 1 + hh // 2
        d.ellipse((pad - 2, cy - r, pad - 2 + 2 * r, cy + r), fill=g.GOLD[1] if on else (150, 155, 163))
    d.text((pad + extra, 13), text, font=f, fill=g.GOLD[0] if on else g.TEXT)
    return Sprite(im)


def chrome(feature, title, note, credit):
    """the page around the pictures: feature chips, the title, the footnote"""
    im = g.canvas(W, H, (52, 45, 30), (0.85, 0.0), 0.16)
    d = ImageDraw.Draw(im)
    tracked(d, (96, 52), 'V7 PLAYER PREMIUM', g.font('semibold', 22), g.GOLD[0], 6)
    g.gradient_text(im, (92, 84), title, g.font('display', 80), g.SILVER)
    # the four features, the current one in gold
    f = g.font('semibold', 20)
    x = W - 96
    for i, name in reversed(list(enumerate(FEATURES))):
        tw = d.textlength(name, font=f)
        x -= tw + 36
        cur = i == feature
        d.rounded_rectangle((x, 50, x + tw + 36, 88), 19, fill=(34, 28, 16) if cur else (16, 17, 20),
                            outline=g.GOLD[1] if cur else (46, 49, 55), width=2)
        d.text((x + 18, 58), name, font=f, fill=g.GOLD[0] if cur else (128, 133, 141))
        x -= 12
    d.text((96, 1022), note, font=g.font('medium', 17), fill=FAINT)
    cw = d.textlength(credit, font=g.font('medium', 17))
    d.text((W - 96 - cw, 1046), credit, font=g.font('medium', 17), fill=FAINT)
    return background(im)


def text_sprite(text, size, kind='semibold', fill=None, w=None):
    f = g.font(kind, size)
    tmp = ImageDraw.Draw(Image.new('RGBA', (1, 1)))
    tw = int(tmp.textlength(text, font=f)) + 4
    im = Image.new('RGBA', (w or tw, int(size * 1.4)), (0, 0, 0, 0))
    ImageDraw.Draw(im).text((0, 0), text, font=f, fill=fill or g.TEXT)
    return Sprite(im)


def card(lines, icon_size=150):
    im = g.canvas(W, H, (60, 52, 36), (0.5, 0.45), 0.30)
    d = ImageDraw.Draw(im)
    ic = g.icon(True, icon_size)
    im.paste(ic, ((W - icon_size) // 2, 220), ic)
    y = 220 + icon_size + 60
    for text, size, kind, colour in lines:
        f = g.font(kind, size)
        x = (W - d.textlength(text, font=f)) // 2
        if colour == 'silver':
            g.gradient_text(im, (x, y), text, f, g.SILVER)
        elif colour == 'gold':
            g.gradient_text(im, (x, y), text, f, g.GOLD)
        else:
            d.text((x, y), text, font=f, fill=colour)
        y += int(size * (0.8 if kind == 'display' else 1.0)) + 30
    return background(im)


def bar_sprite(w, h, frac, colour):
    im = Image.new('RGBA', (w, h), (0, 0, 0, 0))
    d = ImageDraw.Draw(im)
    d.rounded_rectangle((0, 0, w - 1, h - 1), h // 2, fill=TRACK)
    fw = int(max(0.0, min(1.0, frac)) * (w - 1))
    if fw > h:
        d.rounded_rectangle((0, 0, fw, h - 1), h // 2, fill=colour)
    return im


# ---------------------------------------------------------------- the film

class Film:
    def __init__(self, path, motion_only):
        self.path = path
        self.n = 0
        self.audio = []          # (start frame, float32 stereo samples)
        self.motion_only = motion_only
        self.p = subprocess.Popen(
            ['ffmpeg', '-nostdin', '-v', 'error', '-y', '-f', 'rawvideo', '-pix_fmt', 'yuv420p', '-s', f'{W}x{H}',
             '-r', f'{RATE[0]}/{RATE[1]}', '-color_range', 'tv', '-colorspace', 'bt709', '-color_primaries', 'bt709',
             '-color_trc', 'bt709', '-i', '-', '-c:v', 'libx264', '-preset', 'slow', '-crf', '14', '-profile:v', 'high',
             '-pix_fmt', 'yuv420p', '-g', '60', '-bf', '2', '-x264-params', 'keyint_min=60:scenecut=0',
             '-color_range', 'tv', '-colorspace', 'bt709', '-color_primaries', 'bt709', '-color_trc', 'bt709',
             '-an', '-video_track_timescale', '60000', path + '.video.mp4'], stdin=subprocess.PIPE)

    def put(self, fr, fade=1.0):
        if fade < 1.0:
            fr = (np.rint(16 + (fr[0].astype(np.float32) - 16) * fade).astype(np.uint8),
                  np.rint(128 + (fr[1].astype(np.float32) - 128) * fade).astype(np.uint8),
                  np.rint(128 + (fr[2].astype(np.float32) - 128) * fade).astype(np.uint8))
        for p in fr:
            self.p.stdin.write(np.ascontiguousarray(p).tobytes())
        self.n += 1

    def sound(self, samples):
        """samples start with the next frame"""
        self.audio.append((self.n, samples))

    def close(self):
        self.p.stdin.close()
        if self.p.wait() != 0:
            sys.exit('video encode failed')
        total = int(round(self.n * RATE[1] / RATE[0] * SR))
        mix = np.zeros((total, 2), np.float32)
        for f0, s in self.audio:
            a = int(round(f0 * RATE[1] / RATE[0] * SR))
            s = s[:max(0, total - a)].copy()
            k = min(240, len(s) // 2)          # 5 ms in / out: no clicks at the cuts
            if k:
                ramp = np.linspace(0, 1, k, dtype=np.float32)[:, None]
                s[:k] *= ramp
                s[-k:] *= ramp[::-1]
            mix[a:a + len(s)] += s
        wav = self.path + '.audio.wav'
        subprocess.run(['ffmpeg', '-nostdin', '-v', 'error', '-y', '-f', 'f32le', '-ar', str(SR), '-ac', '2', '-i', '-',
                        '-c:a', 'pcm_f32le', wav], input=mix.tobytes(), check=True)
        subprocess.run(['ffmpeg', '-nostdin', '-v', 'error', '-y', '-i', self.path + '.video.mp4', '-i', wav,
                        '-map', '0:v', '-map', '1:a', '-c:v', 'copy', '-c:a', 'aac', '-b:a', '256k',
                        '-video_track_timescale', '60000', '-movflags', '+faststart', self.path], check=True)
        os.remove(self.path + '.video.mp4')
        os.remove(wav)


# ---------------------------------------------------------------- sections

def intro(film, frames=150):
    bg = card([('V7 Player Premium', 130, 'display', 'gold'),
               ('Smoother motion · cleaner pictures · clearer sound', 40, 'medium', g.TEXT),
               ('Real before and after, made with V7 Player’s own code', 28, 'medium', g.MUTED)])
    for i in range(frames):
        film.put(bg, min(1.0, (i + 1) / 15, (frames - i) / 8))


def split_shot(film, bg, shot, label_l, label_r, first=0, count=None, top=0):
    """real time: left half = 24 FPS (off), right half = V7 Motion Smoothing (on), the film's full width"""
    offs = y4m_frames(os.path.join(shot, 'off.y4m'))
    ons = y4m_frames(os.path.join(shot, 'on.y4m'))
    k = 0
    for a, b in zip(offs, ons):
        if k < first:
            k += 1
            continue
        if count is not None and k >= first + count:
            break
        k += 1
        fr = copy_frame(bg)
        a = crop(a, 0, top, W, 800)
        b = crop(b, 0, top, W, 800)
        paste(fr, crop(a, 0, 0, W // 2, 800), 0, FILM_Y)
        paste(fr, crop(b, W // 2, 0, W // 2, 800), W // 2, FILM_Y)
        fr[0][FILM_Y:FILM_Y + 800, W // 2 - 2:W // 2 + 2] = 200
        fr[1][FILM_Y // 2:(FILM_Y + 800) // 2, W // 4 - 1:W // 4 + 1] = 108
        fr[2][FILM_Y // 2:(FILM_Y + 800) // 2, W // 4 - 1:W // 4 + 1] = 140
        label_l.blend(fr, 28, FILM_Y + 24)
        label_r.blend(fr, W - 28 - label_r.w, FILM_Y + 24)
        film.put(fr)


def slow_shot(film, bg, shot, x, y, first, count, labels):
    """half speed, side by side: every 59.94 Hz refresh shown twice; the strip lights up for each new picture"""
    pw, ph, py = 936, 600, 216
    cells = 30
    hist_l, hist_r = deque([False] * cells, cells), deque([False] * cells, cells)
    prev_l = prev_r = None
    offs = y4m_frames(os.path.join(shot, 'off.y4m'))
    ons = y4m_frames(os.path.join(shot, 'on.y4m'))
    on_cell = Image.new('RGBA', (24, 36))
    ImageDraw.Draw(on_cell).rounded_rectangle((0, 0, 23, 35), 5, fill=GOLD_BAR)
    off_cell = Image.new('RGBA', (24, 36))
    ImageDraw.Draw(off_cell).rounded_rectangle((0, 0, 23, 35), 5, fill=TRACK)
    rep_cell = Image.new('RGBA', (24, 36))
    ImageDraw.Draw(rep_cell).rounded_rectangle((0, 0, 23, 35), 5, outline=(70, 74, 82), width=2)
    for k, (a, b) in enumerate(zip(offs, ons)):
        if k < first:
            prev_l, prev_r = a[0][::8, ::8].copy(), b[0][::8, ::8].copy()
            continue
        if k >= first + count:
            break
        sa, sb = a[0][::8, ::8], b[0][::8, ::8]
        hist_l.append(prev_l is None or not np.array_equal(sa, prev_l))
        hist_r.append(prev_r is None or not np.array_equal(sb, prev_r))
        prev_l, prev_r = sa.copy(), sb.copy()
        fr = copy_frame(bg)
        paste(fr, crop(a, x, y, pw, ph), 24, py)
        paste(fr, crop(b, x, y, pw, ph), 960, py)
        labels[0].blend(fr, 44, py + 20)
        labels[1].blend(fr, 980, py + 20)
        strip = Image.new('RGBA', (W, 40), (0, 0, 0, 0))
        for side, hist, x0 in ((0, hist_l, 24), (1, hist_r, 960)):
            for i, new in enumerate(hist):
                strip.paste(on_cell if new else rep_cell, (x0 + i * 31 + 3, 2))
        s = Sprite(strip)
        for _ in range(2):
            f2 = copy_frame(fr)
            s.blend(f2, 0, 872)
            film.put(f2)


def restoration(film, work):
    d = os.path.join(work, 'v111', 'restore', 'm2market')
    bg = chrome(1, 'Blocky streams, cleaned up',
                f'4× zoom (pixels repeated) of an 8 Mbit/s MPEG-2 stream, as older DVB / IPTV channels send. Restored by '
                f'{ENGINE}’s own code on a PC; the PS4 draws the same pixels.', CREDIT['sintel'])
    tl = Sprite(pill_img('Stream as received', False))
    tr = Sprite(pill_img('V7 Picture Restoration', True))
    cap = text_sprite('Look at the square blocks along the edges: smoothed away, while the detail stays.',
                      28, 'semibold', g.TEXT)
    offs = list(y4m_frames(os.path.join(d, 'full-off.y4m')))[:96]
    ons = list(y4m_frames(os.path.join(d, 'full-on.y4m')))[:96]
    x, y, w, h = 192, 520, 234, 150
    frames = 300
    for i in range(frames):
        k = min(len(offs) - 1, int(i * RATE[1] / RATE[0] * 24))
        fr = copy_frame(bg)
        paste(fr, zoom(crop(offs[k], x, y, w, h), 4), 24, 216)
        paste(fr, zoom(crop(ons[k], x, y, w, h), 4), 960, 216)
        tl.blend(fr, 44, 236)
        tr.blend(fr, 980, 236)
        cap.blend(fr, 96, 860)
        film.put(fr)


def pill_img(text, on, size=28):
    f = g.font('semibold', size)
    tw = ImageDraw.Draw(Image.new('RGBA', (1, 1))).textlength(text, font=f)
    hh = size + 26
    im = Image.new('RGBA', (int(tw + 2 * size) + 4, hh + 4), (0, 0, 0, 0))
    d = ImageDraw.Draw(im)
    d.rounded_rectangle((1, 1, im.width - 2, hh + 1), hh // 2, fill=(22, 19, 12, 232) if on else (18, 20, 24, 232),
                        outline=g.GOLD[1] if on else (96, 100, 108), width=3)
    d.text((size, 13), text, font=f, fill=g.GOLD[0] if on else g.TEXT)
    return im


def rms_db(x, centre, win):
    a = max(0, centre - win // 2)
    seg = x[a:a + win]
    if len(seg) == 0:
        return -90.0
    return float(20 * np.log10(np.sqrt(np.mean(seg.astype(np.float64) ** 2)) + 1e-9))


AUDIO_W, AUDIO_H, AUDIO_X = 1440, 600, 240


def dialogue(film, work, start=3.0, seconds=5.0):
    a = os.path.join(work, 'audio')
    pics = video_frames(os.path.join(a, 'dlg-video.mkv'), start, seconds + 0.2, AUDIO_W, AUDIO_H,
                        'crop=1920:800:0:9')
    five = read_audio(os.path.join(a, 'dlg-clip-51.wav'), 6)
    i0, n = int(start * SR), int(seconds * SR)
    fl, fr_, fc, lfe, sl, sr = (five[i0:i0 + n, c] for c in range(6))
    note = (f'Sound through {ENGINE}’s own audio chain (5.1 mixed to stereo), run with FFmpeg on a PC; levels not '
            f'adjusted. Meters: the clip’s centre channel (voice) and the other channels, at the same mix levels.')
    def gap_db(on):
        cl, sv = (1.189207, 0.5) if on else (0.707107, 0.707107)
        v = np.sqrt(np.mean((fc * cl).astype(np.float64) ** 2))
        r = np.sqrt(np.mean(((fl + sv * sl) ** 2 + (fr_ + sv * sr) ** 2).astype(np.float64) / 2))
        return 20 * np.log10(v / r)
    g_off, g_on = gap_db(False), gap_db(True)
    for on in (False, True):
        bg = chrome(2, 'Voices you can follow', note, CREDIT['sintel'])
        gap = text_sprite((f'Voice above music and effects: {g_on:+.1f} dB  ({g_on - g_off:+.1f} dB)' if on else
                           f'Voice above music and effects: {g_off:+.1f} dB'), 28, 'semibold',
                          g.GOLD[0] if on else g.MUTED)
        cl, sv = (1.189207, 0.5) if on else (0.707107, 0.707107)
        voice = fc * cl
        rest = np.stack([fl + sv * sl, fr_ + sv * sr], 1)
        rest = np.sqrt((rest ** 2).mean(1))
        state = pill_img('Dialogue Enhancement  ON' if on else 'Dialogue Enhancement  OFF', on, 32)
        st = Sprite(state)
        out = read_audio(os.path.join(a, f'dlg-clip-{"on" if on else "off"}.wav'), 2)[i0:i0 + n]
        film.sound(out)
        frames = int(seconds * RATE[0] / RATE[1])
        lab_v = text_sprite('Voice', 26, 'semibold', g.GOLD[0] if on else g.TEXT)
        lab_m = text_sprite('Music and effects', 26, 'semibold', g.TEXT)
        for i in range(frames):
            t = i * RATE[1] / RATE[0]
            fr = copy_frame(bg)
            paste(fr, pics[min(len(pics) - 1, int(t * 24))], AUDIO_X, FILM_Y + 16)
            st.blend(fr, AUDIO_X + 24, FILM_Y + 40)
            c = int(t * SR)
            v_db = rms_db(voice, c, SR // 4)
            m_db = rms_db(rest, c, SR // 4)
            meters = Image.new('RGBA', (AUDIO_W, 80), (0, 0, 0, 0))
            meters.paste(bar_sprite(560, 22, (v_db + 50) / 42, GOLD_BAR if on else SILVER_BAR), (260, 8))
            meters.paste(bar_sprite(560, 22, (m_db + 50) / 42, SILVER_BAR), (260, 48))
            Sprite(meters).blend(fr, AUDIO_X, 840)
            lab_v.blend(fr, AUDIO_X, 840)
            lab_m.blend(fr, AUDIO_X - 0, 880)
            gap.blend(fr, AUDIO_X + 880, 858)
            film.put(fr)


def night(film, work):
    a = os.path.join(work, 'audio')
    note = (f'Sound through {ENGINE}’s own audio chain (5.1 mixed to stereo), run with FFmpeg on a PC; levels not '
            f'adjusted. Meter: momentary loudness (EBU R128, 400 ms).')
    parts = [(1.5, 'A quiet scene', 'Quiet parts come up, so you can keep the volume low'),
             (14.5, 'The chase', 'Loud parts are held back, so nobody wakes up')]
    sounds = {k: read_audio(os.path.join(a, f'night-clip-{k}.wav'), 2) for k in ('off', 'on')}
    for start, what, cap in parts:
        pics = video_frames(os.path.join(a, 'night-video.mkv'), start, 3.2, AUDIO_W, AUDIO_H, 'crop=1920:800:0:9')
        for on in (False, True):
            k = 'on' if on else 'off'
            bg = chrome(3, 'Keep it low, still hear everything', note, CREDIT['sintel'])
            st = Sprite(pill_img(f'Night Mode  {"ON" if on else "OFF"}', on, 32))
            wt = Sprite(pill_img(what, False, 24))
            capt = text_sprite(cap, 28, 'semibold', g.GOLD[0] if on else g.TEXT)
            i0, n = int(start * SR), int(3.0 * SR)
            out = sounds[k][i0:i0 + n]
            film.sound(out)
            mono = np.sqrt((out ** 2).mean(1))
            frames = int(3.0 * RATE[0] / RATE[1])
            for i in range(frames):
                t = i * RATE[1] / RATE[0]
                fr = copy_frame(bg)
                paste(fr, pics[min(len(pics) - 1, int(t * 24))], AUDIO_X, FILM_Y + 16)
                st.blend(fr, AUDIO_X + 24, FILM_Y + 40)
                wt.blend(fr, AUDIO_X + AUDIO_W - 24 - wt.w, FILM_Y + 44)
                db = rms_db(mono, int(t * SR), int(0.4 * SR)) - 0.7   # stereo RMS -> about LUFS for this mix
                meter = Image.new('RGBA', (AUDIO_W, 40), (0, 0, 0, 0))
                meter.paste(bar_sprite(900, 26, (db + 50) / 42, GOLD_BAR if on else SILVER_BAR), (180, 6))
                Sprite(meter).blend(fr, AUDIO_X, 842)
                text_sprite('Loudness', 26, 'semibold', g.TEXT).blend(fr, AUDIO_X, 842)
                text_sprite(f'{db:.0f} LUFS', 26, 'semibold', g.GOLD[0] if on else g.MUTED).blend(
                    fr, AUDIO_X + 1110, 842)
                capt.blend(fr, AUDIO_X, 900)
                film.put(fr)


def motion(film, work, short):
    s = os.path.join(work, 'v111', 'shots')
    note = (f'Rendered on a PC by {ENGINE}’s own Motion Smoothing code; the PS4 draws the same frames on its graphics '
            f'processor. Not a recording of a PS4.')
    left = pill_sprite('24 FPS  ·  Original', 28, False)
    right = pill_sprite('60 FPS  ·  V7 Motion Smoothing', 28, True)
    bg = chrome(0, 'Same film, same moment', note + ' Left half: the film as a 60 Hz TV shows it. Right half: V7.',
                CREDIT['tos'])
    split_shot(film, bg, os.path.join(s, 'tos-bridge'), left, right)
    labels = (pill_sprite('24 FPS', 28, False), pill_sprite('60 FPS  ·  V7', 28, True))
    bg = chrome(0, 'Half speed: every new picture lights up', note + ' Slowed by showing each refresh twice.',
                CREDIT['tos'])
    cap_l = text_sprite('Original: each film frame repeats 2-3 times (gaps)', 24, 'semibold', g.MUTED)
    cap_r = text_sprite('V7: a new picture on every refresh', 24, 'semibold', g.GOLD[0])
    for name, x, y, first, count, credit in (('tos-bridge', 560, 100, 60, 150, 'tos'),
                                             ('sintel-market', 492, 109, 0, 132, 'sintel')):
        bg = chrome(0, 'Half speed: every new picture lights up', note + ' Slowed by showing each refresh twice.',
                    CREDIT[credit])
        bg = copy_frame(bg)
        cap_l.blend(bg, 24, 930)
        cap_r.blend(bg, 960, 930)
        slow_shot(film, bg, os.path.join(s, name), x, y, first, count, labels)
    if short:
        return
    for name, credit, first, count, top in (('tos-scope', 'tos', 60, 180, 0), ('bbb-grass', 'bbb', 0, 120, 140),
                                            ('bbb-credits', 'bbb', 0, 180, 140)):
        bg = chrome(0, 'Real speed: watch the edges and the text', note, CREDIT[credit])
        split_shot(film, bg, os.path.join(s, name), left, right, first, count, top)


def outro(film, frames=270):
    bg = card([('V7 Player Premium', 120, 'display', 'gold'),
               ('Motion Smoothing  ·  Picture Restoration  ·  Dialogue Enhancement  ·  Night Mode', 34, 'medium',
                g.TEXT),
               ('One-time purchase on Patreon  ·  every Premium 1.x update included', 34, 'semibold', g.GOLD[0]),
               ('V7 Player Lite is free on GitHub', 28, 'medium', g.MUTED),
               ('Films: Tears of Steel, Sintel, Big Buck Bunny © Blender Foundation, CC BY 3.0. '
                'V7 Player is not affiliated with the Blender Foundation or Sony.', 20, 'medium', FAINT)])
    for i in range(frames):
        film.put(bg, min(1.0, (i + 1) / 8, (frames - i) / 20))


def main():
    work, out = sys.argv[1], sys.argv[2]
    kind = sys.argv[3] if len(sys.argv) > 3 else 'full'
    os.makedirs(out, exist_ok=True)
    name = 'V7-Premium-Showcase-1080p60.mp4' if kind == 'full' else 'V7-Premium-Motion-Smoothing-1080p60.mp4'
    film = Film(os.path.join(out, name), kind == 'motion')
    intro(film, 150 if kind == 'full' else 110)
    motion(film, work, kind == 'motion')
    if kind == 'full':
        restoration(film, work)
        dialogue(film, work)
        night(film, work)
    outro(film, 270 if kind == 'full' else 200)
    film.close()
    print(os.path.join(out, name), film.n, 'frames')


if __name__ == '__main__':
    main()
