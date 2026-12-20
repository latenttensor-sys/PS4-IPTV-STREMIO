#!/usr/bin/env bash
# NATIVE5-FIX1: the demanding real-motion files of the console's motion-real steps (private engineering test media,
# never in a package, never published). Real footage at 60 pictures a second, cut together with hard cuts:
#   fast camera (driving, roller coaster), action (boxing, a horse race, sprinters), complex motion (dancers, a flag,
#   Big Buck Bunny's chase), and a run of one-second shots (a cut every second).
#
#   master-1080p60.mkv        lossless (FFV1), stays on the PC: the real picture between every two of the 30 fps file
#   n5f1-motion-1080p30.mkv   every second master picture (0, 2, 4 ...) at 30 fps: 30 -> 60 FPS puts each made picture
#                             exactly on a master picture (phase 0.5), so its artefacts are measured against reality
#   n5f1-motion-800p24.mkv    the same footage cropped to 1920x800 (a film's 2.40:1) at 23.976: the format the owner's
#                             NATIVE5 console run lost the smoothing on (pictures 2 and 3 master pictures apart)
#   segments.txt              every shot: master frames, 30 fps frames, seconds, source
#
# Footage (local only, build/v7-n5-work/footage; licences: Big Buck Bunny CC BY 3.0 (Blender Foundation), Netflix El
# Fuente / Xiph derf clips CC BY-NC-ND 4.0 (the local Tango download ends after 1.43 s: only its first second), Ultra Video Group CC BY-NC 3.0: a private, non-commercial console test).
#     make_media.sh <footage dir> <output folder>
set -euo pipefail
export LC_ALL=C
foot="${1:?footage dir}"; out="${2:?output folder}"
[[ -d "$foot/dl" && -d "$foot/uvg" && -d "$foot/bbb" ]] || { echo "not the footage folder: $foot" >&2; exit 1; }
mkdir -p "$out"
work="$out/parts"; mkdir -p "$work"
nf="$foot/dl/Netflix_%s_4096x2160_60fps_10bit_420.webm"
bbb="$foot/bbb/bbb_sunflower_1080p_60fps_normal.mp4"
fit="scale=1920:1080:flags=lanczos,format=yuv420p,setsar=1"

# <name> <kind: nf NAME | bbb | raw FILE> <start s> <master frames (even)>
shots=(
  "drive nf:DrivingPOV 2 360"
  "boxing nf:BoxingPractice 0 252"
  "jockey raw:jockey.raw 0 200"
  "cut-tango nf:Tango 0 60"
  "cut-coaster nf:RollerCoaster 5 60"
  "cut-bbb447 bbb 447 60"
  "cut-flag nf:TunnelFlag 7 60"
  "cut-dancers nf:Dancers 3 60"
  "cut-bbb190 bbb 190 60"
  "bbb-chase bbb 430 360"
  "coaster nf:RollerCoaster 8 360"
  "sprint raw:rsg.raw 0 300"
  "crosswalk nf:Crosswalk 0 300"
  "dancers nf:Dancers 10 360"
  "flag nf:TunnelFlag 2 240"
)
list="$work/list.txt"; : > "$list"
seg="$out/segments.txt"
printf '# shot master-first master-frames fps30-first fps30-frames start-s seconds source\n' > "$seg"
at=0; i=0
for s in "${shots[@]}"; do
  read -r name kind start frames <<< "$s"
  (( frames % 2 == 0 )) || { echo "odd frame count: $name" >&2; exit 1; }
  part="$work/$(printf '%02d' $i)-$name.mkv"
  count() { ffprobe -v error -count_frames -select_streams v:0 -show_entries stream=nb_read_frames -of csv=p=0 "$1"; }
  if [[ -f "$part" && "$(count "$part")" == "$frames" ]]; then
    :   # made by an earlier run with the same shot list
  else
  case "$kind" in
    nf:*) src="$(printf "$nf" "${kind#nf:}")"
          ffmpeg -nostdin -v error -y -ss "$start" -i "$src" -frames:v "$frames" -vf "fps=60,$fit" -an -c:v ffv1 -level 3 "$part" ;;
    bbb)  ffmpeg -nostdin -v error -y -ss "$start" -i "$bbb" -frames:v "$frames" -vf "fps=60,$fit" -an -c:v ffv1 -level 3 "$part" ;;
    raw:*) ffmpeg -nostdin -v error -y -f rawvideo -pix_fmt yuv420p -s 1920x1080 -r 120 -i "$foot/uvg/${kind#raw:}" \
          -vf "select='not(mod(n\,2))',setpts=N/60/TB,$fit" -r 60 -frames:v "$frames" -an -c:v ffv1 -level 3 "$part" ;;
    *) echo "unknown kind $kind" >&2; exit 1 ;;
  esac
  fi
  got="$(count "$part")"
  [[ "$got" == "$frames" ]] || { echo "$name: $got frames, wanted $frames" >&2; exit 1; }
  echo "file '$(basename "$part")'" >> "$list"
  printf '%s %d %d %d %d %.3f %.3f %s@%s\n' "$name" "$at" "$frames" $((at / 2)) $((frames / 2)) \
    "$(echo "$at / 60" | bc -l)" "$(echo "$frames / 60" | bc -l)" "$kind" "$start" >> "$seg"
  at=$((at + frames)); i=$((i + 1))
done
ffmpeg -nostdin -v error -y -f concat -safe 0 -i "$list" -c copy "$out/master-1080p60.mkv"
seconds="$(echo "$at / 60 + 1" | bc)"
# 30 fps: master pictures 0, 2, 4 ...
ffmpeg -nostdin -v error -y -i "$out/master-1080p60.mkv" -f lavfi -i "sine=f=330:r=48000:d=$seconds" -map 0:v -map 1:a \
  -vf "select='not(mod(n\,2))',setpts=N/30/TB" -r 30 \
  -c:v libx264 -preset slow -profile:v high -level 4.1 -crf 18 -maxrate 25M -bufsize 50M -pix_fmt yuv420p -g 60 -bf 2 \
  -refs 4 -threads 4 -c:a aac -b:a 96k -shortest "$out/n5f1-motion-1080p30.mkv"
# 23.976: master pictures 0, 2, 5, 7, 10 ... (2 and 3 apart: 24 a second of 60), 1920x800 from the middle
ffmpeg -nostdin -v error -y -i "$out/master-1080p60.mkv" -f lavfi -i "sine=f=330:r=48000:d=$seconds" -map 0:v -map 1:a \
  -vf "select='eq(mod(n\,5)\,0)+eq(mod(n\,5)\,2)',setpts=N/(24000/1001)/TB,crop=1920:800:0:140" -r 24000/1001 \
  -c:v libx264 -preset slow -profile:v high -level 4.1 -crf 18 -maxrate 25M -bufsize 50M -pix_fmt yuv420p -g 48 -bf 2 \
  -refs 4 -threads 4 -c:a aac -b:a 96k -shortest "$out/n5f1-motion-800p24.mkv"
for f in n5f1-motion-1080p30.mkv n5f1-motion-800p24.mkv; do
  ffprobe -v error -select_streams v:0 -show_entries stream=codec_name,profile,level,width,height,avg_frame_rate,bit_rate \
    -show_entries format=duration,bit_rate -of compact "$out/$f"
done
(cd "$out" && sha256sum n5f1-motion-1080p30.mkv n5f1-motion-800p24.mkv > SHA256SUMS.txt && cat SHA256SUMS.txt \
   && stat -c '%n %s' n5f1-motion-1080p30.mkv n5f1-motion-800p24.mkv)
