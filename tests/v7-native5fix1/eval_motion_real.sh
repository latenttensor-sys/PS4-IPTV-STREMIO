#!/usr/bin/env bash
# NATIVE5-FIX1: the made pictures of the motion-real file measured against the real pictures, as the console makes them:
# the sources are the H.264 30 fps file's decoded pictures, the truth between them the lossless master's (make_media.sh).
# Selection (NATIVE5) and the engine it steps down to (NATIVE4's), and the plain blend, over the whole file and per
# shot (psnr / p10 / ssim / broken 8x8 blocks % / worst 64x64 area / ghost % / detail / flicker).
#     eval_motion_real.sh <eval program> <media dir> <out dir>      (eval: tests/v7-native5/motion/build.sh)
set -euo pipefail
export LC_ALL=C
bin="${1:?eval program}"; media="${2:?media dir}"; out="${3:?out dir}"
[[ -x "$bin" && -f "$media/master-1080p60.mkv" && -f "$media/n5f1-motion-1080p30.mkv" && -f "$media/segments.txt" ]] \
    || { echo "missing input" >&2; exit 1; }
mkdir -p "$out"
stream() {   # decoded 30 fps picture k at 2k, the master's picture 2k+1 between: a 60 fps I420 stream on stdout
    ffmpeg -nostdin -v error -i "$media/n5f1-motion-1080p30.mkv" -i "$media/master-1080p60.mkv" -filter_complex \
      "[0:v]setpts=N*2/60/TB[s];[1:v]select='mod(n\,2)',setpts=(N*2+1)/60/TB[t];[s][t]interleave,format=yuv420p" \
      -an -fps_mode passthrough -f rawvideo -pix_fmt yuv420p -
}
for engine in ${ENGINES:-native5 native4 blend}; do
    mkdir -p "$out/$engine"
    case $engine in
        native5) env=() ;;
        native4) env=(EVAL_ENGINE=native4) ;;
        blend) env=(EVAL_MADE=blend) ;;
    esac
    stream | env "${env[@]}" nice "$bin" motion-real 1920 1080 /dev/stdin 2 "$out/$engine" > "$out/$engine/summary.txt"
    cat "$out/$engine/summary.txt"
done
[[ -f "$out/native5/motion-real.csv" && -f "$out/native4/motion-real.csv" && -f "$out/blend/motion-real.csv" ]] || exit 0
python3 -I - "$media/segments.txt" "$out" <<'PY'
import sys, csv
seg, out = sys.argv[1], sys.argv[2]
shots = []
for line in open(seg):
    if line.startswith('#') or not line.strip(): continue
    f = line.split()
    shots.append((f[0], int(f[3]), int(f[4])))
rows = {}
for e in ('native5', 'native4', 'blend'):
    rows[e] = [r for r in csv.reader(open(f'{out}/{e}/motion-real.csv'))]
def mean(rs, i): return sum(float(r[i]) for r in rs) / max(1, len(rs))
print('%-14s %5s | %-30s | %-30s | %-14s' % ('shot', 'pairs', 'NATIVE5 psnr broken area ghost', 'NATIVE4 psnr broken area ghost', 'blend psnr'))
for name, first, count in shots:
    line = '%-14s %5d' % (name, count - 1)
    for e in ('native5', 'native4'):
        rs = [r for r in rows[e] if first <= int(r[0]) < first + count - 1]   # pairs inside the shot (the cut pair apart)
        line += ' | %6.2f %6.2f %6.1f %5.2f      ' % (mean(rs, 2), mean(rs, 4), mean(rs, 5), mean(rs, 6))
    rs = [r for r in rows['blend'] if first <= int(r[0]) < first + count - 1]
    line += ' | %6.2f' % mean(rs, 2)
    print(line)
PY
