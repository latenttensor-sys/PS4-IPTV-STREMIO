#!/usr/bin/env bash
# next cycle P9 (§17): an objective audit of Dialogue Enhancement and Night Mode on the PC, in the console's mpv 0.34.1
# + FFmpeg (tests/v7-ng21/test_audio_mpv.cpp, built by check_audio_mpv.sh), with V7's own chains (player/audio_fx.cpp).
#   audio_audit.sh <NG21 media dir> <real film (5.1)> <out dir>
# Per file and mode (mpv alone, v7, dialogue, night, both): EBU R128 loudness (integrated, range, true peak; the PC's
# FFmpeg ebur128 on the float WAV), clipped samples, the limiter's work (against the same chain without it: latency,
# share of 50 ms blocks reduced, deepest reduction, 3 dB jumps = pumping), the delay against mpv alone; the channel
# balance of the 5.1 test tones; the chains at 1.5x and 2x. Writes <out>/RESULTS.txt and keeps no WAV.
set -euo pipefail
export LC_ALL=C
repo="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
media="${1:?NG21 media dir}"; film="${2:?real film}"; out="${3:?out dir}"
exe="$repo/build/v7-ng21-work/audio-mpv/audio-mpv-test"
wa="$out/wav_audit"
[[ -x "$exe" ]] || { echo "build the harness first: V7_TEST_OUT=... tests/v7-ng21/check_audio_mpv.sh" >&2; exit 1; }
mkdir -p "$out"
g++ -std=c++17 -O2 -Wall -Wextra -Werror -o "$wa" "$repo/tests/next-p9/wav_audit.cpp"
tmp="$(mktemp -d "$out/tmp-XXXX")"
trap 'rm -rf "$tmp"' EXIT
R="$out/RESULTS.txt"
: > "$R"
say() { echo "$*" | tee -a "$R"; }
val() { sed -n "s/.*\b$1=\([^ ]*\).*/\1/p" <<< "$2"; }
r128() {   # integrated LUFS, LRA LU, true peak dBTP
    ffmpeg -nostdin -nostats -hide_banner -i "$1" -af ebur128=peak=true -f null - 2>&1 \
        | awk '/Integrated loudness:/{f=1} f&&/ I:/{i=$2} f&&/ LRA:/{l=$2} f&&/ Peak:/{p=$2} END{printf "I=%s LRA=%s TP=%s", i, l, p}'
}
# the excerpts: 3 min of the real film (stream copy, its own AC-3 5.1), a mono version of the stereo dialogue file
ffmpeg -nostdin -v error -y -ss 400 -t 180 -i "$film" -map 0:a:0 -c copy "$tmp/film-excerpt.mka"
ffmpeg -nostdin -v error -y -i "$media/ng21-dialogue-stereo.mkv" -map 0:a:0 -ac 1 -c:a aac -b:a 128k "$tmp/dialogue-mono.m4a"
files=("$media"/ng21-*.mkv "$media"/ng21-*.mp4 "$media"/ng21-*.ts "$tmp/dialogue-mono.m4a" "$tmp/film-excerpt.mka")
say "V7 audio audit (next cycle P9, §17) $(date -u +%Y-%m-%dT%H:%MZ); console mpv 0.34.1 + FFmpeg of tests/v7-ng3/check_mpv.sh"
say "columns: mode | R128 I (LUFS) LRA (LU) TP (dBTP) | clipped samples | limiter: latency, blocks reduced >0.5 / >1 / >3 dB, deepest, 3 dB jumps | delay vs mpv alone"
for f in "${files[@]}"; do
    name="$(basename "$f")"
    ch="$(ffprobe -v error -select_streams a:0 -show_entries stream=channels -of csv=p=0 "$f" | head -1)"
    say ""
    say "== $name ($ch channels)"
    "$exe" "$f" "$tmp/mpv.wav" "$ch" mpv > "$tmp/mpv.txt"
    r="$(cat "$tmp/mpv.txt")"
    say "  $(printf '%-9s' mpv) $(r128 "$tmp/mpv.wav") | clipped $(val clipped "$r")"
    for mode in v7 dialogue night both; do
        r="$("$exe" "$f" "$tmp/$mode.wav" "$ch" "$mode")"
        line="  $(printf '%-9s' "$mode") $(r128 "$tmp/$mode.wav") | clipped $(val clipped "$r")"
        if [[ "$(val af "$r")" == *alimiter* ]]; then
            V7_TEST_NOLIMIT=1 "$exe" "$f" "$tmp/pre.wav" "$ch" "$mode" > /dev/null
            line="$line | $("$wa" gr "$tmp/pre.wav" "$tmp/$mode.wav")"
            rm -f "$tmp/pre.wav"
        else
            line="$line | no chain (meter only)"
        fi
        line="$line | delay vs mpv $("$wa" lag "$tmp/mpv.wav" "$tmp/$mode.wav")"
        say "$line"
        if [[ "$name" == ng21-ac3-51.mkv && "$mode" != night && "$mode" != both ]]; then
            cp "$tmp/$mode.wav" "$tmp/tones-$mode.wav"
        fi
    done
    [[ "$name" == ng21-ac3-51.mkv ]] && cp "$tmp/mpv.wav" "$tmp/tones-mpv.wav"
    if [[ "$name" == film-excerpt.mka ]]; then
        for speed in 1.5 2.0; do
            for mode in mpv both; do
                r="$(V7_TEST_SPEED=$speed "$exe" "$f" "$tmp/speed.wav" "$ch" "$mode")"
                say "  $(printf '%-9s' "$mode@${speed}x") $(r128 "$tmp/speed.wav") | clipped $(val clipped "$r") | frames $(val frames "$r") | peak $(val peak_wav_db "$r") dBFS | end $(val end "$r")"
            done
        done
    fi
    rm -f "$tmp"/{mpv,v7,dialogue,night,both,speed}.wav
done
say ""
say "== channel balance: ng21-ac3-51.mkv, 1-7 s (before the loud scene), tone level per output side (L / R), dBFS"
say "   220/330 = front left, 247/370 = front right, 300/1200 = centre (dialogue), 45 = LFE, 3000/5100 = left surround, 3100/5000 = right surround"
for mode in mpv v7 dialogue; do
    say "  $mode:"
    "$wa" tones "$tmp/tones-$mode.wav" 1 7 220,247,300,1200,45,3000,3100 | sed 's/^/    /' | tee -a "$R" > /dev/null
    sed -n '1,7p' "$R" > /dev/null
done
tail -24 "$R"
