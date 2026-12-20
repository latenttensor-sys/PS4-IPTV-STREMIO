#!/usr/bin/env bash
# NATIVE5: build.sh <source tree> <program> [extra flags]: eval against that tree's motion code
set -euo pipefail
here="$(cd "$(dirname "$0")" && pwd)"; src="${1:?source tree}"; bin="${2:?program}"; shift 2
g++ -std=c++17 -O2 -Wall -pthread "$@" -I "$src/src" "$here/${TOOL:-eval}.cpp" "$src"/src/player/enhance/{motion,image}.cpp $(ls "$src"/src/player/enhance/selection.cpp 2>/dev/null) "$here/../../v7-ng17fix4/tools/clock_stub.cpp" -o "$bin"
