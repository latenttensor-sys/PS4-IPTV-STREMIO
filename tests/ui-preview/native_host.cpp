// SPDX-License-Identifier: GPL-3.0-only
// v7_ui_preview_native (PREVIEW_NATIVE=1): the same interface drawn by the console's native path (src/native/gl_shim.cpp + ui.cl as C++)
// instead of the PC's OpenGL: the pictures of both previews are compared (compare_native.py).
#include <cstdio>
#include <cstdlib>

#include "native/gl_shim.h"
#include "native/host_ui.h"

namespace {
    struct HostMemory : native::TextureMemory {
        void *take(size_t bytes) override { return aligned_alloc(256, (bytes + 255) & ~(size_t) 255); }

        void give(void *p) override { free(p); }
    } memory;

    void read(int x, int y, int w, int h, void *out) {
        native::UiScene scene = native::glshim::scene();
        scene.finish();
        std::vector<uint32_t> picture;
        nativeui::draw(scene, picture, (uint32_t) scene.width());
        auto *bytes = static_cast<uint8_t *>(out);
        for (int row = 0; row < h; row++) {
            for (int i = 0; i < w; i++) {
                const uint32_t v = picture[(size_t) (scene.height() - 1 - y - row) * scene.width() + x + i];
                *bytes++ = (uint8_t) (v >> 16), *bytes++ = (uint8_t) (v >> 8), *bytes++ = (uint8_t) v, *bytes++ = (uint8_t) (v >> 24);
            }
        }
        printf("native: %zu primitives, %zu bin words, %zu textures %.1f MB\n", scene.count(), scene.bins().size(),
               native::glshim::stats().textures, (double) native::glshim::stats().textureBytes / 1048576);
    }

}

void v7_preview_native_start() {   // before the app's first GL call
    native::glshim::start(1920, 1080, &memory);
    native::glshim::readPixels = read;
}

void v7_preview_next() { native::glshim::nextPicture(); }
