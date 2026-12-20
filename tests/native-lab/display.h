// SPDX-License-Identifier: GPL-3.0-only
// The native lab's screen: VideoOut display buffers in the GPU's fast memory (an SDR group at indices 0-2, a BT.2020 PQ
// group at 3-5), flips paced by the vertical blank, the GPU (compose.cl) and text drawn by the processor.
#pragma once

#include <cstdint>
#include <string>

#include "../../src/native/compose_tables.h"
#include "../../src/native/video_out.h"
#include "../gpu-lab/gpu.h"

namespace lab {

    struct Group {
        int id = -1;                  // VideoOut's group, -1: not registered
        int first = 0;                // the first buffer index
        uint32_t voFormat = 0;        // VO_*
        uint32_t outFormat = 0;       // NO_* for compose.cl
        platform::Memory memory[3];
        uint32_t *pixels(int i) const { return reinterpret_cast<uint32_t *>(memory[i].data); }
    };

    class Display {
    public:
        native::VideoOut vo;
        int width = 1920, height = 1080, pitch = 1920;   // pixels
        Group sdr, pq;
        int64_t serial = 0;
        int shown = -1;               // the buffer index on screen

        bool open(std::string &info, std::string &error);

        bool registerGroup(Group &g, uint32_t voFormat, uint32_t outFormat, int first, std::string &error);

        // a buffer of the group that is neither on screen nor waiting for a flip
        int nextBuffer(const Group &g) const;

        // flips buffer `index` (absolute) on the next vertical blank and waits until it is shown
        bool show(int index, double timeout = 0.5);

        // flips without waiting (pacing: the caller waits on the vertical blank)
        bool submit(int index);
    };

    // ---- text: drawn by the processor (write-only: no reads of the GPU's memory) -------------------------------------
    // word: the pixel as stored in the buffer. scale: 1 or 2. Returns the width drawn.
    int drawText(uint32_t *buffer, int pitch, int width, int height, int x, int y, const char *text, uint32_t word,
                 int scale = 1);

    int textWidth(const char *text, int scale = 1);

    // a filled rectangle
    void fillRect(uint32_t *buffer, int pitch, int x, int y, int w, int h, uint32_t word);

    // the word of a grey / colour for a format (10-bit codes)
    uint32_t pixelWord(uint32_t outFormat, uint32_t r10, uint32_t g10, uint32_t b10);

    // ---- the controller ----------------------------------------------------------------------------------------------
    // Looked up at run time (not linked). open(): the system's user service and the first user's pad.
    struct Input {
        bool open(std::string &info);
        bool isOpen() const { return handle >= 0; }
        // waits for CROSS (1) or CIRCLE (0) up to `seconds`; -1 when nothing was pressed (or no pad)
        int ask(double seconds);
        uint32_t buttons();
        int handle = -1;
        int32_t (*read)(int32_t, void *) = nullptr;
    };
}
