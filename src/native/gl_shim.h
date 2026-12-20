// SPDX-License-Identifier: GPL-3.0-only
// V7 native video path: the OpenGL ES 2 functions V7 Player and libcross2d call, without Piglet. Drawing becomes
// primitives of one UiScene (ui_raster.h), textures live in memory the GPU reads. Only what the app uses exists: one
// vertex layout through attributes 0 (position), 1 (colour) and 2 (texture coordinates), the uniform MVPMatrix, the
// blending SRC_ALPHA / ONE_MINUS_SRC_ALPHA, RGBA and RGB565 textures. The main thread only, as with Piglet.
#ifndef V7_NATIVE_GL_SHIM_H
#define V7_NATIVE_GL_SHIM_H

#include <cstddef>
#include <cstdint>

#include "ui_raster.h"

namespace native {

    // memory for textures the GPU reads; a release comes when no work that could read it is running
    class TextureMemory {
    public:
        virtual ~TextureMemory() = default;

        virtual void *take(size_t bytes) = 0;   // aligned to 256; nullptr: none left

        virtual void give(void *p) = 0;

        // Before memory that earlier pictures may read is given back or written again: returns when none of them is
        // being made any more.
        virtual void settle() {}
    };

    namespace glshim {

        // before the first GL call: the screen's size and where textures go
        void start(int width, int height, TextureMemory *memory);

        // the picture being drawn (glClear starts it anew)
        UiScene &scene();

        // what is drawn from now on will be covered completely: it is not kept (glDrawArrays does nothing)
        void cover(bool on);

        bool covered();

        // the next picture: nothing drawn yet
        void nextPicture();

        struct Stats {
            uint64_t draws = 0, ignored = 0, uploads = 0, uploadedBytes = 0, refusedTextures = 0;
            size_t textures = 0, textureBytes = 0;
        };

        const Stats &stats();

        // glReadPixels: the PC preview answers it with the picture as the kernel would draw it
        extern void (*readPixels)(int x, int y, int width, int height, void *rgba);
    }
}

#endif
