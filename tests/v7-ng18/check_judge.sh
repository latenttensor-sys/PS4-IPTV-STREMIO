#!/usr/bin/env bash
# NG18: the console test's verdict with Picture Restoration (tests/v7-ng18/test_judge.cpp), with the host FFmpeg 5.0 that
# tests/v7-ng3/check_mpv.sh built (suite.cpp needs it). ASan + UBSan.   check_judge.sh <output folder>
set -euo pipefail
export LC_ALL=C
repo="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
ff="${V7_TEST_FFMPEG:-$repo/build/ng3-host/mpv/ffmpeg}"
out="${1:?output folder}"; mkdir -p "$out"
[[ -f "$ff/lib/libavcodec.a" ]] || { echo "run tests/v7-ng3/check_mpv.sh first"; exit 1; }
flags=(-std=c++17 -O1 -g -Wall -Wextra -Werror -Wno-unused-parameter -pthread -fsanitize=address,undefined -fno-sanitize-recover=all -fno-omit-frame-pointer -D__STDC_CONSTANT_MACROS -I"$ff/include" -I"$repo/src")
g++ "${flags[@]}" "$repo/tests/v7-ng18/test_judge.cpp" "$repo"/src/player/bench/*.cpp "$repo/src/app/console_test.cpp" "$repo"/src/player/enhance/{image,restoration,motion,selection,pipeline,task_pool}.cpp "$repo"/src/player/gpu/{painter,painter_motion,painter_restore,painter_select,motion_plan,device_ps4,frame_pool,console_check,gpu_gate,warm_up}.cpp \
    "$repo"/src/platform/{clock,log,redact,fs,thread_tuning,thread_id,termination}.cpp "$repo"/src/i18n/{i18n,strings_en,strings_tr,strings_es,strings_fr,strings_de,strings_pt,strings_ru}.cpp "$repo"/src/core/{utf8,format}.cpp \
    -Wl,--start-group "$ff"/lib/lib{avformat,avcodec,swresample,swscale,avutil}.a -Wl,--end-group -lm -ldl -o "$out/judge-test"
"$out/judge-test"
