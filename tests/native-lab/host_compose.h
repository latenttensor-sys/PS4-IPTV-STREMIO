// SPDX-License-Identifier: GPL-3.0-only
// src/native/compose.cl compiled as C++ for the processor: the PC tests, and on the console the native lab's check of
// the GPU's rows. A dispatch runs the items one after the other (rows: only the ones asked for).
#pragma once

#include <cstdint>

#define V7_HOST_CL

namespace nativecl {

    typedef unsigned char uchar;
    typedef unsigned int uint;
    typedef unsigned long ulong;

    struct Item {
        uint groupX = 0, groupY = 0, item = 0;
    };

    inline thread_local Item current;

#define KERNEL inline
#define INLINE inline
#define __global
#define restrict __restrict
#define GROUP_X() (current.groupX)
#define GROUP_Y() (current.groupY)
#define ITEM() (current.item)
#include "../../src/native/compose.cl"
#undef KERNEL
#undef INLINE
#undef __global
#undef restrict
#undef GROUP_X
#undef GROUP_Y
#undef ITEM
// compose_tables.h has the same numbers as enums in namespace native
#undef NC_YUV
#undef NC_GAMUT
#undef NC_FLAGS
#undef NC_LUT1
#undef NC_LUT2
#undef NC_LUT3
#undef NC_WORDS
#undef NC_LUT4
#undef NC_LUT5
#undef NC_SCENE
#undef NC_LUMA
#undef NC_LUMA_OUT
#undef NC_TONE
#undef NC_SQUEEZE
#undef NC_KNEE
#undef NC_DITHER
#undef NC_NO_GAMUT
#undef NC_PASSTHROUGH
#undef NC_LINEAR_MAX
#undef NF_INTERLEAVED
#undef NF_WIDE
#undef NF_MSB
#undef NO_ARGB8
#undef NO_ABGR8
#undef NO_A2RGB10

    // rows [firstRow, firstRow + rows) of a grid of groupsX x (any) groups
    template<typename Run>
    inline void dispatchRows(uint groupsX, uint firstRow, uint rows, Run run) {
        for (uint y = firstRow; y < firstRow + rows; y++) {
            for (uint x = 0; x < groupsX; x++) {
                for (uint i = 0; i < 64; i++) {
                    current = Item{x, y, i};
                    run();
                }
            }
        }
    }
}
