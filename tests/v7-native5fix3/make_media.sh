#!/usr/bin/env bash
# NATIVE5-FIX3: the console media of this phase (private engineering test media: never in a package, never published).
#
#   n5f3-4k-film-1600p24.mkv  real footage as a 4K film is sold on the web (the owner's FIX2 run: a 3840x1600 HEVC 10-bit
#                             film lost pictures with 60 FPS on): 3840x1600 (2.40:1), 23.976 pictures a second taken
#                             from 60 fps footage (2 and 3 apart, as a film's), HEVC Main 10 at a web file's rate, a
#                             Dolby Digital Plus 5.1 track and a SubRip track (off). The footage is the NATIVE5 4K
#                             set: fast camera (driving, roller coaster), complex motion (dancers, a flag, a ritual dance, a fountain).
#   dolby/                    Dolby's own Dolby Digital Plus with Atmos (JOC) test files (ott.dolby.com, Dolby Digital
#                             Plus Online Delivery Kit 1.4.1, muxed streams, "for reference only when testing a playback
#                             product"), copied unchanged with their SHA-256 sums: a real Atmos stream, which no
#                             FFmpeg encoder can make.
#
# Footage licence: Netflix El Fuente clips CC BY-NC-ND 4.0 (a private, non-commercial console test).
#     make_media.sh <footage dir> <dolby download dir> <output folder>
set -euo pipefail
export LC_ALL=C
foot="${1:?footage dir}"; dolby="${2:?dolby download dir}"; out="${3:?output folder}"
[[ -d "$foot/dl" ]] || { echo "not the footage folder: $foot" >&2; exit 1; }
mkdir -p "$out" "$out/parts"   # parts: the subtitle file
nf="$foot/dl/Netflix_%s_4096x2160_60fps_10bit_420.webm"

# <name> <clip> <start s> <seconds of 60 fps footage>
shots=(
  "drive DrivingPOV 1 8"
  "coaster RollerCoaster 4 8"
  "dancers Dancers 2 8"
  "flag TunnelFlag 1 8"
  "ritual RitualDance 1 8"
  "fountain ToddlerFountain 4 8"
)
# no lossless parts (4K 10-bit ones would take tens of GB): each shot is encoded on its own (a later run keeps the
# finished ones) from 480 pictures of 60 fps footage -> pictures 0, 2, 5, 7, 10 ... (24 of each 60: 2 and 3 apart, as
# a film's) = 192 at 23.976, HEVC Main 10 at about 18 Mbit/s (a web 2160p film's rate); then joined unchanged
list="$out/parts/list.txt"; : > "$list"
count() { ffprobe -v error -count_frames -select_streams v:0 -show_entries stream=nb_read_frames -of csv=p=0 "$1"; }
for s in "${shots[@]}"; do
  read -r name clip start seconds <<< "$s"
  part="$out/parts/$name.hevc.mkv"
  want=$((seconds * 24))
  if [[ ! -f "$part" || "$(count "$part")" != "$want" ]]; then
    rm -f "$part.tmp.mkv"
    # 4096x2160 -> 3840 wide (2026 high), the middle 1600 lines: a 2.40:1 film's picture
    ffmpeg -nostdin -v error -y -ss "$start" -i "$(printf "$nf" "$clip")" -an \
      -vf "fps=60,trim=end_frame=$((seconds * 60)),select='eq(mod(n\,5)\,0)+eq(mod(n\,5)\,2)',setpts=N/(24000/1001)/TB,scale=3840:2026:flags=lanczos,crop=3840:1600:0:213,format=yuv420p10le,setsar=1" \
      -r 24000/1001 -c:v libx265 -preset medium -pix_fmt yuv420p10le -profile:v main10 \
      -x265-params "pools=4:frame-threads=2:crf=20:vbv-maxrate=25000:vbv-bufsize=50000:keyint=96:min-keyint=24:bframes=4:log-level=error" \
      -color_primaries bt709 -color_trc bt709 -colorspace bt709 "$part.tmp.mkv"
    mv "$part.tmp.mkv" "$part"
  fi
  got="$(count "$part")"
  [[ "$got" == "$want" ]] || { echo "$name: $got frames, wanted $want" >&2; exit 1; }
  echo "file '$(basename "$part")'" >> "$list"
  echo "shot $name: $got pictures"
done
total=$(( ${#shots[@]} * 8 ))
# subtitles: a line every 4 s
srt="$out/parts/lines.srt"; : > "$srt"
for ((i = 0; i < total / 4; i++)); do
  printf '%d\n00:00:%02d,500 --> 00:00:%02d,500\nLine %d of the 4K film test\n\n' $((i + 1)) $((i * 4)) $((i * 4 + 2)) $((i + 1)) >> "$srt"
done
# the film: the shots joined, 5.1 Dolby Digital Plus (a tone on each channel, the centre louder: speech), the SubRip
# track not default
ffmpeg -nostdin -v error -y -f concat -safe 0 -i "$list" \
  -f lavfi -i "aevalsrc=exprs=0.15*sin(2*PI*220*t)|0.15*sin(2*PI*277*t)|0.3*sin(2*PI*330*t)|0.1*sin(2*PI*55*t)|0.08*sin(2*PI*440*t)|0.08*sin(2*PI*494*t):c=5.1(side):s=48000:d=$((total + 1))" \
  -i "$srt" -map 0:v -map 1:a -map 2:s -c:v copy \
  -c:a eac3 -b:a 640k -c:s srt -disposition:s:0 0 -metadata:s:a:0 language=eng -metadata:s:s:0 language=eng \
  -t "$(echo "${#shots[@]} * 192 * 1001 / 24000" | bc -l)" "$out/n5f3-4k-film-1600p24.mkv"   # as long as the picture
ffprobe -v error -show_entries stream=codec_name,profile,width,height,avg_frame_rate,pix_fmt,channels,channel_layout \
  -show_entries format=duration,bit_rate -of compact "$out/n5f3-4k-film-1600p24.mkv"
# Dolby's files, unchanged
mkdir -p "$out/dolby"
(cd "$dolby" && sha256sum -c SHA256SUMS.txt)
for f in AVSync_1280x720p_25fps_h264_6ch_640kbps_ddp_joc.mp4 ChID_voices_1280x720p_25fps_h264_6ch_640kbps_ddp_joc.mp4; do
  [[ -e "$out/dolby/$f" ]] || cp "$dolby/$f" "$out/dolby/$f"
done
(cd "$out" && sha256sum n5f3-4k-film-1600p24.mkv dolby/*.mp4 > SHA256SUMS.txt && cat SHA256SUMS.txt \
   && stat -c '%n %s' n5f3-4k-film-1600p24.mkv dolby/*.mp4)
