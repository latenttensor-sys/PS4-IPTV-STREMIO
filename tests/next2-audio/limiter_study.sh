#!/usr/bin/env bash
# NEXT2 §9 (PC only): V7's sample-peak limiter (alimiter, player/audio_fx.cpp) against a low-cost true-peak look-ahead
# limiter (tests/next2-audio/tplimit.c) on the SAME limiter input: the console's mpv 0.34.1 + FFmpeg with V7's chain
# without its limiter (tests/v7-ng21/test_audio_mpv.cpp, V7_TEST_NOLIMIT=1).
#   limiter_study.sh <film with 5.1 audio> <start s> <seconds> <out dir>
# Per mode (v7, dialogue, night): EBU R128 (integrated, range, true peak) of the input, of alimiter's output, of
# tplimit's output; the limiter's work (wav_audit gr: latency, share of 50 ms blocks reduced, deepest, 3 dB jumps);
# each limiter's processing time on this PC (FFmpeg -benchmark utime for alimiter against anull; tplimit's own
# clock). V7 at 1.5x (mpv's scaletempo after the chain) for the speed interaction. Writes <out>/RESULTS.txt, keeps no WAV.
set -euo pipefail
export LC_ALL=C
repo="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
film="${1:?film}"; start="${2:?start}"; len="${3:?seconds}"; out="${4:?out dir}"
exe="$repo/build/v7-ng21-work/audio-mpv/audio-mpv-test"
[[ -x "$exe" ]] || { echo "build the harness first (tests/v7-ng21/check_audio_mpv.sh)" >&2; exit 1; }
mkdir -p "$out"
tmp="$(mktemp -d "$out/tmp-XXXX")"
trap 'rm -rf "$tmp"' EXIT
# NEXT3: TP_SRC=tests/next3-audio/tplimit_cli.cpp measures the NEXT3 class (src/player/tp_limiter.h) instead
tpsrc="${TP_SRC:-$repo/tests/next2-audio/tplimit.c}"
[[ "$tpsrc" == /* ]] || tpsrc="$repo/$tpsrc"
if [[ "$tpsrc" == *.cpp ]]; then
    g++ -O2 -std=c++17 -Wall -Wextra -Werror -o "$tmp/tplimit" "$tpsrc"
else
    gcc -O2 -std=c11 -Wall -Wextra -Werror -o "$tmp/tplimit" "$tpsrc" -lm
fi
g++ -std=c++17 -O2 -Wall -Wextra -Werror -o "$tmp/wav_audit" "$repo/tests/next-p9/wav_audit.cpp"
R="$out/RESULTS.txt"
: > "$R"
say() { echo "$*" | tee -a "$R"; }
r128() {
    ffmpeg -nostdin -nostats -hide_banner -i "$1" -af ebur128=peak=true -f null - 2>&1 \
        | awk '/Integrated loudness:/{f=1} f&&/ I:/{i=$2} f&&/ LRA:/{l=$2} f&&/ Peak:/{p=$2} END{printf "I=%s LRA=%s TP=%s", i, l, p}'
}
bench() {   # user CPU seconds of an FFmpeg audio filter over the raw float input
    ffmpeg -nostdin -hide_banner -benchmark -f f32le -ar 48000 -ac 2 -i "$1" -af "$2" -f null - 2>&1 \
        | sed -n 's/.*bench: utime=\([0-9.]*\)s.*/\1/p' | tail -1
}
ffmpeg -nostdin -v error -y -ss "$start" -t "$len" -i "$film" -map 0:a:0 -c copy "$tmp/excerpt.mka"
ch="$(ffprobe -v error -select_streams a:0 -show_entries stream=channels -of csv=p=0 "$tmp/excerpt.mka" | head -1)"
say "NEXT2 limiter study $(date -u +%Y-%m-%dT%H:%MZ): $(basename "$film") ${start}+${len} s, $ch channels; PC: $(nproc) threads, $(sed -n 's/^model name\s*: //p' /proc/cpuinfo | head -1)"
say "alimiter = V7's limiter (limit 0.977 = -0.2 dBFS, attack 5 ms, release 100 ms); tplimit = 4x oversampled detection, 5 ms look-ahead, 100 ms release, ceiling ${TP_CEILING:-0.977} ($(basename "$tpsrc"))"
for mode in v7 dialogue night; do
    V7_TEST_NOLIMIT=1 "$exe" "$tmp/excerpt.mka" "$tmp/pre.wav" "$ch" "$mode" > /dev/null
    "$exe" "$tmp/excerpt.mka" "$tmp/ali.wav" "$ch" "$mode" > /dev/null
    ffmpeg -nostdin -v error -y -i "$tmp/pre.wav" -f f32le -c:a pcm_f32le "$tmp/pre.raw"
    "$tmp/tplimit" "${TP_CEILING:-0.977}" 5 100 < "$tmp/pre.raw" > "$tmp/tp.raw" 2> "$tmp/tp.txt"
    ffmpeg -nostdin -v error -y -f f32le -ar 48000 -ac 2 -i "$tmp/tp.raw" -c:a pcm_f32le "$tmp/tp.wav"
    secs="$(awk -v b="$(stat -c %s "$tmp/pre.raw")" 'BEGIN{printf "%.1f", b / 8 / 48000}')"
    base="$(bench "$tmp/pre.raw" anull)"
    alis="$(bench "$tmp/pre.raw" alimiter=limit=0.977:attack=5:release=100:level=0)"
    say ""
    say "== $mode ($secs s)"
    say "  input      $(r128 "$tmp/pre.wav")"
    say "  alimiter   $(r128 "$tmp/ali.wav") | $("$tmp/wav_audit" gr "$tmp/pre.wav" "$tmp/ali.wav") | cpu ${alis}s - anull ${base}s for ${secs} s of audio"
    say "  tplimit    $(r128 "$tmp/tp.wav") | $("$tmp/wav_audit" gr "$tmp/pre.wav" "$tmp/tp.wav") | $(cat "$tmp/tp.txt")"
    rm -f "$tmp"/{pre,ali,tp}.{wav,raw}
done
r="$(V7_TEST_SPEED=1.5 "$exe" "$tmp/excerpt.mka" "$tmp/s.wav" "$ch" v7)"
say ""
say "== v7 at 1.5x (scaletempo after the chain): $(r128 "$tmp/s.wav") | clipped $(sed -n 's/.*\bclipped=\([^ ]*\).*/\1/p' <<< "$r")"
