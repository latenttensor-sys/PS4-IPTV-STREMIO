#!/usr/bin/env bash
# NEXT1-FIX1 F5: builds tests/next1fix1/preload.cpp with the console's buffering policy (player/buffer_policy.cpp,
# buffer_state.cpp, stability.cpp from this tree) against the console's mpv 0.34.1 + FFmpeg 5.0 host build.
set -euo pipefail
export LC_ALL=C
repo="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
base="${V7_TEST_OUT:-$repo/build/v7-next-work/mpv-net}"
m="$repo/build/media-it/mpv-0.34.1"
out="$repo/build/v7-next1fix1-work/tools"
inc="$out/mpv-include"
mkdir -p "$inc"
ln -sfn "$repo/toolchain/pacbrew/opt/pacbrew/ps4/openorbis/usr/include/mpv" "$inc/mpv"
lib() { echo "$base/ffmpeg/lib/lib$1.a"; }
ass="$repo/build/host-ass"
mapfile -t apps < <(ls "$base"/app_*.o | grep -v -e app_buffer_state -e app_stability)
g++ -std=c++17 -O1 -g -Wall -Wextra -pthread -I"$m" -I"$repo/src" -I"$inc" -o "$out/preload" \
    "$repo/tests/next1fix1/preload.cpp" "$repo/src/player/buffer_policy.cpp" "$repo/src/player/buffer_state.cpp" \
    "$repo/src/player/stability.cpp" "${apps[@]}" "$base"/obj/*.o \
    -Wl,--start-group "$(lib avfilter)" "$(lib swscale)" "$(lib avformat)" "$(lib avcodec)" "$(lib swresample)" \
    "$(lib avutil)" -Wl,--end-group \
    "$ass/libass/lib/libass.a" "$ass/fribidi/lib/libfribidi.a" "$ass/freetype/lib/libfreetype.a" -lm -ldl
echo "$out/preload"
