// SPDX-License-Identifier: GPL-3.0-only
// What the native lab's steps share: the screen, the GPU, the controller, memory for sources, the results so far.
#pragma once

#include <string>

#include "display.h"
#include "lab_io.h"

namespace lab {

    struct Lab {
        Display display;
        gpu::Gpu gpu;
        Input input;
        bool displayOk = false, gpuOk = false;
        platform::Memory scratch;       // the processor's cached memory the GPU reads: tables, codes, sources, UI
        size_t scratchUsed = 0;
        int stepNumber = 0, stepCount = 0;
        std::string stepTitle;

        // GPU-visible memory from the scratch block (16-byte aligned, 64 KiB granularity), nullptr when full
        void *take(size_t bytes);
        void releaseAll() { scratchUsed = 0; }

        // a status screen: the test card (by the GPU if it works, else drawn by the processor) and text lines
        void status(const std::string &line1, const std::string &line2 = "", const std::string &line3 = "");

        // runs compose.cl's card into buffer `index` of a group; verify: compare rows with the processor's result
        bool card(Group &g, int index, bool pq, bool verify, std::string &detail);
    };

    Lab &theLab();

    // compose.cl on the GPU into a display buffer, the same arguments as the processor's check
    struct ComposeJob {
        const uint8_t *luma = nullptr, *cb = nullptr, *cr = nullptr;
        const uint32_t *table = nullptr, *ui = nullptr;
        uint32_t *out = nullptr;
        uint32_t fmt = 0, lumaPitch = 0, chromaPitch = 0, srcW = 0, srcH = 0, outPitch = 0, outW = 0, outH = 0,
                outFormat = 0, uiPitch = 0;
        native::Placement placement;
    };

    bool composeGpu(gpu::Gpu &g, const ComposeJob &job, bool trace, std::string &error);

    // rows of the GPU's output equal to the processor's (host_compose.h); detail: the first difference
    bool composeCheck(const ComposeJob &job, const uint32_t *rows, int rowCount, std::string &detail);

#ifdef LAB_MEDIA
    std::string mediaDecodeBench(int threads);
    std::string mediaPlay(bool pqWanted);
    std::string mediaCores();
#endif
}
