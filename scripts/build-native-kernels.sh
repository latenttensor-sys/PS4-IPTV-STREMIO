#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-only
# src/native/kernels.cl -> src/native/native_kernels.h (the GPU programs as bytes), through the same checks as every
# V7 kernel (tests/gpu-lab/build_kernels.py). --check: only says whether the header is the one this source gives.
set -euo pipefail
repo="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
work="$(mktemp -d)"
trap 'rm -rf -- "${work:?}"' EXIT
python3 -I "$repo/tests/gpu-lab/build_kernels.py" "$repo/toolchain/llvm-12.0.1/bin" "$repo/src/native/kernels.cl" "$work" nativekernels
if [[ "${1:-}" == --check ]]; then
    cmp "$work/kernels_gen.h" "$repo/src/native/native_kernels.h" && echo "native_kernels.h is up to date"
else
    cp "$work/kernels_gen.h" "$repo/src/native/native_kernels.h"
fi
