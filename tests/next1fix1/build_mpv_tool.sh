#!/usr/bin/env bash
# NEXT1-FIX1: builds a host tool (tests/next1fix1/<name>.cpp) against the console's mpv 0.34.1 + FFmpeg 5.0 host build
# (tests/v7-ng3/check_mpv.sh; V7_TEST_OUT, default build/v7-next-work/mpv-net). Prints the executable's path.
#   build_mpv_tool.sh <name>
set -euo pipefail
export LC_ALL=C
repo="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
base="${V7_TEST_OUT:-$repo/build/v7-next-work/mpv-net}"
m="$repo/build/media-it/mpv-0.34.1"
out="$repo/build/v7-next1fix1-work/tools"
mkdir -p "$out"
name="$1"
g++ -std=c++17 -O1 -g -Wall -Wextra -Werror -pthread -I"$m" -c "$repo/tests/next1fix1/$name.cpp" -o "$out/$name.o"
lib() { echo "$base/ffmpeg/lib/lib$1.a"; }
ass="$repo/build/host-ass"
g++ -pthread -o "$out/$name" "$out/$name.o" "$base"/app_*.o "$base"/obj/*.o \
    -Wl,--start-group "$(lib avfilter)" "$(lib swscale)" "$(lib avformat)" "$(lib avcodec)" "$(lib swresample)" "$(lib avutil)" -Wl,--end-group \
    "$ass/libass/lib/libass.a" "$ass/fribidi/lib/libfribidi.a" "$ass/freetype/lib/libfreetype.a" -lm -ldl
echo "$out/$name"
