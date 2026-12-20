#!/usr/bin/env bash
# build.sh <folder with kernels_gen.h> <new program path>: the PC program that runs a lab's PS4 executable
# build.sh --player <new program path>: the one that runs V7 Player's native build
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
flags=(-std=c++20 -O2 -g -Wall -fno-omit-frame-pointer -pthread)
if [[ "${1:-}" == --player && -n "${2:-}" ]]; then
    flags+=(-DSIM_PLAYER)
elif [[ -n "${1:-}" && -f "$1/kernels_gen.h" && -n "${2:-}" ]]; then
    flags+=(-I"$1")
else
    echo "usage: build.sh <kernels folder>|--player <program>" >&2
    exit 64
fi
g++ "${flags[@]}" "$here/simconsole.cpp" "$here/simtls.cpp" -o "$2"
