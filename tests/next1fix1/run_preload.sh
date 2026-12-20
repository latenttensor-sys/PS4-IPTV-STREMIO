#!/usr/bin/env bash
# NEXT1-FIX1 F5: the preloading matrix (tests/next1fix1/preload.cpp against shaped_server.py), one network profile per
# call (each run is real time). Results appended to build/v7-next1fix1-work/evidence/f5-preload.txt.
#   run_preload.sh <profile path, e.g. steady/25> [seconds, default 75] [file]
set -euo pipefail
export LC_ALL=C
repo="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
tool="$repo/build/v7-next1fix1-work/tools/preload"
file="${3:-$repo/build/v7-next-work/validation-media-audio/load-1080/film-1080.mkv}"
secs="${2:-75}"
port=18911
out="$repo/build/v7-next1fix1-work/evidence/f5-preload.txt"
disk="$(mktemp -d /tmp/claude-1000/s/241762699923/scratchpad/mpvcache-XXXX)"
srv=""
trap 'kill $srv 2>/dev/null || true; rm -rf "$disk"' EXIT
url="http://127.0.0.1:$port/$1/f"
# a fresh server for each run: the burst / stall clock starts with the run
one() {
    python3 -I "$repo/tests/next1fix1/shaped_server.py" "$file" "$port" > /dev/null 2>&1 &
    srv=$!
    sleep 1
    "$tool" "$url" "$secs" "$@" | tee -a "$out"
    kill $srv 2>/dev/null || true
    wait $srv 2>/dev/null || true
    rm -rf "${disk:?}"/*
}
echo "## $1 ($(basename "$file"), $secs s each, $(date -u +%FT%TZ))" >> "$out"
one "$1 current 96MiB/120s"
one "$1 ram 192MiB/120s" demuxer-max-bytes=192MiB
one "$1 disk 1GiB/120s" cache-on-disk=yes "cache-dir=$disk" demuxer-max-bytes=1024MiB
