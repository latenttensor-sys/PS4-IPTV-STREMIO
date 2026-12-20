# NATIVE5: sheet.py <outdir>[,<outdir2>...] <sheet.jpg> clip... : around each clip's worst area (of the first folder): source A | real | made ... | source B
import sys
from PIL import Image, ImageDraw
dirs = sys.argv[1].split(','); S = 320; rows = []
for c in sys.argv[3:]:
    try: t = open(f'{dirs[0]}/{c}.txt').read().split()
    except OSError: continue
    x, y = int(t[2]) + 32 - S // 2, int(t[3]) + 32 - S // 2
    ims = [(n, Image.open(f'{d}/{c}-{k}.pgm')) for n, d, k in [('A', dirs[0], 'a'), ('real', dirs[0], 'real')] + [(d.split('/')[-1], d, 'made') for d in dirs] + [('B', dirs[0], 'b')]]
    w, h = ims[0][1].size; x = max(0, min(w - S, x)); y = max(0, min(h - S, y))
    row = Image.new('L', ((S + 4) * len(ims), S + 4))
    for i, (n, im) in enumerate(ims):
        p = im.crop((x, y, x + S, y + S)); ImageDraw.Draw(p).text((3, 3), f'{c} {n} {t[4] if i == 0 else ""}', fill=255, stroke_width=1, stroke_fill=0); row.paste(p, (i * (S + 4), 0))
    rows.append(row)
W = max(r.width for r in rows); o = Image.new('L', (W, sum(r.height for r in rows))); y = 0
for r in rows: o.paste(r, (0, y)); y += r.height
o.save(sys.argv[2], quality=88); print(o.size)
