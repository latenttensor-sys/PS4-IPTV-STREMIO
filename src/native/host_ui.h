// SPDX-License-Identifier: GPL-3.0-only
// src/native/ui.cl compiled as C++ for the processor (PC tests and the PC preview only).
#pragma once

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <vector>

#include "ui_raster.h"

#define V7_HOST_CL

namespace nativeui {

    typedef unsigned char uchar;
    typedef unsigned int uint;

    struct Item {
        uint groupX = 0, groupY = 0, item = 0;
    };

    inline thread_local Item current;

    inline float floatOf(uint word) {
        float v;
        memcpy(&v, &word, 4);
        return v;
    }

#define KERNEL inline
#define INLINE inline
#define __global
#define __constant
#define restrict __restrict
#define GROUP_X() (current.groupX)
#define GROUP_Y() (current.groupY)
#define ITEM() (current.item)
#define RECIPROCAL(v) (1.0f / (v))
#define FLOAT_OF(word) floatOf(word)
#define TEXELS(low, high) (reinterpret_cast<const uint *>((uintptr_t) (high) << 32 | (uintptr_t) (low)))
#include "ui.cl"
    constexpr unsigned KERNEL_UP_FLAGS = UP_FLAGS;
    constexpr unsigned KERNEL_UP_X = UP_X;
    constexpr unsigned KERNEL_UP_Y = UP_Y;
    constexpr unsigned KERNEL_UP_COLOUR = UP_COLOUR;
    constexpr unsigned KERNEL_UP_EDGE = UP_EDGE;
    constexpr unsigned KERNEL_UP_SHADE = UP_SHADE;
    constexpr unsigned KERNEL_UP_UV = UP_UV;
    constexpr unsigned KERNEL_UP_TEXTURE = UP_TEXTURE;
    constexpr unsigned KERNEL_UP_TEXTURE_SIZE = UP_TEXTURE_SIZE;
    constexpr unsigned KERNEL_UP_TEXTURE_PITCH = UP_TEXTURE_PITCH;
    constexpr unsigned KERNEL_UP_WORDS = UP_WORDS;
    constexpr unsigned KERNEL_UF_TRIANGLE = UF_TRIANGLE;
    constexpr unsigned KERNEL_UF_TEXTURE = UF_TEXTURE;
    constexpr unsigned KERNEL_UF_NEAREST = UF_NEAREST;
    constexpr unsigned KERNEL_UF_REPEAT = UF_REPEAT;
    constexpr unsigned KERNEL_UF_SHADED = UF_SHADED;
    constexpr unsigned KERNEL_UF_REPLACE = UF_REPLACE;
    constexpr unsigned KERNEL_UF_PREMULTIPLIED = UF_PREMULTIPLIED;
    constexpr unsigned KERNEL_UF_CLOSED0 = UF_CLOSED0;
    constexpr unsigned KERNEL_UI_BIN = UI_BIN;
#undef UP_FLAGS
#undef UP_X
#undef UP_Y
#undef UP_COLOUR
#undef UP_EDGE
#undef UP_SHADE
#undef UP_UV
#undef UP_TEXTURE
#undef UP_TEXTURE_SIZE
#undef UP_TEXTURE_PITCH
#undef UP_WORDS
#undef UF_TRIANGLE
#undef UF_TEXTURE
#undef UF_NEAREST
#undef UF_REPEAT
#undef UF_SHADED
#undef UF_REPLACE
#undef UF_PREMULTIPLIED
#undef UF_CLOSED0
#undef UI_BIN
    static_assert(KERNEL_UP_FLAGS == (unsigned) native::UP_FLAGS, "ui.cl and ui_raster.h");
    static_assert(KERNEL_UP_X == (unsigned) native::UP_X, "ui.cl and ui_raster.h");
    static_assert(KERNEL_UP_Y == (unsigned) native::UP_Y, "ui.cl and ui_raster.h");
    static_assert(KERNEL_UP_COLOUR == (unsigned) native::UP_COLOUR, "ui.cl and ui_raster.h");
    static_assert(KERNEL_UP_EDGE == (unsigned) native::UP_EDGE, "ui.cl and ui_raster.h");
    static_assert(KERNEL_UP_SHADE == (unsigned) native::UP_SHADE, "ui.cl and ui_raster.h");
    static_assert(KERNEL_UP_UV == (unsigned) native::UP_UV, "ui.cl and ui_raster.h");
    static_assert(KERNEL_UP_TEXTURE == (unsigned) native::UP_TEXTURE, "ui.cl and ui_raster.h");
    static_assert(KERNEL_UP_TEXTURE_SIZE == (unsigned) native::UP_TEXTURE_SIZE, "ui.cl and ui_raster.h");
    static_assert(KERNEL_UP_TEXTURE_PITCH == (unsigned) native::UP_TEXTURE_PITCH, "ui.cl and ui_raster.h");
    static_assert(KERNEL_UP_WORDS == (unsigned) native::UP_WORDS, "ui.cl and ui_raster.h");
    static_assert(KERNEL_UF_TRIANGLE == (unsigned) native::UF_TRIANGLE, "ui.cl and ui_raster.h");
    static_assert(KERNEL_UF_TEXTURE == (unsigned) native::UF_TEXTURE, "ui.cl and ui_raster.h");
    static_assert(KERNEL_UF_NEAREST == (unsigned) native::UF_NEAREST, "ui.cl and ui_raster.h");
    static_assert(KERNEL_UF_REPEAT == (unsigned) native::UF_REPEAT, "ui.cl and ui_raster.h");
    static_assert(KERNEL_UF_SHADED == (unsigned) native::UF_SHADED, "ui.cl and ui_raster.h");
    static_assert(KERNEL_UF_REPLACE == (unsigned) native::UF_REPLACE, "ui.cl and ui_raster.h");
    static_assert(KERNEL_UF_PREMULTIPLIED == (unsigned) native::UF_PREMULTIPLIED, "ui.cl and ui_raster.h");
    static_assert(KERNEL_UF_CLOSED0 == (unsigned) native::UF_CLOSED0, "ui.cl and ui_raster.h");
    static_assert(KERNEL_UI_BIN == (unsigned) native::UI_BIN, "ui.cl and ui_raster.h");
#undef KERNEL
#undef INLINE
#undef __global
#undef __constant
#undef restrict
#undef GROUP_X
#undef GROUP_Y
#undef ITEM
#undef RECIPROCAL
#undef FLOAT_OF
#undef TEXELS

    // the picture of a finished scene, A8R8G8B8 with straight alpha
    inline void draw(const native::UiScene &scene, std::vector<uint32_t> &out, uint32_t pitch) {
        const uint w = (uint) scene.width(), h = (uint) scene.height();
        out.assign((size_t) pitch * h, 0);
        const std::vector<uint32_t> none(native::UP_WORDS, 0);
        const uint32_t *prims = scene.words().empty() ? none.data() : scene.words().data();
        for (uint gy = 0; gy < (h + 7) / 8; gy++) {
            for (uint gx = 0; gx < (w + 7) / 8; gx++) {
                for (uint i = 0; i < 64; i++) {
                    current = {gx, gy, i};
                    ui(prims, scene.bins().data(), out.data(), pitch, w, h, scene.binsX(), scene.clearColour());
                }
            }
        }
    }
}
