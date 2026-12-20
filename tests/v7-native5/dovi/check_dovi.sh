#!/usr/bin/env bash
# NATIVE5, PC: the Dolby Vision RPU recognition of scripts/mpv-ps4/demux-native5.patch (the code the patch adds to
# mpv's demux.c, taken from the patch itself) against made-up HEVC packets: length-prefixed and Annex B, emulation
# prevention bytes, profiles 5 and 8, a stream without RPU, another stream's packets, the reset.
#   check_dovi.sh <new output folder>
set -euo pipefail
export LC_ALL=C
repo="$(cd "$(dirname "${BASH_SOURCE[0]}")/../../.." && pwd)"
out="$(realpath -m "${1:?output folder}")"
mkdir "$out"
# the block the patch adds before NG23's comment, without the patch's '+'
awk '/^\+\/\/ V7 \(NATIVE5/ {on = 1} /^\+\/\/ V7 \(NG23\)/ || /^ \/\/ V7 \(NG23\)/ {on = 0} on && /^\+/ {print substr($0, 2)}' \
    "$repo/scripts/mpv-ps4/demux-native5.patch" > "$out/dovi_block.h"
[[ -s "$out/dovi_block.h" ]] || { echo "FAIL: no block found in the patch"; exit 1; }
gcc -std=c11 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined -I "$out" "$repo/tests/v7-native5/dovi/dovi_test.c" -o "$out/dovi_test"
"$out/dovi_test"
