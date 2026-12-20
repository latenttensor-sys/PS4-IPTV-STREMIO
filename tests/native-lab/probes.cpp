// SPDX-License-Identifier: GPL-3.0-only
// The native lab's research probes (VNAT00001), each a journaled step of its own (a crash quarantines only it):
//
//   Sony HEVC (NEXT4: the HEVC lab died inside sceVideodec2CreateDecoder; the decoder modules loaded were VdecCore,
//   Vdecwrap, VdecSavc2 (AVC) and Videodec2 - never libSceVdecShevc, HEVC's counterpart of Savc2; the lab had asked
//   for a library that does not exist, libSceVdecSdec, ENOENT):
//     sony-modules     the same module loads as the console-proven H.264 path, then libSceVdecShevc from the sandbox;
//                      which entry points exist (CreateHevcDecoder, QueryHevcDecoderMemoryInfo, sceSdec*SwHevc)
//     sony-activation  READ-ONLY: sceSystemServiceActivateHevc(Soft)IsActivated - the system's licence state for its
//                      HEVC decoders. Nothing is ever activated: that is the owner's licensing decision.
//     sony-hevc-query  Videodec2's HEVC memory query for 1080p Main and 2160p Main10 (no decoder is created)
//     vdecsw-query     libSceVdecsw (a decoder with its own compute queue) memory queries for the same (no create)
//   Piglet under category gd (NEXT4: SDL_Init(VIDEO) died; SDL's PS4_CreateDevice = module loads, user service,
//   splash screen, then PS4_PigletInit = Piglet load + scePigletSetConfigurationVSH with 256 + 256 MiB):
//     pg-steps         SDL's steps one by one (modules, splash), Piglet's module
//     pg-config-sdl    scePigletSetConfigurationVSH exactly as SDL; then EGL (pg-egl)
//     pg-config-small  only after the SDL configuration failed or crashed: 64 + 64 MiB
//     pg-config-flex   only after both: the flexible-memory flags (0x88) with 64 + 64 MiB
//     pg-egl           display, config, window surface, context, 60 cleared frames
#include "probes.h"

#include <cstdio>
#include <cstring>

#include "lab_io.h"
#include "../gpu-lab/platform.h"
#include "../hwdec-standalone/videodec2_abi.h"
#include "../hwdec-suite-1/native_extra.h"

#include <orbis/libkernel.h>
#include <orbis/Sysmodule.h>

namespace platform {
    int labLoadedModule(const char *name);
    void *labFind(int module, const char *name);
    int labLoadFromSandbox(const char *file);
    bool labSandboxFileExists(const char *file);
}

namespace lab {

    namespace {
        std::string hex(int rc) {
            char t[16];
            snprintf(t, sizeof(t), "0x%08x", (unsigned) rc);
            return t;
        }

        template<typename F>
        F sym(int module, const char *name) {
            void *a = platform::labFind(module, name);
            F f;
            memcpy(&f, &a, sizeof(f));
            platform::trace("symbol %s: %s", name, a ? "present" : "absent");
            return f;
        }

        int sysmodule(const char *what, uint32_t id, bool internal) {
            platform::trace("BEFORE sceSysmoduleLoadModule%s(%s 0x%x)", internal ? "Internal" : "", what, id);
            const int rc = internal ? (int) sceSysmoduleLoadModuleInternal((OrbisSysModuleInternal) id)
                                    : sceSysmoduleLoadModule((OrbisSysModule) id);
            platform::trace("AFTER sceSysmoduleLoadModule%s(%s) rc=0x%08x", internal ? "Internal" : "", what,
                            (unsigned) rc);
            return rc;
        }

        std::string withModule(const char *file, int &handle) {
            const std::string name(file, strlen(file) - 5);   // without .sprx
            handle = platform::labLoadedModule((name + ".").c_str());
            if (handle >= 0) {
                return name + " was loaded";
            }
            if (!platform::labSandboxFileExists(file)) {
                return name + " not in the sandbox's common/lib";
            }
            handle = platform::labLoadFromSandbox(file);
            return name + (handle >= 0 ? " loaded now" : " load failed " + hex(handle));
        }

        OrbisVideodec2DecoderConfigInfo hevcConfig(bool uhd, HevcExtra &extra) {
            extra = HevcExtra{};
            extra.thisSize = sizeof(HevcExtra);
            extra.tierType = 1;
            extra.maxBitDepthLuma = extra.maxBitDepthChroma = uhd ? 10 : 8;
            extra.maxTemporalIdToDecode = -1;
            extra.gpuLoadLevel = 3;
            OrbisVideodec2DecoderConfigInfo c{};
            c.thisSize = sizeof(c);
            c.resourceType = 1;
            c.codecType = 974921;
            c.profile = uhd ? 2 : 1;            // Main10 / Main
            c.maxLevel = uhd ? 153 : 123;       // 5.1 / 4.1 (x 30)
            c.maxFrameWidth = uhd ? 3840 : 1920;
            c.maxFrameHeight = uhd ? 2160 : 1088;
            c.maxDpbFrameCount = 6;
            c.decodePipelineDepth = 1;
            c.cpuAffinityMask = 0x3f;
            c.cpuThreadPriority = 700;
            c.optimizeProgressiveVideo = true;
            c.extraConfigInfo = &extra;
            return c;
        }

        int videodec2 = -1, vdecsw = -1;
    }

    std::string sonyModules() {
        std::string out;
        int rc = sysmodule("VdecCore", ORBIS_SYSMODULE_INTERNAL_VDECCORE, true);
        out += "VdecCore " + hex(rc);
        rc = sysmodule("Vdecwrap", ORBIS_SYSMODULE_VDECWRAP, false);
        out += ", Vdecwrap " + hex(rc);
        rc = sysmodule("Videodec2", ORBIS_SYSMODULE_VIDEODEC2, false);
        out += ", Videodec2 " + hex(rc);
        videodec2 = platform::labLoadedModule("libSceVideodec2");
        int shevc = -1, savc2 = platform::labLoadedModule("libSceVdecSavc2");
        out += "; Savc2 (AVC) " + std::string(savc2 >= 0 ? "loaded with Videodec2" : "not loaded");
        out += "; " + withModule("libSceVdecShevc.sprx", shevc);
        if (shevc >= 0) {
            const bool q = sym<void *>(shevc, "sceSdecQueryMemorySwHevc") != nullptr;
            const bool c = sym<void *>(shevc, "sceSdecCreateSwHevc") != nullptr;
            out += std::string(" (sceSdecQueryMemorySwHevc ") + (q ? "yes" : "no") + ", sceSdecCreateSwHevc " +
                   (c ? "yes" : "no") + ")";
        }
        if (videodec2 >= 0) {
            const bool a = sym<void *>(videodec2, "sceVideodec2CreateHevcDecoder") != nullptr;
            const bool b = sym<void *>(videodec2, "sceVideodec2QueryHevcDecoderMemoryInfo") != nullptr;
            out += std::string("; Videodec2 CreateHevcDecoder ") + (a ? "yes" : "no") + ", QueryHevcDecoderMemoryInfo " +
                   (b ? "yes" : "no");
        }
        return (videodec2 >= 0 ? "PASS " : "FAIL ") + out;
    }

    std::string sonyActivation() {
        std::string out;
        for (const char *kind: {"Hevc", "HevcSoft"}) {
            const std::string file = std::string("libSceSystemServiceActivate") + kind + ".sprx";
            int handle = -1;
            out += withModule(file.c_str(), handle);
            if (handle >= 0) {
                const std::string fn = std::string("sceSystemServiceActivate") + kind + "IsActivated";
                auto isActivated = sym<int32_t (*)(bool *)>(handle, fn.c_str());
                if (isActivated) {
                    alignas(8) bool flag[8] = {};
                    platform::trace("BEFORE %s (read-only)", fn.c_str());
                    const int rc = isActivated(flag);
                    platform::trace("AFTER %s rc=0x%08x value=%d", fn.c_str(), (unsigned) rc, (int) flag[0]);
                    out += std::string(": ") + fn + " rc " + hex(rc) + " activated=" + (flag[0] ? "yes" : "no");
                }
            }
            out += "; ";
        }
        return "PASS " + out + "nothing was activated (owner's licensing decision)";
    }

    std::string sonyHevcQuery() {
        if (videodec2 < 0) {
            videodec2 = platform::labLoadedModule("libSceVideodec2");
        }
        auto query = sym<int32_t (*)(const OrbisVideodec2DecoderConfigInfo *, OrbisVideodec2DecoderMemoryInfo *)>(
                videodec2, "sceVideodec2QueryHevcDecoderMemoryInfo");
        if (!query) {
            return "FAIL no sceVideodec2QueryHevcDecoderMemoryInfo";
        }
        std::string out;
        for (bool uhd: {false, true}) {
            HevcExtra extra;
            OrbisVideodec2DecoderConfigInfo c = hevcConfig(uhd, extra);
            c.computeQueue = nullptr;   // a query needs none (the console-proven path queries before creating one)
            OrbisVideodec2DecoderMemoryInfo m{};
            m.thisSize = sizeof(m);
            platform::trace("BEFORE QueryHevcDecoderMemoryInfo %s", uhd ? "2160p Main10" : "1080p Main");
            const int rc = query(&c, &m);
            platform::trace("AFTER QueryHevcDecoderMemoryInfo rc=0x%08x", (unsigned) rc);
            char t[256];
            snprintf(t, sizeof(t), "%s: rc %s CPU %zu MiB, GPU %zu MiB, shared %zu MiB, frame %zu KiB; ",
                     uhd ? "2160p Main10" : "1080p Main", hex(rc).c_str(), m.cpuMemorySize >> 20, m.gpuMemorySize >> 20,
                     m.cpuGpuMemorySize >> 20, m.maxFrameBufferSize >> 10);
            out += t;
        }
        return "PASS " + out + "no decoder created (VHEV00002 creates and decodes)";
    }

    std::string vdecswQuery() {
        sysmodule("Vdecsw", ORBIS_SYSMODULE_VDECSW, false);
        vdecsw = platform::labLoadedModule("libSceVdecsw");
        if (vdecsw < 0) {
            return "FAIL libSceVdecsw not loaded";
        }
        auto computeQuery = sym<int32_t (*)(OrbisVideodec2ComputeMemoryInfo *)>(vdecsw, "sceVdecswQueryComputeMemoryInfo");
        auto query = sym<int32_t (*)(const void *, OrbisVideodec2DecoderMemoryInfo *)>(vdecsw,
                                                                                    "sceVdecswQueryDecoderMemoryInfo");
        if (!computeQuery || !query) {
            return "FAIL functions missing";
        }
        OrbisVideodec2ComputeMemoryInfo cm{};
        cm.thisSize = sizeof(cm);
        platform::trace("BEFORE sceVdecswQueryComputeMemoryInfo");
        int rc = computeQuery(&cm);
        platform::trace("AFTER sceVdecswQueryComputeMemoryInfo rc=0x%08x size=%zu", (unsigned) rc, cm.cpuGpuMemorySize);
        std::string out = "compute queue memory rc " + hex(rc) + " " + std::to_string(cm.cpuGpuMemorySize >> 10) + " KiB; ";
        for (bool uhd: {false, true}) {
            HevcExtra extra;
            OrbisVideodec2DecoderConfigInfo base = hevcConfig(uhd, extra);
            // Vdecsw's configuration: Videodec2's, then extra_dpb_frame_count (s8, in reserved1),
            // disable_sync_decode_output (bool) and max_pending_sync_count (u32): 0x50 bytes
            alignas(8) uint8_t config[0x50] = {};
            memcpy(config, &base, sizeof(base));
            const uint64_t size = 0x50;
            memcpy(config, &size, 8);
            OrbisVideodec2DecoderMemoryInfo m{};
            m.thisSize = sizeof(m);
            platform::trace("BEFORE sceVdecswQueryDecoderMemoryInfo %s", uhd ? "2160p Main10" : "1080p Main");
            rc = query(config, &m);
            platform::trace("AFTER sceVdecswQueryDecoderMemoryInfo rc=0x%08x", (unsigned) rc);
            char t[256];
            snprintf(t, sizeof(t), "%s: rc %s CPU %zu MiB, GPU %zu MiB, shared %zu MiB, frame %zu KiB; ",
                     uhd ? "2160p Main10" : "1080p Main", hex(rc).c_str(), m.cpuMemorySize >> 20, m.gpuMemorySize >> 20,
                     m.cpuGpuMemorySize >> 20, m.maxFrameBufferSize >> 10);
            out += t;
        }
        return "PASS " + out + "no decoder created";
    }

    // ---- Piglet ----------------------------------------------------------------------------------------------------

    namespace {
        int piglet = -1;

        struct PglConfig {   // OpenOrbis' OrbisPglConfig (0x88 bytes)
            uint8_t bytes[0x88];
            template<typename T>
            void set(size_t offset, T v) { memcpy(bytes + offset, &v, sizeof(v)); }
        };

        PglConfig sdlConfig(uint64_t system, uint64_t video, uint32_t flags, uint64_t flexible) {
            PglConfig c;
            memset(c.bytes, 0, sizeof(c.bytes));
            c.set<uint32_t>(0x00, 0x88);              // size
            c.set<uint32_t>(0x04, flags);
            c.set<uint64_t>(0x18, system);            // systemSharedMemorySize
            c.set<uint64_t>(0x28, video);             // videoSharedMemorySize
            c.set<uint64_t>(0x30, flexible);          // maxMappedFlexibleMemory
            c.set<uint32_t>(0x40, 1920);
            c.set<uint32_t>(0x44, 1080);
            c.set<uint32_t>(0x54, 1u << 20);          // drawCommandBufferSize
            c.set<uint32_t>(0x58, 1u << 20);          // lcueResourceBufferSize
            c.set<uint32_t>(0x5c, 2);
            return c;
        }
    }

    std::string pigletSteps() {
        std::string out;
        out += "SystemService " + hex(sysmodule("SYSTEM_SERVICE", ORBIS_SYSMODULE_INTERNAL_SYSTEM_SERVICE, true));
        out += ", UserService " + hex(sysmodule("USER_SERVICE", ORBIS_SYSMODULE_INTERNAL_USER_SERVICE, true));
        out += ", Pad " + hex(sysmodule("PAD", ORBIS_SYSMODULE_INTERNAL_PAD, true));
        out += ", AudioOut " + hex(sysmodule("AUDIOOUT", ORBIS_SYSMODULE_INTERNAL_AUDIOOUT, true));
        const int service = platform::labLoadedModule("libSceSystemService");
        auto hide = sym<int32_t (*)()>(service, "sceSystemServiceHideSplashScreen");
        if (hide) {
            platform::trace("BEFORE sceSystemServiceHideSplashScreen");
            const int rc = hide();
            platform::trace("AFTER sceSystemServiceHideSplashScreen rc=0x%08x", (unsigned) rc);
            out += ", HideSplashScreen " + hex(rc);
        }
        out += "; " + withModule("libScePigletv2VSH.sprx", piglet);
        return (piglet >= 0 ? "PASS " : "FAIL ") + out;
    }

    std::string pigletConfigure(int variant) {
        if (piglet < 0) {
            piglet = platform::labLoadedModule("libScePigletv2VSH");
        }
        auto configure = sym<bool (*)(const void *)>(piglet, "scePigletSetConfigurationVSH");
        if (!configure) {
            return "FAIL scePigletSetConfigurationVSH absent";
        }
        PglConfig c = variant == 0 ? sdlConfig(256u << 20, 256u << 20, 0, 0)
                                   : variant == 1 ? sdlConfig(64u << 20, 64u << 20, 0, 0)
                                                  : sdlConfig(64u << 20, 64u << 20, 0x88, 128u << 20);
        static const char *names[] = {"as SDL (256 + 256 MiB, flags 0)", "64 + 64 MiB, flags 0",
                                      "64 + 64 MiB, flags 0x88 (composite + flexible), 128 MiB flexible"};
        platform::trace("BEFORE scePigletSetConfigurationVSH %s", names[variant]);
        const bool ok = configure(c.bytes);
        platform::trace("AFTER scePigletSetConfigurationVSH returned %d", (int) ok);
        return std::string(ok ? "PASS " : "FAIL ") + names[variant] + (ok ? ": accepted" : ": refused");
    }

    std::string pigletEgl() {
        if (piglet < 0) {
            piglet = platform::labLoadedModule("libScePigletv2VSH");
        }
        using Display = void *;
        auto getDisplay = sym<Display (*)(int)>(piglet, "eglGetDisplay");
        auto initialize = sym<unsigned (*)(Display, int *, int *)>(piglet, "eglInitialize");
        auto chooseConfig = sym<unsigned (*)(Display, const int *, void **, int, int *)>(piglet, "eglChooseConfig");
        auto createSurface = sym<void *(*)(Display, void *, void *, const int *)>(piglet, "eglCreateWindowSurface");
        auto createContext = sym<void *(*)(Display, void *, void *, const int *)>(piglet, "eglCreateContext");
        auto makeCurrent = sym<unsigned (*)(Display, void *, void *, void *)>(piglet, "eglMakeCurrent");
        auto swap = sym<unsigned (*)(Display, void *)>(piglet, "eglSwapBuffers");
        auto clearColor = sym<void (*)(float, float, float, float)>(piglet, "glClearColor");
        auto clear = sym<void (*)(unsigned)>(piglet, "glClear");
        if (!getDisplay || !initialize || !chooseConfig || !createSurface || !createContext || !makeCurrent || !swap
            || !clearColor || !clear) {
            return "FAIL EGL / GL functions missing";
        }
        platform::trace("BEFORE eglGetDisplay");
        Display d = getDisplay(0);
        int major = 0, minor = 0;
        platform::trace("AFTER eglGetDisplay %p; BEFORE eglInitialize", d);
        const unsigned init = initialize(d, &major, &minor);
        platform::trace("AFTER eglInitialize %u (%d.%d)", init, major, minor);
        if (!init) return "FAIL eglInitialize";
        const int attributes[] = {0x3024, 8, 0x3023, 8, 0x3022, 8, 0x3021, 8, 0x3040, 4 /* ES2 */, 0x3038};
        void *config = nullptr;
        int count = 0;
        const unsigned chosen = chooseConfig(d, attributes, &config, 1, &count);
        platform::trace("eglChooseConfig %u count %d", chosen, count);
        if (!chosen || count < 1) return "FAIL eglChooseConfig";
        static struct { uint32_t id, width, height, padding; } window = {0, 1920, 1080, 0};
        platform::trace("BEFORE eglCreateWindowSurface");
        void *surface = createSurface(d, config, &window, nullptr);
        platform::trace("AFTER eglCreateWindowSurface %p", surface);
        const int contextAttributes[] = {0x3098, 2, 0x3038};
        void *context = createContext(d, config, nullptr, contextAttributes);
        platform::trace("eglCreateContext %p", context);
        if (!surface || !context || !makeCurrent(d, surface, surface, context)) return "FAIL surface / context";
        const double start = now();
        for (int i = 0; i < 60; i++) {
            clearColor(0.1f, 0.3f * (i & 1), 0.5f, 1);
            clear(0x4000);
            swap(d, surface);
        }
        char t[160];
        snprintf(t, sizeof(t), "PASS Piglet works under this category: EGL %d.%d, 60 frames in %.2f s", major, minor,
                 now() - start);
        return t;
    }
}
