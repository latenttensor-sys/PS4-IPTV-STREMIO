// SPDX-License-Identifier: GPL-3.0-only
// V7 Native Lab (NATIVE cycle): V7's next video path measured on the console, without SDL and without Piglet, in the
// package category that gives 4608 MiB of direct memory (gd, NEXT4 profile D). Not V7 Player: nothing of the app, no
// network, no user data. One launch runs every step not done yet; a crash ends only its step (quarantined), the next
// launch goes on. Results: /data/V7NAT and the USB stick (V7-NATIVE-<title>-*).
//
//   VNAT00001 (core)   the console's own video output, the GPU compositor into it, output refresh rates, HDR (PQ)
//                      output, Sony's HEVC decoders (queries only), Piglet under gd step by step
//   VNAT00002 (media)  4K HEVC Main10 decoded by FFmpeg into GPU-visible memory and shown natively (HDR or SDR)
//   VNAT00003 (media)  the same with the "7 CPU" package attribute
#include <algorithm>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <functional>
#include <vector>

#include <orbis/libkernel.h>

#include "../../src/native/heap_ps4.h"
#include "host_compose.h"
#include "probes.h"
#include "stages.h"

#ifndef LAB_TITLE
#error LAB_TITLE
#endif
#ifndef LAB_BUILD
#error LAB_BUILD
#endif

// the C / C++ heap's direct memory (src/native/heap_ps4.c); FFmpeg's pictures live in their own pool, not here
#ifdef LAB_MEDIA
uint64_t v7_heap_direct_bytes = 1024ull << 20;   // declared extern "C" in heap_ps4.h
#else
uint64_t v7_heap_direct_bytes = 256ull << 20;
#endif

namespace platform {
    int labLoadedModule(const char *name);
    void *labFind(int module, const char *name);
    std::string hideSplash();
}

namespace lab {

    Lab &theLab() {
        static Lab lab;
        return lab;
    }

    void *Lab::take(size_t bytes) {
        bytes = (bytes + 0xffff) & ~(size_t) 0xffff;
        if (scratch.data == nullptr || scratchUsed + bytes > scratch.bytes) {
            return nullptr;
        }
        void *p = scratch.data + scratchUsed;
        scratchUsed += bytes;
        return p;
    }

    static std::string hex(int rc) {
        char t[16];
        snprintf(t, sizeof(t), "0x%08x", (unsigned) rc);
        return t;
    }

    static std::string fmt(const char *format, ...) __attribute__((format(printf, 1, 2)));

    static std::string fmt(const char *format, ...) {   // any length (4K results are long)
        va_list a, b;
        va_start(a, format);
        va_copy(b, a);
        const int n = vsnprintf(nullptr, 0, format, a);
        va_end(a);
        std::string t((size_t) std::max(n, 0) + 1, 0);
        vsnprintf(&t[0], t.size(), format, b);
        va_end(b);
        t.pop_back();
        return t;
    }

    // ---- the GPU compositor ------------------------------------------------------------------------------------------

    static uint64_t addr(const void *p) { return (uint64_t) (uintptr_t) p; }

    bool composeGpu(gpu::Gpu &g, const ComposeJob &j, bool trace, std::string &error) {
        gpukernels::ComposeArgs a;
        a.luma = addr(j.luma), a.cb = addr(j.cb), a.cr = addr(j.cr ? j.cr : j.cb), a.table = addr(j.table);
        a.ui = addr(j.ui ? j.ui : j.table), a.out = addr(j.out);
        a.fmt = j.fmt, a.lumaPitch = j.lumaPitch, a.chromaPitch = j.chromaPitch, a.srcW = j.srcW, a.srcH = j.srcH;
        a.stepX = j.placement.stepX, a.stepY = j.placement.stepY, a.dstX = j.placement.x, a.dstY = j.placement.y;
        a.dstW = j.placement.w, a.dstH = j.placement.h, a.outPitch = j.outPitch, a.outW = j.outW;
        a.outFormat = j.outFormat, a.taps = j.placement.taps, a.uiPitch = j.ui ? j.uiPitch : 0;
        gpu::Options o;
        o.trace = trace;
        g.begin(o);
        g.dispatch(gpukernels::compose, a, (j.outW + 63) / 64, j.outH);
        return g.run(error);
    }

    bool composeCheck(const ComposeJob &j, const uint32_t *rowsOut, int rowCount, std::string &detail) {
        std::vector<uint32_t> want((size_t) j.outPitch * j.outH, 0), got(j.outW);
        const uint32_t rows[] = {0, 1, j.outH / 3, j.outH / 2, j.outH / 2 + 1, (j.outH * 7) / 8, j.outH - 2, j.outH - 1};
        (void) rowsOut;
        for (int r = 0; r < rowCount && r < 8; r++) {
            const uint32_t y = rows[r];
            nativecl::dispatchRows((j.outW + 63) / 64, y, 1, [&] {
                nativecl::compose(j.luma, j.cb, j.cr ? j.cr : j.cb, j.table, j.ui, want.data(), j.fmt, j.lumaPitch,
                                  j.chromaPitch, j.srcW, j.srcH, j.placement.stepX, j.placement.stepY, j.placement.x,
                                  j.placement.y, j.placement.w, j.placement.h, j.outPitch, j.outW, j.outFormat,
                                  j.placement.taps, j.ui ? j.uiPitch : 0);
            });
            memcpy(got.data(), j.out + (size_t) y * j.outPitch, j.outW * 4);   // one read of the GPU's memory
            for (uint32_t x = 0; x < j.outW; x++) {
                if (got[x] != want[(size_t) y * j.outPitch + x]) {
                    detail = fmt("row %u pixel %u: GPU %08x, processor %08x", y, x, got[x],
                                 want[(size_t) y * j.outPitch + x]);
                    return false;
                }
            }
        }
        detail = fmt("%d rows equal", std::min(rowCount, 8));
        return true;
    }

    bool Lab::card(Group &g, int index, bool pq, bool verify, std::string &detail) {
        static uint32_t *cached[2] = {nullptr, nullptr};   // the codes stay in the scratch block (taken once)
        uint32_t *&codes = cached[pq ? 1 : 0];
        if (codes == nullptr) {
            const std::vector<uint32_t> c = native::cardCodes(pq);
            codes = static_cast<uint32_t *>(take(c.size() * 4));
            if (codes == nullptr) {
                detail = "no scratch memory";
                return false;
            }
            memcpy(codes, c.data(), c.size() * 4);
        }
        const uint32_t w = (uint32_t) display.width, h = (uint32_t) display.height;
        gpukernels::CardArgs a;
        a.codes = addr(codes);
        a.out = addr(g.pixels(index - g.first));
        a.outPitch = (uint32_t) display.pitch;
        a.outW = w;
        a.outFormat = g.outFormat;
        a.stepMul = ((16u << 16) + w - 1) / w;
        a.barMul = ((8u << 16) + w - 1) / w;
        a.rampMul = ((1023u << 16) + w - 2) / (w - 1);
        a.bandMul = ((4u << 16) + h - 1) / h;
        a.checkerW = w / 8;
        gpu::Options o;
        o.trace = verify;
        gpu.begin(o);
        gpu.dispatch(gpukernels::card, a, (w + 63) / 64, h);
        std::string error;
        if (!gpu.run(error)) {
            detail = "card: " + error;
            return false;
        }
        if (!verify) {
            return true;
        }
        std::vector<uint32_t> want((size_t) display.pitch * h, 0), got(w);
        const uint32_t rows[] = {0, h / 8, h / 4 + 3, h / 2 + 1, (h * 3) / 4 + 2, h - 1};
        for (uint32_t y: rows) {
            nativecl::dispatchRows((w + 63) / 64, y, 1, [&] {
                nativecl::card(codes, want.data(), a.outPitch, w, a.outFormat, a.stepMul, a.barMul, a.rampMul,
                               a.bandMul, a.checkerW);
            });
            memcpy(got.data(), g.pixels(index - g.first) + (size_t) y * display.pitch, w * 4);
            const uint32_t *row = want.data() + (size_t) y * display.pitch;
            for (uint32_t x = 0; x < w; x++) {
                if (got[x] != row[x]) {
                    detail = fmt("card row %u pixel %u: GPU %08x, processor %08x", y, x, got[x], row[x]);
                    return false;
                }
            }
        }
        detail = fmt("card: 6 rows equal, GPU %.3f ms", gpu.gpuSeconds() * 1000);
        return true;
    }

    void Lab::status(const std::string &l1, const std::string &l2, const std::string &l3) {
        if (!displayOk || display.sdr.id < 0) {
            return;
        }
        Group &g = display.sdr;
        const int index = display.nextBuffer(g);
        uint32_t *px = g.pixels(index - g.first);
        std::string detail;
        if (!(gpuOk && card(g, index, false, false, detail))) {
            fillRect(px, display.pitch, 0, 0, display.width, display.height, pixelWord(g.outFormat, 40, 60, 120));
        }
        const uint32_t white = pixelWord(g.outFormat, 1023, 1023, 1023), band = pixelWord(g.outFormat, 20, 20, 30);
        const int y0 = display.height - 230;
        fillRect(px, display.pitch, 0, y0, display.width, 230, band);
        char head[160];
        snprintf(head, sizeof(head), "V7 Native Lab %s - step %d of %d: %s", LAB_TITLE, stepNumber, stepCount,
                 stepTitle.c_str());
        drawText(px, display.pitch, display.width, display.height, 60, y0 + 14, head, white);
        drawText(px, display.pitch, display.width, display.height, 60, y0 + 64, l1.c_str(), white);
        drawText(px, display.pitch, display.width, display.height, 60, y0 + 108, l2.c_str(), white);
        drawText(px, display.pitch, display.width, display.height, 60, y0 + 152, l3.c_str(), white);
        display.show(index);
    }

    // ---- steps -------------------------------------------------------------------------------------------------------

    [[maybe_unused]] static std::string stepEnv() {
        typedef int32_t (*DirectFree)(off_t, off_t, size_t, off_t *, size_t *);
        typedef int32_t (*FlexibleFree)(size_t *);
        const auto directFree = (DirectFree) (void *) sceKernelAvailableDirectMemorySize;
        const auto flexibleFree = (FlexibleFree) (void *) sceKernelAvailableFlexibleMemorySize;
        const size_t total = sceKernelGetDirectMemorySize();
        off_t at = 0;
        size_t largest = 0, flexible = 0;
        const int rd = directFree(0, (off_t) total, 0x4000, &at, &largest);
        const int rf = flexibleFree(&flexible);
        const int kernel = platform::labLoadedModule("libkernel");
        auto self = (void *(*)()) platform::labFind(kernel, "scePthreadSelf");
        auto getAffinity = (int (*)(void *, uint64_t *)) platform::labFind(kernel, "scePthreadGetaffinity");
        auto cpuMode = (int (*)()) platform::labFind(kernel, "sceKernelGetCpumode");
        uint64_t mask = 0;
        if (self && getAffinity) {
            getAffinity(self(), &mask);
        }
        const int mode = cpuMode ? cpuMode() : -1;
        return fmt("PASS %s; direct memory %zu MiB (largest free %zu MiB, rc %s), flexible free %zu MiB (rc %s); "
                   "main thread processors 0x%llx; sceKernelGetCpumode %d%s", platform::system().c_str(), total >> 20,
                   largest >> 20, hex(rd).c_str(), flexible >> 20, hex(rf).c_str(), (unsigned long long) mask, mode,
                   cpuMode ? "" : " (absent)");
    }

    // NATIVE1's cause, measured: what PacBrew's malloc asks the system for at the first allocation, with the return code
    // (heap_ps4.c never asks for it under gd). Expected: a refusal. Nothing is written to the memory.
    [[maybe_unused]] static std::string stepOldHeap() {
        void *base = nullptr;
        const size_t bytes = 0xa0000000;
        platform::trace("BEFORE sceKernelReserveVirtualRange(2560 MiB)");
        const int reserved = sceKernelReserveVirtualRange(&base, bytes, 0, 0x4000);
        platform::trace("AFTER sceKernelReserveVirtualRange rc=0x%08x", (unsigned) reserved);
        if (reserved != 0) {
            return "FAIL reserve " + hex(reserved);
        }
        platform::trace("BEFORE sceKernelMapNamedSystemFlexibleMemory(2560 MiB)");
        // the toolchain's header declares it without arguments
        typedef int32_t (*MapSystemFlexible)(void **, size_t, int, int, const char *);
        const auto mapSystemFlexible = (MapSystemFlexible) (void *) sceKernelMapNamedSystemFlexibleMemory;
        const int mapped = mapSystemFlexible(&base, bytes, 2, 0x10, "SceLibcHeap");
        platform::trace("AFTER sceKernelMapNamedSystemFlexibleMemory rc=0x%08x", (unsigned) mapped);
        const int freed = sceKernelMunmap(base, bytes);
        return fmt("PASS PacBrew's 2560 MiB heap mapping under this category: rc %s = %s (munmap %s)",
                   hex(mapped).c_str(), mapped == 0 ? "GRANTED (so it was not the cause)" : "REFUSED (NATIVE1's cause)",
                   hex(freed).c_str());
    }

    [[maybe_unused]] static std::string stepInput() {
        std::string info;
        const bool ok = theLab().input.open(info);
        return (ok ? "PASS " : "FAIL ") + info;
    }

    [[maybe_unused]] static std::string stepVoOpen() {
        Lab &l = theLab();
        std::string info, error;
        if (!l.display.open(info, error)) {
            return "FAIL " + info + " " + error;
        }
        native::Resolution r;
        const int rr = l.display.vo.resolution(r);
        uint64_t caps = 0;
        const int rc = l.display.vo.capability(caps);
        const double hz = l.display.vo.measureRefresh(1.5);
        if (!l.display.registerGroup(l.display.sdr, native::VO_A8R8G8B8_SRGB, native::NO_ARGB8, 0, error)) {
            return "FAIL " + info + "; " + error;
        }
        l.displayOk = true;
        // the system's start picture stays in front of every flip until the program asks for its end: after the first
        // own picture (NATIVE1 would have drawn everything behind it)
        l.status("The video output is open.");
        const std::string splash = platform::hideSplash();
        return fmt("PASS %s; %s; resolution rc %s full %dx%d pane %dx%d refresh %s screen %.0f\" flags 0x%x; capability rc "
                   "%s 0x%llx (BT.2020 PQ %s); vertical blanks measured %.3f Hz; SDR buffers %dx%d A8R8G8B8 group %d",
                   info.c_str(), splash.c_str(), hex(rr).c_str(), r.fullWidth, r.fullHeight, r.paneWidth, r.paneHeight,
                   native::refreshName(r.refreshRate), r.screenInches, r.flags, hex(rc).c_str(),
                   (unsigned long long) caps, (caps & native::CAPABILITY_BT2020_PQ) ? "yes" : "no", hz,
                   l.display.width, l.display.height, l.display.sdr.id);
    }

    [[maybe_unused]] static std::string stepVoCpu() {
        Lab &l = theLab();
        Display &d = l.display;
        Group &g = d.sdr;
        // the processor draws 3 frames of grey bars + a moving square, then 120 flips are timed
        std::vector<double> intervals;
        native::FlipStatus s;
        double last = 0;
        int late = 0;
        for (int i = 0; i < 120; i++) {
            const int index = d.nextBuffer(g);
            uint32_t *px = g.pixels(index - g.first);
            if (i < 3) {
                for (int b = 0; b < 8; b++) {
                    const uint32_t v = (uint32_t) (b * 1023 / 7);
                    fillRect(px, d.pitch, b * d.width / 8, 0, d.width / 8, d.height, pixelWord(g.outFormat, v, v, v));
                }
                drawText(px, d.pitch, d.width, d.height, 60, 60, "V7 Native Lab: the console's video output, drawn "
                         "by the processor (no SDL, no Piglet)", pixelWord(g.outFormat, 1023, 200, 0));
            }
            if (!d.show(index, 0.2)) {
                late++;
            }
            if (d.vo.flipStatus(s) == 0) {
                const double t = (double) s.processTime / 1e6;
                if (last > 0) intervals.push_back(t - last);
                last = t;
            }
        }
        std::sort(intervals.begin(), intervals.end());
        const double mid = intervals.empty() ? 0 : intervals[intervals.size() / 2] * 1000;
        const double worst = intervals.empty() ? 0 : intervals.back() * 1000;
        return fmt("%s 120 flips, %d not seen in 200 ms; flip interval median %.2f ms, worst %.2f ms; flip count %llu",
                   late == 0 ? "PASS" : "FAIL", late, mid, worst, (unsigned long long) s.count);
    }

    [[maybe_unused]] static std::string stepGpuOpen() {
        Lab &l = theLab();
        std::string info, error;
        if (!platform::openDriver(info, error)) {
            return "FAIL " + error;
        }
        if (!l.gpu.open(error)) {
            return "FAIL " + info + "; " + error;
        }
        if (!l.gpu.calibrate(error)) {
            return "FAIL " + info + "; calibrate: " + error;
        }
        l.gpuOk = true;
        return fmt("PASS %s; %s; GPU clock %.2f MHz", info.c_str(), l.gpu.stateInfo().c_str(), l.gpu.clock() / 1e6);
    }

    [[maybe_unused]] static std::string stepGpuCard() {
        Lab &l = theLab();
        Group &g = l.display.sdr;
        const int index = l.display.nextBuffer(g);
        std::string detail;
        if (!l.card(g, index, false, true, detail)) {
            return "FAIL " + detail;
        }
        drawText(g.pixels(index - g.first), l.display.pitch, l.display.width, l.display.height, 60, l.display.height - 300,
                 "Drawn by the GPU into the console's own display buffer. Bars: white yellow cyan green magenta red "
                 "blue black?", pixelWord(g.outFormat, 1023, 1023, 1023));
        drawText(g.pixels(index - g.first), l.display.pitch, l.display.width, l.display.height, 60,
                 l.display.height - 250, "X = yes, the colours are in that order     O = no", pixelWord(g.outFormat,
                 1023, 1023, 1023));
        l.display.show(index);
        const int answer = l.input.ask(25);
        return fmt("PASS %s; owner: SDR colour order %s", detail.c_str(),
                   answer == 1 ? "CORRECT" : answer == 0 ? "WRONG" : "not answered");
    }

    // a synthetic picture in the scratch memory: smooth ramps (luma) and slow chroma waves
    struct Source {
        uint8_t *luma = nullptr, *cb = nullptr, *cr = nullptr;
        uint32_t fmt = 0, lumaPitch = 0, chromaPitch = 0, w = 0, h = 0;
    };

    static bool makeSource(Source &s, uint32_t w, uint32_t h, bool interleaved, int bits, bool msb) {
        Lab &l = theLab();
        const uint32_t bytes = bits > 8 ? 2 : 1, cw = (w + 1) / 2, chh = (h + 1) / 2;
        s.w = w, s.h = h, s.fmt = native::sourceFormat(interleaved, bits, msb);
        s.lumaPitch = (w * bytes + 255) & ~255u;
        s.chromaPitch = (cw * bytes * (interleaved ? 2 : 1) + 255) & ~255u;
        s.luma = static_cast<uint8_t *>(l.take((size_t) s.lumaPitch * h));
        s.cb = static_cast<uint8_t *>(l.take((size_t) s.chromaPitch * chh));
        s.cr = interleaved ? nullptr : static_cast<uint8_t *>(l.take((size_t) s.chromaPitch * chh));
        if (!s.luma || !s.cb || (!interleaved && !s.cr)) {
            return false;
        }
        auto put = [&](uint8_t *row, uint32_t i, uint32_t v10) {
            if (bytes == 1) {
                row[i] = (uint8_t) (v10 >> 2);
            } else {
                const uint16_t v = (uint16_t) (msb ? v10 << 6 : v10);
                memcpy(row + 2 * i, &v, 2);
            }
        };
        for (uint32_t y = 0; y < h; y++) {
            uint8_t *row = s.luma + (size_t) y * s.lumaPitch;
            for (uint32_t x = 0; x < w; x++) {
                put(row, x, 64 + ((x + 2 * y) * 3 / 4 + ((x * y) >> 12)) % 877);
            }
        }
        for (uint32_t y = 0; y < chh; y++) {
            uint8_t *r1 = s.cb + (size_t) y * s.chromaPitch, *r2 = interleaved ? r1 : s.cr + (size_t) y * s.chromaPitch;
            for (uint32_t x = 0; x < cw; x++) {
                const uint32_t u = 312 + (x * 3 + y) % 400, v = 312 + (x + y * 2) % 400;
                if (interleaved) {
                    put(r1, 2 * x, u);
                    put(r1, 2 * x + 1, v);
                } else {
                    put(r1, x, u);
                    put(r2, x, v);
                }
            }
        }
        return true;
    }

    [[maybe_unused]] static std::string stepGpuCompose() {
        Lab &l = theLab();
        Display &d = l.display;
        std::string out, error;
        platform::Memory target;   // a display-sized buffer in the GPU's memory for the checks (not shown)
        if (!platform::map(true, (size_t) d.pitch * d.height * 4, target, error)) {
            return "FAIL " + error;
        }
        uint32_t *ui = static_cast<uint32_t *>(l.take((size_t) d.pitch * d.height * 4));
        if (ui == nullptr) {
            return "FAIL no scratch memory for the UI layer";
        }
        memset(ui, 0, (size_t) d.pitch * d.height * 4);
        fillRect(ui, d.pitch, 40, 40, 900, 110, 0xa0101018u);
        drawText(ui, d.pitch, d.width, d.height, 70, 70, "UI layer blended by the GPU over 4K video", 0xffffffffu);
        native::Source sdrSrc, pqSrc;
        pqSrc.matrix = native::Matrix::Bt2020, pqSrc.transfer = native::Transfer::Pq, pqSrc.bt2020 = true;
        pqSrc.peakNits = 1000;
        native::Display sdrOut, pqOut;
        sdrOut.eightBit = true;
        pqOut.pq = true;
        struct Case { const char *name; uint32_t w, h; bool inter; int bits; bool msb; bool pqSource, pqOutput, ui; };
        const Case cases[] = {
                {"1080p I420 8-bit -> SDR 8-bit", 1920, 1080, false, 8, false, false, false, false},
                {"1080p NV12 -> SDR 8-bit", 1920, 1080, true, 8, false, false, false, false},
                {"720p NV12 -> 1080p SDR (upscale)", 1280, 720, true, 8, false, false, false, false},
                {"2160p yuv420p10 PQ -> SDR tone mapped + UI", 3840, 2160, false, 10, false, true, false, true},
                {"2160p P010 PQ -> PQ 10-bit (HDR passthrough)", 3840, 2160, true, 10, true, true, true, false},
                {"DCI 4096x2160 yuv420p10 PQ -> SDR (2x2 taps)", 4096, 2160, false, 10, false, true, false, false},
                {"2160p yuv420p10 PQ -> PQ + UI (SDR UI at 203 nit)", 3840, 2160, false, 10, false, true, true, true},
        };
        int failures = 0;
        const size_t mark = l.scratchUsed;
        for (const Case &c: cases) {
            l.scratchUsed = mark;
            Source s;
            if (!makeSource(s, c.w, c.h, c.inter, c.bits, c.msb)) {
                out += fmt("%s: no memory; ", c.name);
                failures++;
                continue;
            }
            native::Tables t = native::buildTables(c.pqSource ? pqSrc : sdrSrc, c.pqOutput ? pqOut : sdrOut);
            uint32_t *table = static_cast<uint32_t *>(l.take(t.words.size() * 4));
            memcpy(table, t.words.data(), t.words.size() * 4);
            ComposeJob j;
            j.luma = s.luma, j.cb = s.cb, j.cr = s.cr, j.table = table, j.ui = c.ui ? ui : nullptr;
            j.out = reinterpret_cast<uint32_t *>(target.data);
            j.fmt = s.fmt, j.lumaPitch = s.lumaPitch, j.chromaPitch = s.chromaPitch, j.srcW = s.w, j.srcH = s.h;
            j.outPitch = (uint32_t) d.pitch, j.outW = (uint32_t) d.width, j.outH = (uint32_t) d.height;
            j.outFormat = c.pqOutput ? native::NO_A2RGB10 : native::NO_ARGB8, j.uiPitch = (uint32_t) d.pitch;
            j.placement = native::place((int) c.w, (int) c.h, 1.0, d.width, d.height);
            platform::fence();
            if (!composeGpu(l.gpu, j, true, error)) {
                out += fmt("%s: %s; ", c.name, error.c_str());
                failures++;
                if (l.gpu.stuck()) break;
                continue;
            }
            std::string detail;
            const bool same = composeCheck(j, nullptr, 8, detail);
            failures += same ? 0 : 1;
            double gpuMs = 0, worst = 0, wall = 0;
            const int reps = 10;
            for (int r = 0; r < reps && same; r++) {
                const double t0 = now();
                if (!composeGpu(l.gpu, j, false, error)) {
                    failures++;
                    break;
                }
                const double ms = l.gpu.gpuSeconds() * 1000;
                gpuMs += ms / reps, worst = std::max(worst, ms), wall += (now() - t0) * 1000 / reps;
            }
            out += fmt("%s [%s]: %s %s; GPU %.2f ms (worst %.2f), with waiting %.2f ms; ", c.name, t.summary.c_str(),
                       same ? "EXACT" : "DIFFERENT", detail.c_str(), gpuMs, worst, wall);
            // the 4K -> SDR case with the UI is shown on the screen for a moment
            if (same && c.ui && !c.pqOutput && d.sdr.id >= 0) {
                const int index = d.nextBuffer(d.sdr);
                j.out = d.sdr.pixels(index - d.sdr.first);
                if (composeGpu(l.gpu, j, false, error)) {
                    d.show(index);
                    sceKernelUsleep(1500000);
                }
            }
        }
        l.scratchUsed = mark;
        if (!l.gpu.stuck()) {
            platform::unmap(target);   // (kept after work that never ended)
        }
        return (failures ? "FAIL " : "PASS ") + out;
    }

    [[maybe_unused]] static std::string stepModeProbe() {
        uint8_t raw[32];
        const int rc = theLab().display.vo.currentMode(raw);
        std::string bytes;
        for (int i = 0; i < 32; i++) bytes += fmt("%02x", raw[i]);
        return fmt("PASS sceVideoOutGetCurrentOutputMode_ returned %s, bytes %s (size, encoding, range, colorimetry, "
                   "depth, refresh u64, resolution u64)", hex(rc).c_str(), bytes.c_str());
    }

    [[maybe_unused]] static std::string stepRefresh() {
        Lab &l = theLab();
        native::VideoOut &vo = l.display.vo;
        std::string out;
        const uint64_t rates[] = {native::REFRESH_23_98, native::REFRESH_50, native::REFRESH_59_94, native::REFRESH_ANY};
        for (uint64_t rate: rates) {
            l.status(fmt("Output refresh rate: asking for %s (the TV may go black for a moment)", native::refreshName(rate)));
            const int rc = vo.configure(native::COLORIMETRY_ANY, rate);
            sceKernelUsleep(3000000);
            const double hz = vo.measureRefresh(2.0);
            native::Resolution r;
            vo.resolution(r);
            l.status(fmt("Output refresh rate: asked %s, measured %.3f Hz", native::refreshName(rate), hz));
            out += fmt("%s: rc %s, measured %.3f Hz, reported %s; ", native::refreshName(rate), hex(rc).c_str(), hz,
                       native::refreshName(r.refreshRate));
        }
        return "PASS " + out;
    }

    [[maybe_unused]] static std::string stepHdr() {
        Lab &l = theLab();
        Display &d = l.display;
        native::VideoOut &vo = d.vo;
        uint64_t caps = 0;
        const int rcap = vo.capability(caps);
        native::Resolution before;
        vo.resolution(before);
        const int rc = vo.configure(native::COLORIMETRY_BT2020_PQ, native::REFRESH_ANY);
        sceKernelUsleep(2500000);
        native::Resolution after;
        vo.resolution(after);
        std::string error, detail;
        if (!d.registerGroup(d.pq, native::VO_A2R10G10B10_BT2020_PQ, native::NO_A2RGB10, 3, error)) {
            vo.configure(native::COLORIMETRY_ANY, native::REFRESH_ANY);
            return fmt("FAIL capability rc %s 0x%llx; configure PQ rc %s; %s", hex(rcap).c_str(),
                       (unsigned long long) caps, hex(rc).c_str(), error.c_str());
        }
        const int index = d.nextBuffer(d.pq);
        const bool exact = l.card(d.pq, index, true, true, detail);
        uint32_t *px = d.pq.pixels(index - d.pq.first);
        const uint32_t white = pixelWord(native::NO_A2RGB10, 594, 594, 594);   // 203 nit
        drawText(px, d.pitch, d.width, d.height, 60, d.height - 330, "HDR test: BT.2020 PQ 10-bit buffer. Top: grey "
                 "steps 0 ... 10000 nit. Bars at 100 nit.", white);
        drawText(px, d.pitch, d.width, d.height, 60, d.height - 280, "Question 1: did the TV switch to HDR (its HDR "
                 "sign or picture mode changed)?", white);
        drawText(px, d.pitch, d.width, d.height, 60, d.height - 230, "X = yes, HDR     O = no", white);
        d.show(index);
        sceKernelUsleep(3000000);
        const int hdrAnswer = l.input.ask(30);
        fillRect(px, d.pitch, 0, d.height - 340, d.width, 160, pixelWord(native::NO_A2RGB10, 0, 0, 0));
        drawText(px, d.pitch, d.width, d.height, 60, d.height - 280, "Question 2: bars left to right white, yellow, "
                 "cyan, green, magenta, red, blue, black?", white);
        drawText(px, d.pitch, d.width, d.height, 60, d.height - 230, "X = yes     O = no", white);
        const int colourAnswer = l.input.ask(30);
        native::Resolution during;
        vo.resolution(during);
        const int back = vo.configure(native::COLORIMETRY_ANY, native::REFRESH_ANY);
        sceKernelUsleep(2000000);
        l.status("HDR test finished: back to SDR");
        return fmt("%s capability rc %s 0x%llx (BT.2020 PQ %s); configure PQ rc %s; resolution flags before 0x%x, after "
                   "0x%x, during 0x%x; PQ buffers group %d; %s; owner: TV switched to HDR %s, PQ colour order %s; back "
                   "to SDR rc %s",
                   exact ? "PASS" : "FAIL", hex(rcap).c_str(), (unsigned long long) caps,
                   (caps & native::CAPABILITY_BT2020_PQ) ? "yes" : "no", hex(rc).c_str(), before.flags, after.flags,
                   during.flags, d.pq.id, detail.c_str(),
                   hdrAnswer == 1 ? "YES" : hdrAnswer == 0 ? "NO" : "not answered",
                   colourAnswer == 1 ? "CORRECT" : colourAnswer == 0 ? "WRONG" : "not answered", hex(back).c_str());
    }

    // ---- the runner --------------------------------------------------------------------------------------------------

    struct StepDef {
        const char *name, *title;
        std::function<std::string()> run;
        std::function<std::string()> needs;   // "" when it may run, else why it is skipped
        bool setup;                           // repeated on later launches (without the journal) once it passed
    };

    static Journal journal;

    static bool passed(const std::string &name) { return journal.get(name).result.rfind("PASS", 0) == 0; }

    static int run(int argc) {
        (void) argc;
        Lab &l = theLab();
        if (!start(LAB_TITLE, LAB_BUILD) || !journal.load(LAB_TITLE)) {
            return 98;
        }
        std::string error;
        if (!platform::map(false, 256u << 20, l.scratch, error)) {
            log("no scratch memory: %s", error.c_str());
        }
        for (const std::string &q: journal.quarantine()) {
            log("QUARANTINED %s (interrupted on an earlier launch)", q.c_str());
        }
        auto needDisplay = [&]() { return l.displayOk ? std::string() : std::string("no display (vo-open)"); };
        auto needGpu = [&]() {
            return !l.displayOk ? std::string("no display") : l.gpuOk ? std::string() : std::string("no GPU (gpu-open)");
        };
        std::vector<StepDef> steps = {
                {"env", "system and memory", stepEnv, nullptr, false},
                {"input", "the controller", stepInput, nullptr, true},
                {"vo-open", "the console's video output", stepVoOpen, nullptr, true},
#ifndef LAB_SEVEN
                {"vo-cpu", "flips drawn by the processor", stepVoCpu, needDisplay, false},
#endif
                {"gpu-open", "the GPU", stepGpuOpen, needDisplay, true},
#ifndef LAB_SEVEN
                {"gpu-card", "the GPU draws into the display buffer", stepGpuCard, needGpu, false},
                {"gpu-compose", "the compositor: 1080p, 4K, HDR, UI", stepGpuCompose, needGpu, false},
                {"refresh", "output refresh rates 23.98 / 50 / 59.94 Hz", stepRefresh, needGpu, false},
                {"hdr", "HDR (BT.2020 PQ) output", stepHdr, needGpu, false},
#endif
#ifdef LAB_MEDIA
                // 4K: what the owner sees first, the long measurements after it
                {"play-hdr", "4K HDR10 shown natively (PQ output)", [] { return mediaPlay(true); }, needGpu, false},
#ifndef LAB_SEVEN
                {"play-sdr", "4K HDR10 tone mapped (SDR output)", [] { return mediaPlay(false); }, needGpu, false},
#endif
                {"cores", "processor cores", mediaCores, nullptr, false},
#ifndef LAB_SEVEN
                {"decode-6", "4K HEVC decoding, 6 threads", [] { return mediaDecodeBench(6); }, nullptr, false},
#endif
                {"decode-7", "4K HEVC decoding, 7 threads", [] { return mediaDecodeBench(7); }, nullptr, false},
#endif
#ifndef LAB_SEVEN
                // from here on: questions to the system that may end the process (each one only once)
                {"old-heap", "the cause of NATIVE1's crash, measured", stepOldHeap, nullptr, false},
                {"vo-mode-probe", "reading the output mode (experimental)", stepModeProbe, needDisplay, false},
                {"sony-modules", "Sony's HEVC decoder modules", sonyModules, nullptr, true},
                {"sony-activation", "HEVC licence state (read only)", sonyActivation, nullptr, false},
                {"sony-hevc-query", "Videodec2 HEVC memory query", sonyHevcQuery,
                 [&]() { return passed("sony-modules") ? std::string() : std::string("no decoder modules"); }, false},
                {"vdecsw-query", "Vdecsw HEVC memory query", vdecswQuery, nullptr, false},
                {"pg-steps", "Piglet under gd: SDL's steps", [&]() {
                    if (l.displayOk) l.display.vo.close();   // Piglet takes the screen from here on
                    l.displayOk = false;
                    return pigletSteps();
                }, nullptr, true},
                {"pg-config-sdl", "Piglet configured as SDL does", [] { return pigletConfigure(0); },
                 [&]() { return passed("pg-steps") ? std::string() : std::string("pg-steps did not pass"); }, false},
                {"pg-config-small", "Piglet with 64 + 64 MiB", [] { return pigletConfigure(1); },
                 [&]() {
                     return !passed("pg-steps") ? std::string("pg-steps did not pass")
                            : passed("pg-config-sdl") ? std::string("SDL's configuration worked") : std::string();
                 }, false},
                {"pg-config-flex", "Piglet with flexible memory", [] { return pigletConfigure(2); },
                 [&]() {
                     return !passed("pg-steps") ? std::string("pg-steps did not pass")
                            : passed("pg-config-sdl") || passed("pg-config-small") ? std::string("an earlier one worked")
                            : std::string();
                 }, false},
                {"pg-egl", "Piglet draws (EGL)", pigletEgl, [&]() {
                    return l.stepTitle == "configured" ? std::string() : std::string("no configuration in this launch");
                }, false},
#endif
        };
        l.stepCount = (int) steps.size();
        std::string summary = fmt("V7 Native Lab %s, build %s\n", LAB_TITLE, LAB_BUILD);
        for (size_t i = 0; i < steps.size(); i++) {
            StepDef &s = steps[i];
            l.stepNumber = (int) i + 1;
            const Step st = journal.get(s.name);
            if (st.state == Step::Done) {
                log("step %s already done: %s", s.name, st.result.c_str());
                if (s.setup && passed(s.name)) {
                    log("REPEAT setup %s for this launch", s.name);
                    const std::string again = s.run();
                    log("setup %s again: %s", s.name, again.c_str());
                }
                summary += std::string(s.name) + ": " + st.result + "\n";
                continue;
            }
            const std::string why = s.needs ? s.needs() : std::string();
            if (!why.empty()) {
                journal.end(s.name, "SKIP " + why);
                summary += std::string(s.name) + ": SKIP " + why + "\n";
                continue;
            }
            l.stepTitle = s.title;
            l.status(std::string("Running: ") + s.title, "If the app stops or freezes for 90 s: close it and start it "
                     "again.", "The interrupted step is skipped; results go to the USB stick.");
            if (!journal.begin(s.name)) {
                log("journal not writable: stopping");
                break;
            }
            const double t0 = now();
            std::string result = s.run();
            result += fmt(" (%.1f s)", now() - t0);
            if (std::string(s.name).rfind("pg-config", 0) == 0 && result.rfind("PASS", 0) == 0) {
                l.stepTitle = "configured";   // pg-egl may run in this process
            }
            journal.end(s.name, result);
            summary += std::string(s.name) + ": " + result + "\n";
            if (l.gpu.stuck()) {
                log("the GPU's work never ended: no further GPU steps in this launch");
                l.gpuOk = false;
            }
        }
        l.stepTitle = "finished";
        l.status("All steps of this launch are done. Results are on the USB stick:", logName(),
                 "The app closes itself in 10 seconds.");
        std::string name = logName();
        if (name.size() > 4) name.replace(name.size() - 4, 4, "-summary.txt");
        saveFile(name, summary);
        log("SUMMARY\n%s", summary.c_str());
        sceKernelUsleep(10000000);
        return 0;
    }
}

int main(int argc, char **) {
    const int rc = lab::run(argc);
    lab::log("EXIT %d: the system's app exit", rc);
    platform::exitToMenu();
    return rc;
}
