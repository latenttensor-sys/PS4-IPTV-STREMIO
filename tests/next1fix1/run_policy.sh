#!/usr/bin/env bash
# NEXT1-FIX1 F5: the console's adaptive buffering, NEXT1 (memory fixed at the preset's 96 MiB) or FIX1 (memory follows
# the video's rate while the read-ahead is extended), on one network profile; appended to evidence/f5-preload.txt
#   run_policy.sh <next1|fix1> <profile path> [seconds] [file]
set -euo pipefail
export LC_ALL=C
repo="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
tool="$repo/build/v7-next1fix1-work/tools/preload"
file="${4:-$repo/build/v7-next-work/validation-media-audio/load-1080/film-1080.mkv}"
port=18912
out="$repo/build/v7-next1fix1-work/evidence/f5-preload.txt"
python3 -I "$repo/tests/next1fix1/shaped_server.py" "$file" "$port" > /dev/null 2>&1 &
srv=$!
trap 'kill $srv 2>/dev/null || true' EXIT
sleep 1
echo "## policy $1 on $2 ($(basename "$file"), ${3:-240} s, $(date -u +%FT%TZ))" >> "$out"
"$tool" "http://127.0.0.1:$port/$2/f" "${3:-240}" "policy $1 $2" "policy=$1" | tee -a "$out"
