#!/usr/bin/env bash
# P6 §11.1, PC: embedded text subtitle tracks that are not UTF-8 (a Windows code page muxed as it was) in the console's
# mpv 0.34.1 + FFmpeg (tests/v7-ng22/build_sub_mpv.sh), three builds of sd_ass.c:
#   stock  mpv's own (reads such bytes as Latin-1)
#   v7     NG23's libmpv (sd_ass-v7.patch: Windows-1250..1254)
#   next1  this cycle's (sd_ass-v7.patch + sd_ass-next1.patch: and 1255 / 1256 / 1257, 1253's undefined bytes)
# Films: tests/next-p6/sub_codepage_media.py (own sentences in Greek, Hebrew, Arabic, Persian, Lithuanian, Turkish,
# encoded by Python's codecs = the independent expected text). Each track is played with the code page V7's player
# gives its language (tracks::subtitleCodepage) and every line must appear with its exact text.
#   check_sub_codepages.sh [out dir]   (default build/v7-next-work/sub-codepages)
set -euo pipefail
export LC_ALL=C
repo="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
out="$(realpath -m "${1:-$repo/build/v7-next-work/sub-codepages}")"
base="${V7_TEST_OUT:-$repo/build/v7-next-work/mpv-net}"   # tests/v7-ng3/check_mpv.sh output (network build)
m="$repo/build/media-it/mpv-0.34.1"
mkdir -p "$out"
[[ -f "$base/gen/generated/ready" ]] || V7_BUILD_ONLY=1 V7_MPV_NETWORK=1 V7_TEST_OUT="$base" nice bash "$repo/tests/v7-ng3/check_mpv.sh" /dev/null mpv > "$out/mpv-build.log" 2>&1
V7_TEST_OUT="$base" nice bash "$repo/tests/v7-ng22/build_sub_mpv.sh" > "$out/build.log" 2>&1 || { tail -20 "$out/build.log"; exit 1; }
t="$(mktemp -d)"
trap 'rm -rf "$t"' EXIT
mkdir -p "$t/sub"
cp "$m/sub/sd_ass.c" "$t/sub/"
(cd "$t" && patch -s -p1 < "$repo/scripts/mpv-ps4/sd_ass-v7.patch" && patch -s -p1 < "$repo/scripts/mpv-ps4/sd_ass-next1.patch")
gcc -std=gnu11 -O1 -g -Wall -Wno-pointer-sign -fcommon -pthread -D_GNU_SOURCE -D_FILE_OFFSET_BITS=64 -I"$base/gen" \
    -I"$m" -I"$m/sub" -I"$base/ffmpeg/include" -I"$repo/build/host-ass/libass/include" -c "$t/sub/sd_ass.c" -o "$base/sd_ass_next1.o"
lib() { echo "$base/ffmpeg/lib/lib$1.a"; }
ass="$repo/build/host-ass"
objs=($(printf '%s\n' "$base"/obj/*.o | grep -v '/sub_sd_ass.c.o$') "$base/sd_ass_next1.o")
g++ -pthread -o "$base/sub-mpv-test-next1" "$base/sub.o" "$base"/app_*.o "${objs[@]}" \
    -Wl,--start-group "$(lib avfilter)" "$(lib swscale)" "$(lib avformat)" "$(lib avcodec)" "$(lib swresample)" "$(lib avutil)" -Wl,--end-group \
    "$ass/libass/lib/libass.a" "$ass/fribidi/lib/libfribidi.a" "$ass/freetype/lib/libfreetype.a" -lm -ldl
python3 -I "$repo/tests/next-p6/sub_codepage_media.py" make "$out/media"
rc=0
python3 -I "$repo/tests/next-p6/sub_codepage_media.py" check "$out/media" "$out/logs" \
    "$base/sub-mpv-test-stock" "$base/sub-mpv-test-v7" "$base/sub-mpv-test-next1" > "$out/summary.txt" || rc=1
cat "$out/summary.txt"
# P6 §11.2: the timing offset in the same harness (cue times, seek, resume, beyond the old +/-60 s list)
python3 -I "$repo/tests/next-p6/check_sub_timing.py" "$base/sub-mpv-test-next1" "$out/media" "$out/logs" > "$out/timing-summary.txt" || rc=1
cat "$out/timing-summary.txt"
exit $rc
