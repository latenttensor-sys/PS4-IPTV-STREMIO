// SPDX-License-Identifier: GPL-3.0-only
#include "display.h"

#include <algorithm>
#include <cstring>

#include "font_gen.h"
#include "lab_io.h"

#include <orbis/libkernel.h>
#include <orbis/Sysmodule.h>

namespace platform {
    int labLoadedModule(const char *name);
    void *labFind(int module, const char *name);
}

namespace lab {

    bool Display::open(std::string &info, std::string &error) {
        native::setTrace(&platform::trace);
        if (!vo.load(info, error)) {
            return false;
        }
        const int rc = vo.open();
        if (rc < 0) {
            char text[64];
            snprintf(text, sizeof(text), "sceVideoOutOpen: 0x%08x", (unsigned) rc);
            error = text;
            return false;
        }
        native::Resolution r;
        if (vo.resolution(r) == 0 && r.fullWidth >= 1280 && r.fullWidth <= 3840 && r.fullHeight >= 720
            && r.fullHeight <= 2160) {
            width = r.fullWidth;
            height = r.fullHeight;
        }
        pitch = (width + 63) & ~63;
        return true;
    }

    bool Display::registerGroup(Group &g, uint32_t voFormat, uint32_t outFormat, int first, std::string &error) {
        if (g.id >= 0) {
            return true;
        }
        void *addresses[3];
        const size_t bytes = (size_t) pitch * height * 4;
        for (int i = 0; i < 3; i++) {
            if (!g.memory[i].data && !platform::map(true, bytes, g.memory[i], error)) {
                return false;
            }
            memset(g.memory[i].data, 0, bytes);   // write-combined: writing is fast
            addresses[i] = g.memory[i].data;
        }
        platform::fence();
        const int rc = vo.registerBuffers(first, addresses, 3, voFormat, (uint32_t) width, (uint32_t) height,
                                          (uint32_t) pitch);
        if (rc < 0) {
            char text[64];
            snprintf(text, sizeof(text), "sceVideoOutRegisterBuffers: 0x%08x", (unsigned) rc);
            error = text;
            return false;
        }
        g.id = rc;
        g.first = first;
        g.voFormat = voFormat;
        g.outFormat = outFormat;
        return true;
    }

    int Display::nextBuffer(const Group &g) const {
        for (int i = 0; i < 3; i++) {
            const int index = g.first + (shown - g.first + 1 + i + 3) % 3;
            if (index != shown) {
                return index;
            }
        }
        return g.first;
    }

    bool Display::submit(int index) {
        platform::fence();
        const int rc = vo.flip(index, ++serial);
        if (rc < 0) {
            lab::log("flip of buffer %d refused: 0x%08x", index, (unsigned) rc);
            return false;
        }
        shown = index;
        return true;
    }

    bool Display::show(int index, double timeout) {
        if (!submit(index)) {
            return false;
        }
        const bool ok = vo.waitFlip(serial, timeout);
        platform::submitDone();   // the system expects it regularly from a process that owns the GPU
        return ok;
    }

    // ---- text ------------------------------------------------------------------------------------------------------

    int textWidth(const char *text, int scale) {
        int w = 0;
        for (const char *p = text; *p; p++) {
            const int c = (unsigned char) *p;
            w += (c >= labfont::FIRST && c < labfont::FIRST + labfont::COUNT ? labfont::ADVANCE[c - labfont::FIRST]
                                                                          : labfont::ADVANCE[0]) * scale;
        }
        return w;
    }

    int drawText(uint32_t *buffer, int pitch, int width, int height, int x, int y, const char *text, uint32_t word,
                 int scale) {
        const int start = x;
        for (const char *p = text; *p; p++) {
            int c = (unsigned char) *p;
            if (c < labfont::FIRST || c >= labfont::FIRST + labfont::COUNT) {
                c = '?';
            }
            const uint8_t *glyph = labfont::GLYPHS[c - labfont::FIRST];
            for (int gy = 0; gy < labfont::CELL_H * scale; gy++) {
                const int yy = y + gy;
                if (yy < 0 || yy >= height) continue;
                for (int gx = 0; gx < labfont::CELL_W * scale; gx++) {
                    const int xx = x + gx;
                    if (xx < 0 || xx >= width) continue;
                    if (glyph[(gy / scale) * labfont::CELL_W + gx / scale] >= 112) {
                        buffer[(size_t) yy * pitch + xx] = word;
                    }
                }
            }
            x += labfont::ADVANCE[c - labfont::FIRST] * scale;
        }
        return x - start;
    }

    void fillRect(uint32_t *buffer, int pitch, int x, int y, int w, int h, uint32_t word) {
        for (int yy = y; yy < y + h; yy++) {
            uint32_t *row = buffer + (size_t) yy * pitch + x;
            for (int xx = 0; xx < w; xx++) {
                row[xx] = word;
            }
        }
    }

    uint32_t pixelWord(uint32_t outFormat, uint32_t r, uint32_t g, uint32_t b) {
        if (outFormat == native::NO_A2RGB10) {
            return 0xc0000000u | r << 20 | g << 10 | b;
        }
        r >>= 2, g >>= 2, b >>= 2;
        return outFormat == native::NO_ARGB8 ? 0xff000000u | r << 16 | g << 8 | b : 0xff000000u | b << 16 | g << 8 | r;
    }

    // ---- the controller --------------------------------------------------------------------------------------------

    bool Input::open(std::string &info) {
        if (handle >= 0) {
            return true;
        }
        char text[256];
        platform::trace("BEFORE sceSysmoduleLoadModuleInternal(USER_SERVICE)");
        int rc = sceSysmoduleLoadModuleInternal(ORBIS_SYSMODULE_INTERNAL_USER_SERVICE);
        platform::trace("AFTER sceSysmoduleLoadModuleInternal(USER_SERVICE) rc=0x%08x", (unsigned) rc);
        platform::trace("BEFORE sceSysmoduleLoadModuleInternal(PAD)");
        rc = sceSysmoduleLoadModuleInternal(ORBIS_SYSMODULE_INTERNAL_PAD);
        platform::trace("AFTER sceSysmoduleLoadModuleInternal(PAD) rc=0x%08x", (unsigned) rc);
        const int users = platform::labLoadedModule("libSceUserService"), pads = platform::labLoadedModule("libScePad");
        int32_t (*initUsers)(void *) = nullptr, (*initialUser)(int32_t *) = nullptr;
        int32_t (*padInit)() = nullptr, (*padOpen)(int32_t, int32_t, int32_t, void *) = nullptr;
        void *a;
        a = platform::labFind(users, "sceUserServiceInitialize"); memcpy(&initUsers, &a, sizeof(a));
        a = platform::labFind(users, "sceUserServiceGetInitialUser"); memcpy(&initialUser, &a, sizeof(a));
        a = platform::labFind(pads, "scePadInit"); memcpy(&padInit, &a, sizeof(a));
        a = platform::labFind(pads, "scePadOpen"); memcpy(&padOpen, &a, sizeof(a));
        a = platform::labFind(pads, "scePadReadState"); memcpy(&read, &a, sizeof(a));
        if (!initUsers || !initialUser || !padInit || !padOpen || !read) {
            snprintf(text, sizeof(text), "functions missing (user service %d, pad %d)", users, pads);
            info = text;
            return false;
        }
        struct { int32_t priority; } param = {767};   // as SDL: the lowest FIFO priority
        platform::trace("BEFORE sceUserServiceInitialize");
        const int u = initUsers(&param);
        platform::trace("AFTER sceUserServiceInitialize rc=0x%08x", (unsigned) u);
        int32_t user = -1;
        const int g = initialUser(&user);
        platform::trace("sceUserServiceGetInitialUser rc=0x%08x (user id not logged)", (unsigned) g);
        platform::trace("BEFORE scePadInit");
        const int pi = padInit();
        platform::trace("AFTER scePadInit rc=0x%08x", (unsigned) pi);
        platform::trace("BEFORE scePadOpen");
        const int h = padOpen(user, 0, 0, nullptr);
        platform::trace("AFTER scePadOpen rc=0x%08x", (unsigned) h);
        snprintf(text, sizeof(text), "user service 0x%08x, initial user 0x%08x, pad init 0x%08x, pad open 0x%08x",
                 (unsigned) u, (unsigned) g, (unsigned) pi, (unsigned) h);
        info = text;
        if (h < 0) {
            return false;
        }
        handle = h;
        return true;
    }

    uint32_t Input::buttons() {
        if (handle < 0 || read == nullptr) {
            return 0;
        }
        alignas(16) uint8_t data[256] = {};
        if (read(handle, data) != 0) {
            return 0;
        }
        uint32_t b;
        memcpy(&b, data, 4);
        return b;
    }

    int Input::ask(double seconds) {
        if (handle < 0) {
            return -1;
        }
        const double until = now() + seconds;
        // a button already held (from the last answer) must be let go first
        while (now() < until && (buttons() & 0x6000u) != 0) {
            sceKernelUsleep(20000);
        }
        while (now() < until) {
            const uint32_t b = buttons();
            if (b & 0x4000u) return 1;   // CROSS
            if (b & 0x2000u) return 0;   // CIRCLE
            sceKernelUsleep(20000);
        }
        return -1;
    }
}
