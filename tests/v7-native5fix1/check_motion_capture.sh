#!/usr/bin/env bash
# NATIVE5-FIX1: a console capture-motion-* step (from the report ZIP's capture/ folder) checked on the PC:
#   1. every made picture is byte for byte the CPU engine's picture of the same two sources (capture_twin: the
#      console's GPU drew no artefact of its own),
#   2. every source is the PC's decoding of the 30 fps file, and every made picture is measured against the master's
#      real picture between its sources, beside NATIVE4's engine and the plain blend (motion_truth).
#     check_motion_capture.sh <capture.y4m> <capture.txt> <media dir (make_media.sh's)> <work dir>
#     check_motion_capture.sh --self-test <media dir> <work dir>   (a made-up capture: one exact, one with a wrong pixel)
set -euo pipefail
export LC_ALL=C
repo="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
build() {
    mkdir -p "$1"
    OUT="$1/capture_twin" bash "$repo/tests/v7-ng18fix5/tools/build.sh" "$repo"
    OUT="$1/motion_truth" TOOL=../../v7-native5fix1/motion_truth bash "$repo/tests/v7-ng18fix5/tools/build.sh" "$repo"
}
window() {   # <media> <work> <k0> <k1>: decoded 30 fps pictures k0..k1 and the master's 2k+1 for them
    ffmpeg -nostdin -v error -y -i "$1/n5f1-motion-1080p30.mkv" -vf "select='between(n\,$3\,$4)'" -an -fps_mode passthrough \
        -f rawvideo -pix_fmt yuv420p "$2/decoded.yuv"
    ffmpeg -nostdin -v error -y -i "$1/master-1080p60.mkv" -vf "select='between(n\,$((2 * $3 + 1))\,$((2 * $4 + 1)))*mod(n\,2)'" \
        -an -fps_mode passthrough -f rawvideo -pix_fmt yuv420p "$2/truth.yuv"
}
twin() {   # <y4m> <txt> <work>: 0 when every made picture is the CPU engine's
    mkdir -p "$3/twin"
    "$3/capture_twin" "$1" "$2" "$3/twin" > "$3/twin.log"
    local same differs
    same=$(/usr/bin/grep -c "= console" "$3/twin.log" || true)
    differs=$(/usr/bin/grep -c "DIFFERS" "$3/twin.log" || true)
    echo "twin: $same made pictures = the CPU engine's, $differs differ"
    [[ "$differs" == 0 && "$same" -gt 0 ]]
}
if [[ "${1:-}" == --self-test ]]; then
    media="${2:?media dir}"; work="${3:?work dir}"; build "$work"
    window "$media" "$work" 60 70
    "$work/motion_truth" --make "$work/decoded.yuv" 60 62 4 "$work/good"
    "$work/motion_truth" --make "$work/decoded.yuv" 60 62 4 "$work/bad" 2
    twin "$work/good.y4m" "$work/good.txt" "$work" || { echo "FAIL: the exact capture did not pass"; exit 1; }
    if twin "$work/bad.y4m" "$work/bad.txt" "$work"; then echo "FAIL: a wrong pixel was not found"; exit 1; fi
    "$work/motion_truth" "$work/good.y4m" "$work/good.txt" "$work/decoded.yuv" 60 "$work/truth.yuv" | tail -2
    echo "PASS self-test: the exact capture passes the twin and is measured, the one with a wrong pixel fails"
    exit 0
fi
y4m="${1:?capture.y4m}"; txt="${2:?capture.txt}"; media="${3:?media dir}"; work="${4:?work dir}"
build "$work"
# NATIVE5-FIX2: the window from every captured decoded picture (pair sources, shown sources, substitutes)
read -r k0 k1 < <(awk '!/^#/ && ($3 == "pair-source" || $3 == "source" || $3 == "substitute") { t = $2; if (min == "" || t < min) min = t; if (t > max) max = t }
                       END { a = int(min * 30) - 2; if (a < 0) a = 0; printf "%d %d\n", a, int(max * 30) + 3 }' "$txt")
window "$media" "$work" "$k0" "$k1"
rc=0
twin "$y4m" "$txt" "$work" || rc=1
"$work/motion_truth" "$y4m" "$txt" "$work/decoded.yuv" "$k0" "$work/truth.yuv" || rc=1
exit $rc
