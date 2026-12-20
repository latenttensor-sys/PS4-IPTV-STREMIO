// SPDX-License-Identifier: GPL-3.0-only
// NATIVE5: lets the PC tests compile src/player/gpu/select.cl as C++ (as host_cl.h does for one kernel file), in its
// own namespace hostsel: its helpers have the same names as paint.cl's. A dispatch runs the items one after the other.

#pragma once

#include <cstdint>
#include <cstdlib>

#include "../../src/player/gpu/select_layout.h"

#ifndef V7_HOST_CL
#define V7_HOST_CL
#endif

namespace hostsel {

    typedef unsigned char uchar;
    typedef unsigned int uint;

    struct Item {
        uint groupX = 0, groupY = 0, item = 0;
    };

    inline thread_local Item current;

    template<typename Run>
    inline void dispatch(uint groupsX, uint groupsY, Run run) {
        for (uint y = 0; y < groupsY; y++) {
            for (uint x = 0; x < groupsX; x++) {
                for (uint i = 0; i < 64; i++) {
                    current = Item{x, y, i};
                    run();
                }
            }
        }
    }

#define KERNEL inline
#define INLINE inline
#define __global
#define restrict __restrict
#define GROUP_X() (current.groupX)
#define GROUP_Y() (current.groupY)
#define ITEM() (current.item)

#include "../../src/player/gpu/select.cl"

#undef KERNEL
#undef INLINE
#undef __global
#undef restrict
#undef GROUP_X
#undef GROUP_Y
#undef ITEM
#undef ONE_AT_A_TIME
}
