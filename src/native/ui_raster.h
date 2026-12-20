// SPDX-License-Identifier: GPL-3.0-only
// V7 native video path: one picture of the interface as primitives for ui.cl, sorted into squares of 32 x 32 pixels.
// gl_shim.cpp adds what the app draws (OpenGL ES vertices and state), screen.cpp sends it to the GPU. No system calls:
// the PC tests drive it.
#ifndef V7_NATIVE_UI_RASTER_H
#define V7_NATIVE_UI_RASTER_H

#include <cstddef>
#include <cstdint>
#include <vector>

namespace native {

    // the same numbers as ui.cl
    enum : uint32_t {
        UP_FLAGS = 0, UP_X = 1, UP_Y = 2, UP_COLOUR = 3, UP_EDGE = 4, UP_SHADE = 13, UP_UV = 25, UP_TEXTURE = 31,
        UP_TEXTURE_SIZE = 33, UP_TEXTURE_PITCH = 34, UP_WORDS = 36
    };
    enum : uint32_t {
        UF_TRIANGLE = 1, UF_TEXTURE = 2, UF_NEAREST = 4, UF_REPEAT = 8, UF_SHADED = 16, UF_REPLACE = 32,
        UF_PREMULTIPLIED = 64, UF_CLOSED0 = 256
    };
    constexpr int UI_BIN = 32;

    struct UiTexture {
        const uint32_t *texels = nullptr;   // where the GPU reads them (nullptr: none); R in the low byte
        int width = 0, height = 0, pitch = 0;   // pitch: texels
        uint32_t generation = 0;            // changes with the content
        bool nearest = false, repeat = false, opaque = false;   // opaque: every texel's alpha is 255
    };

    struct UiVertex {
        float x = 0, y = 0;                 // screen pixels, y down
        uint8_t rgba[4] = {255, 255, 255, 255};
        float u = 0, v = 0;                 // 0 .. 1
    };

    struct UiRect {
        int x0 = 0, y0 = 0, x1 = 0, y1 = 0;   // end exclusive
    };

    class UiScene {
    public:
        void begin(int width, int height);   // an empty picture: nothing under it (the video shows)

        // everything before is covered: rgba = OpenGL's order, 0 = nothing
        void clear(uint32_t rgba);

        // triangles (3 vertices each); blend = false: the pixels are replaced (and opaque)
        void triangles(const UiVertex *v, size_t count, const UiTexture *texture, bool blend, const UiRect &clip);

        // a premultiplied B G R A picture (mpv's subtitles), 1:1 at (x, y), under everything drawn so far
        void underlay(const UiTexture &texture, int x, int y);

        // sorts everything into the squares; after it words() and bins() are what the kernel reads
        void finish();

        bool empty() const { return primitives.empty() && background == 0; }   // only the video

        const std::vector<uint32_t> &words() const { return primitives; }

        const std::vector<uint32_t> &bins() const { return binWords; }

        uint32_t clearColour() const { return background; }

        uint32_t binsX() const { return (uint32_t) columns; }

        size_t count() const { return primitives.size() / UP_WORDS; }

        uint64_t hash() const;   // of everything that decides the pixels

        int width() const { return w; }

        int height() const { return h; }

    private:
        int w = 0, h = 0, columns = 0, rows = 0;
        uint32_t background = 0;
        std::vector<uint32_t> primitives, generations, binWords, binCounts;
        std::vector<uint8_t> covers;   // per primitive: opaque wherever its range is (a rectangle)

        void triangle(const UiVertex *v, const UiTexture *texture, bool blend, const UiRect &clip);

        bool rectangle(const UiVertex *v, const UiTexture *texture, bool blend, const UiRect &clip);

        uint32_t *add(uint32_t flags, const UiRect &range, const UiTexture *texture, bool cover);

        void shade(uint32_t *p, const UiVertex &a, const UiVertex &b, const UiVertex &c, const UiTexture *texture);

        template<typename Visit>
        void visitBins(const uint32_t *p, Visit visit) const;
    };
}

#endif
