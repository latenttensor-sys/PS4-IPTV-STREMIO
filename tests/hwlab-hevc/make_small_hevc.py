#!/usr/bin/env python3
"""NEXT4 §2: the HEVC lab's small cases (before 1080p / 4K): HEVC Main 640x360 and 1280x720, 24 fps, 48 frames each,
made exactly as tests/hwdec-suite-1/make_assets.py makes its HEVC fixtures (same Sintel excerpt, same x265 settings,
Annex B with an AUD per picture, one SHA-256 per decoded picture from FFmpeg's own decoder as the PC reference).
Suite 1's assets and manifest are not touched: the fixtures and their packet tables go to tests/hwlab-hevc/assets/
(small_assets.json), and patch_suite.py adds them to the lab's own copy of suite_assets.h.
Run once on the PC (needs ffmpeg/ffprobe with libx265); the results are kept, a rerun only checks them.
usage: make_small_hevc.py"""
import hashlib, json, re, subprocess, sys
from pathlib import Path

here = Path(__file__).resolve().parent
repo = here.parents[1]
assets = here / 'assets'
work = repo / 'build/hwlab-hevc-small-assets'
source = repo / 'build/hwdec-investigation-20261128/standalone-hardware-5/sintel-trailer-1080p.mp4'
SOURCE_SHA = '34bbd52a4b89fdf63c8ace50b268da26653a59508288100cd3c23de276db7931'
CASES = [('hevc_360p24_main', 640, 360, 63, 1000), ('hevc_720p24_main', 1280, 720, 93, 4000)]
out_json = assets / 'small_assets.json'


def build():
    assets.mkdir(exist_ok=True)
    work.mkdir(parents=True, exist_ok=True)
    if hashlib.sha256(source.read_bytes()).hexdigest() != SOURCE_SHA:
        sys.exit('make_small_hevc: the Sintel source is not the one suite 1 used')
    made = []
    for ident, w, h, level, rate in CASES:
        fps = 24
        raw = assets / (ident + '.hevc')
        mp4 = work / (ident + '.mp4')
        args = ['ffmpeg', '-v', 'error', '-nostdin', '-y', '-ss', '8', '-i', str(source), '-an', '-t', '2', '-vf',
                f'scale={w}:{h}:flags=lanczos,fps={fps},setsar=1,format=yuv420p', '-threads', '2', '-pix_fmt', 'yuv420p',
                '-b:v', str(rate * 1000), '-maxrate', str(rate * 1000), '-bufsize', str(rate * 2000), '-c:v', 'libx265',
                '-preset', 'ultrafast', '-x265-params',
                f'pools=2:frame-threads=2:ref=4:bframes=3:b-pyramid=0:keyint={fps}:min-keyint={fps}:scenecut=0:open-gop=0:'
                f'aud=1:repeat-headers=1:level-idc={level / 30}:high-tier=1:colorprim=bt709:transfer=bt709:'
                'colormatrix=bt709:range=limited', '-tag:v', 'hvc1', '-video_track_timescale', '90000', str(mp4)]
        with (work / (ident + '.encode.log')).open('w') as log:
            subprocess.run(args, stdout=log, stderr=log, check=True)
        subprocess.run(['ffmpeg', '-v', 'error', '-nostdin', '-y', '-i', str(mp4), '-c:v', 'copy', '-bsf:v',
                        'hevc_mp4toannexb', '-f', 'hevc', str(raw)], check=True)
        probe = json.loads(subprocess.check_output(['ffprobe', '-v', 'error', '-select_streams', 'v:0', '-show_packets',
                                                    '-show_frames', '-show_streams', '-of', 'json', str(mp4)]))
        both = probe.get('packets_and_frames', [])
        packets = probe.get('packets', [x for x in both if x['type'] == 'packet'])
        frames = probe.get('frames', [x for x in both if x['type'] == 'frame'])
        assert len(packets) == len(frames) == fps * 2, (ident, len(packets), len(frames))
        data = raw.read_bytes()
        starts = list(re.finditer(b'\x00\x00(?:\x00)?\x01', data))
        auds = [m.start() for m in starts if ((data[m.end()] >> 1) & 63) == 35]
        assert len(auds) == len(packets), (ident, len(auds), len(packets))
        auds[0] = 0
        bounds = auds + [len(data)]
        decoder = subprocess.Popen(['ffmpeg', '-v', 'error', '-nostdin', '-threads', '2', '-i', str(raw), '-pix_fmt',
                                    'yuv420p', '-f', 'rawvideo', '-threads', '2', 'pipe:1'], stdout=subprocess.PIPE)
        gold, size = [], w * h * 3 // 2
        for _ in frames:
            buf = bytearray()
            while len(buf) < size:
                part = decoder.stdout.read(size - len(buf))
                assert part
                buf.extend(part)
            gold.append(hashlib.sha256(buf).hexdigest())
        assert decoder.stdout.read(1) == b'' and decoder.wait() == 0
        indexed = []
        for i, p in enumerate(packets):
            au = data[bounds[i]:bounds[i + 1]]
            nals = [((au[m.end()] >> 1) & 63) for m in re.finditer(b'\x00\x00(?:\x00)?\x01', au)]
            pts = int(p['pts'])
            display = round(pts * fps / 90000)
            assert abs(pts - display * 90000 / fps) < 1
            indexed.append(dict(offset=bounds[i], size=len(au), pts=pts, dts=int(p['dts']), display=display,
                                idr=int(any(16 <= x <= 21 for x in nals)), sha=gold[display]))
        first_idr = next((i for i, p in enumerate(indexed[1:], 1) if p['idr']), len(indexed))
        assert sorted(p['display'] for p in indexed[:first_idr]) == list(range(first_idr))
        d = dict(id=ident, filename=raw.name, sha256=hashlib.sha256(data).hexdigest(),
                 content='Sintel movie excerpt; frame-rate converted for television cadence where needed', width=w,
                 height=h, coded_width=(w + 63) // 64 * 64, coded_height=(h + 63) // 64 * 64, fps=fps, profile=1,
                 level=level, refs=4, bit_depth=8, interlaced=0, codec=974921, count=len(indexed), bytes=len(data),
                 duration=180000, first_gop_frames=first_idr)
        made.append(dict(asset=d, packets=indexed))
        print(ident, len(data), 'bytes', len(indexed), 'pictures', flush=True)
    out_json.write_text(json.dumps(dict(source=str(source.relative_to(repo)), source_sha256=SOURCE_SHA,
                                        license='CC BY3.0 Blender Foundation; durian.blender.org',
                                        maker='tests/hwlab-hevc/make_small_hevc.py', cases=made), indent=1) + '\n')


def check():
    m = json.loads(out_json.read_text())
    for c in m['cases']:
        a = c['asset']
        got = hashlib.sha256((assets / a['filename']).read_bytes()).hexdigest()
        if got != a['sha256']:
            sys.exit(f'make_small_hevc: {a["filename"]} does not match small_assets.json')
    print('make_small_hevc: fixtures present and matching')


if __name__ == '__main__':
    check() if out_json.exists() else build()
