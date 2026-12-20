// SPDX-License-Identifier: GPL-3.0-only
// The native path's two programs in one piece of code for the GPU: native_kernels.h is made from this file by
// scripts/build-native-kernels.sh.
typedef unsigned char uchar;
typedef unsigned int uint;
typedef unsigned long ulong;

#define V7_CL_PROLOGUE
#define KERNEL __kernel __attribute__((reqd_work_group_size(64, 1, 1)))
#define INLINE static inline __attribute__((always_inline))
#define GROUP_X() __builtin_amdgcn_workgroup_id_x()
#define GROUP_Y() __builtin_amdgcn_workgroup_id_y()
#define ITEM() __builtin_amdgcn_workitem_id_x()
#define RECIPROCAL(v) __builtin_amdgcn_rcpf(v)
#define FLOAT_OF(word) __builtin_astype(word, float)
#define TEXELS(low, high) ((__global const uint *) ((ulong) (high) << 32 | (ulong) (low)))

#include "compose.cl"
#include "ui.cl"
