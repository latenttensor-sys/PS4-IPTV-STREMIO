#!/usr/bin/env bash
# NATIVE5: the motion evaluation over all clips (4 at once). run.sh <eval program> <outdir|-> [clip name pattern]
set -euo pipefail
export LC_ALL=C
bin="${1:?eval program}"; export bin; export out="${2:?outdir or -}"; pattern="${3:-.}"
export clips="${V7_CLIPS:-build/v7-n5-work/footage/clips}"
[[ "$out" == - ]] || mkdir -p "$out"
one() { read -r name w h step bc <<<"$1"; nice "$bin" "$name" "$w" "$h" "$clips/$name.yuv" "$step" "$out" "$bc" ${V7_PAIRS:-}; }
export -f one
printf '%-10s %6s %6s %6s %6s %6s %5s %5s %5s %7s %5s %5s\n' clip psnr p10 ssim broken area ghost detail flick refused an re
res=$(/usr/bin/grep -v '^#' "${V7_LIST:-$(dirname "$0")/clips.txt}" | /usr/bin/grep -E "$pattern" | xargs -P 4 -I{} bash -c 'one "{}"' | sort)
echo "$res"
awk '{for(i=2;i<=9;i++)s[i]+=$i; split($10,r,"/"); R+=r[1]; a+=$(NF-1); b+=$NF; n++} END{printf "%-10s %6.2f %6.2f %.4f %6.2f %6.1f %5.2f %.3f %5.2f %3d     %5.1f %5.1f\n","MEAN",s[2]/n,s[3]/n,s[4]/n,s[5]/n,s[6]/n,s[7]/n,s[8]/n,s[9]/n,R,a/n,b/n}' <<<"$res"
